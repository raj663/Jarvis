#pragma once
#include <ArduinoJson.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef END_PAUSE_MS
#define END_PAUSE_MS 720
#endif

namespace Live {
struct SpeechEnd {
  float threshold;
  size_t voiced = 0, quiet = 0, run = 0;
  bool heard = false;

  explicit SpeechEnd(float room) : threshold(fmaxf(room + 12.0f, room * 1.85f)) {}

  void reset(float room) {
    threshold = fmaxf(room + 12.0f, room * 1.85f);
    voiced = quiet = run = 0;
    heard = false;
  }

  bool update(float level, size_t n, size_t elapsed) {
    if (level > threshold) {
      run += n;
      if (run >= 1280) {
        voiced += n;
        quiet = 0;
      }
    } else {
      run = 0;
      quiet += n;
    }
    if (voiced >= 2048) heard = true;
    return heard && elapsed >= 14400 && quiet >= 16u * static_cast<size_t>(END_PAUSE_MS) && run == 0;
  }
};

inline constexpr char startJSON[] = "{\"realtimeInput\":{\"activityStart\":{}}}";
inline constexpr char endJSON[] = "{\"realtimeInput\":{\"activityEnd\":{}}}";
inline constexpr char audioStart[] =
    "{\"realtimeInput\":{\"audio\":{\"mimeType\":\"audio/pcm;rate=16000\",\"data\":\"";
inline constexpr char audioEnd[] = "\"}}}";

enum Event { More, SetupOK, TurnDone, Blocked, Interrupted, Limit, Auth, GoAway, BadData };

struct Decoder {
  using Sink = bool (*)(const int16_t*, size_t);
  Sink sink = nullptr;
  explicit Decoder(Sink output) : sink(output) {}

  static constexpr size_t kMetaCap = 4096;
  static constexpr size_t kPcmCap = 480;

  char meta[kMetaCap];
  int16_t pcm[kPcmCap];
  unsigned used = 0, count = 0, fieldLength = 0, bits = 0, acc = 0;
  int low = -1;
  bool quoted = false, esc = false, decoding = false, pad = false;
  bool heard = false;
  bool metaOverflowed = false;

  void beginTurn() {
    used = 0;
    count = 0;
    fieldLength = 0;
    bits = 0;
    acc = 0;
    low = -1;
    quoted = esc = decoding = pad = heard = metaOverflowed = false;
  }

  bool flush() {
    if (!count) return true;
    if (!sink) return false;
    bool ok = sink(pcm, count);
    count = 0;
    return ok;
  }

  bool dataKey() const {
    int j = static_cast<int>(used) - 1;
    while (j >= 0 && meta[j] <= ' ') j--;
    if (j < 0 || meta[j--] != ':') return false;
    while (j >= 0 && meta[j] <= ' ') j--;
    return j >= 5 && !memcmp(meta + j - 5, "\"data\"", 6);
  }

  bool decode(char ch) {
    if (ch == '=') {
      pad = true;
      return true;
    }
    if (ch == '\r' || ch == '\n' || ch == ' ') return true;
    int v = (ch >= 'A' && ch <= 'Z') ? (ch - 'A')
          : (ch >= 'a' && ch <= 'z') ? (ch - 'a' + 26)
          : (ch >= '0' && ch <= '9') ? (ch - '0' + 52)
          : (ch == '+' || ch == '-') ? 62
          : (ch == '/' || ch == '_') ? 63
          : -1;
    if (v < 0 || pad) return false;

    ++fieldLength;
    acc = (acc << 6) | static_cast<unsigned>(v);
    bits += 6;
    if (bits < 8) return true;

    bits -= 8;
    int b = (acc >> bits) & 255;
    if (low < 0) {
      low = b;
    } else {
      if (count >= kPcmCap && !flush()) return false;
      pcm[count++] = static_cast<int16_t>(low | (b << 8));
      low = -1;
      heard = true;
    }
    return true;
  }

  bool feed(const char* p, size_t n) {
    if (!p && n) return false;
    for (size_t i = 0; i < n; i++) {
      char ch = p[i];
      if (decoding) {
        if (esc) {
          esc = false;
          if (ch == 'n' || ch == 'r' || ch == 't') continue;
          if (ch != '/' && ch != '\\' && ch != '"') return false;
        } else if (ch == '\\') {
          esc = true;
          continue;
        }
        if (ch != '"') {
          if (!decode(ch)) return false;
          continue;
        }
        if (fieldLength % 4 == 1) return false;
        decoding = false;
        quoted = false;
        pad = false;
      } else if (quoted) {
        if (esc) esc = false;
        else if (ch == '\\') esc = true;
        else if (ch == '"') quoted = false;
      } else if (ch == '"') {
        quoted = true;
        if (dataKey()) {
          decoding = true;
          bits = acc = fieldLength = 0;
          pad = false;
        }
      }

      if (used >= kMetaCap - 1) {
        if (!decoding) {
          metaOverflowed = true;
          return false;
        }
        continue;
      }
      meta[used++] = ch;
    }
    return true;
  }

  Event finish() {
    bool overflow = metaOverflowed;
    metaOverflowed = false;
    if (quoted || decoding || used == 0) {
      used = 0;
      low = -1;
      return BadData;
    }
    if (overflow) {
      used = 0;
      low = -1;
      return More;
    }

    JsonDocument doc;
    meta[used] = 0;
    auto error = deserializeJson(doc, meta, used);
    used = 0;
    if (error) {
      low = -1;
      return BadData;
    }

    if (doc["setupComplete"].is<JsonObject>()) return SetupOK;
    if (doc["goAway"].is<JsonObject>()) return GoAway;
    if (doc["error"].is<JsonObject>()) {
      int code = doc["error"]["code"] | 0;
      return code == 429 ? Limit : (code == 401 || code == 403) ? Auth : Blocked;
    }

    JsonVariantConst content = doc["serverContent"];
    if (content.isNull()) return More;
    if (content["interrupted"] | false) {
      low = -1;
      count = 0;
      return Interrupted;
    }

    const char* status = content["interactionStatus"] | "";
    if ((content["turnComplete"] | false) && strcmp(status, "IN_PROGRESS") != 0) {
      low = -1;
      if (!flush()) return BadData;
      return TurnDone;
    }
    return More;
  }
};
}  // namespace Live
