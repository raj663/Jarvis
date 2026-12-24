#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <ctype.h>
#include <errno.h>
#include <esp_crt_bundle.h>
#include <esp_transport_ssl.h>
#include <esp_transport_ws.h>
#include <mbedtls/base64.h>
#include <stdio.h>
#include <string.h>
#include "LiveDecoder.h"
#include "Playback.h"

#ifndef FOLLOW_UP_SECONDS
#define FOLLOW_UP_SECONDS 20u
#endif

// Provided by App.h / Display.h
bool capture(int16_t* out, size_t count);
float rms(const int16_t* p, size_t n);
void drainMic();

namespace Cloud {
using namespace Live;

static esp_transport_handle_t tls = nullptr, ws = nullptr;
static char io[2350];
static Decoder decoder(Speaker::enqueue);
static bool connected = false, paused = false;
static uint32_t lastDone = 0, lastPoll = 0, pausedAt = 0, opened = 0;
static int frameLeft = 0;
static const char* reason = nullptr;
static const char* lastError = "none";
static char lastCloseReason[128] = "";
static int lastCloseCode = 0;

static const char* failure(const char* label) {
  reason = label;
  return label;
}

static bool sendFrame(int op, const char* data, int n) {
  if (!ws || !connected || !data || n <= 0) return false;
  char* mutablePtr = const_cast<char*>(data);
  int sent = esp_transport_ws_send_raw(ws, ws_transport_opcodes_t(0x80 | op), mutablePtr, n, 4000);
  return sent == n;
}

static bool message(const char* s) {
  if (!s) return false;
  size_t n = strlen(s);
  if (n == 0 || n >= sizeof(io)) return false;
  memcpy(io, s, n);
  return sendFrame(1, io, static_cast<int>(n));
}

static void closeSession() {
  if (ws) {
    if (connected) {
      char code[2] = {3, static_cast<char>(232)};
      char* mutablePtr = code;
      esp_transport_ws_send_raw(ws, ws_transport_opcodes_t(0x80 | 8), mutablePtr, 2, 1000);
    }
    esp_transport_close(ws);
    esp_transport_destroy(ws);
    ws = nullptr;
    tls = nullptr;  // esp_transport_ws_init owns/destroys underlying transport on destroy
  } else if (tls) {
    esp_transport_close(tls);
    esp_transport_destroy(tls);
    tls = nullptr;
  }
  connected = false;
  frameLeft = 0;
  lastDone = 0;
}

static bool cancelPressed() { return false; }

static void idlePoll() {
  if (!connected) return;
  uint32_t now = millis();
  if (!FOLLOW_UP_SECONDS || (now - lastDone >= FOLLOW_UP_SECONDS * 1000u) ||
      (now - opened > 360000u) || WiFi.status() != WL_CONNECTED) {
    closeSession();
    return;
  }
  if (now - lastPoll < 250) return;
  lastPoll = now;
  if (esp_transport_poll_read(ws, 0) < 0) closeSession();
}

static bool allowed(bool manual) {
  if (!paused) return true;
  if (!manual) return false;
  if (!strcmp(lastError, "GEMINI LIMIT") && (millis() - pausedAt < 60000u)) {
    show("WAIT 60 SECONDS");
    delay(1100);
    return false;
  }
  paused = false;
  return true;
}

static bool fail(const char* why) {
  lastError = why ? why : "GEMINI ERROR";
  if (!strcmp(lastError, "GEMINI LIMIT") || !strcmp(lastError, "CHECK API KEY")) {
    paused = true;
    pausedAt = millis();
    Serial.printf("Auto wake paused (%s). Check key and quota.\n", lastError);
  }
  show(lastError);
  return false;
}

static Event receive() {
  if (!ws || !connected) {
    failure("CONNECTION LOST");
    return Blocked;
  }
  int ready = esp_transport_poll_read(ws, 120);
  if (ready < 0) {
    failure("CONNECTION LOST");
    closeSession();
    return Blocked;
  }
  if (!ready) return More;

  int n = esp_transport_read(ws, io, sizeof(io), 2500);
  if (n < 0) {
    failure("CONNECTION LOST");
    closeSession();
    return Blocked;
  }

  int op = esp_transport_ws_get_read_opcode(ws);
  if (op == 8) {
    int code = n >= 2 ? (static_cast<uint8_t>(io[0]) * 256 + static_cast<uint8_t>(io[1])) : 1005;
    lastCloseCode = code;
    char rawWhy[126] = {};
    char lowWhy[126] = {};
    if (n > 2) {
      int len = min(n - 2, 123);
      memcpy(rawWhy, io + 2, len);
      rawWhy[len] = 0;
      for (int i = 0; i < len; ++i) {
        lowWhy[i] = static_cast<char>(tolower(static_cast<unsigned char>(rawWhy[i])));
      }
    }
    snprintf(lastCloseReason, sizeof(lastCloseReason), "%d:%s", code, rawWhy);
    Serial.printf("Gemini closed WS %d | %s\n", code, rawWhy);
    closeSession();

    if (code == 1013 || strstr(lowWhy, "quota") || strstr(lowWhy, "resource_exhausted") ||
        strstr(lowWhy, "rate limit")) {
      failure("GEMINI LIMIT");
      return Limit;
    }
    if (strstr(lowWhy, "api key") || strstr(lowWhy, "api_key") ||
        strstr(lowWhy, "permission_denied") || strstr(lowWhy, "unauthenticated")) {
      failure("CHECK API KEY");
      return Auth;
    }
    failure((code == 1008 || code == 1007) ? "KEY OR MODEL" : "SESSION CLOSED");
    return Blocked;
  }

  if (op == 9) {
    char pongBuf[125];
    int pongLen = (n > 0) ? min(n, static_cast<int>(sizeof(pongBuf))) : 0;
    if (pongLen > 0) memcpy(pongBuf, io, pongLen);
    if (pongLen > 0 && !sendFrame(10, pongBuf, pongLen)) return Blocked;
    return More;
  }
  if (op == 10 || n <= 0) return More;
  if (op != 0 && op != 1 && op != 2) return BadData;

  if (frameLeft <= 0) frameLeft = esp_transport_ws_get_read_payload_len(ws);
  frameLeft -= n;
  if (frameLeft < 0 || !decoder.feed(io, static_cast<size_t>(n))) {
    frameLeft = 0;
    decoder.beginTurn();
    return BadData;
  }
  if (frameLeft > 0 || !esp_transport_ws_get_fin_flag(ws)) return More;
  frameLeft = 0;
  return decoder.finish();
}

static bool waitFor(Event expected) {
  uint32_t start = millis(), timeout = (expected == SetupOK) ? 12500u : 45000u;
  while (millis() - start < timeout) {
    if (cancelPressed()) {
      failure("CANCELLED");
      return false;
    }
    Event e = receive();
    if (e == expected) return true;
    switch (e) {
      case More:
        continue;
      case Auth:
        return fail("CHECK API KEY");
      case Limit:
        return fail("GEMINI LIMIT");
      case GoAway:
        closeSession();
        return fail("SESSION EXPIRED");
      case Interrupted:
        Speaker::finish(true);
        return fail("INTERRUPTED");
      case BadData:
        return fail("REPLY FORMAT");
      default:
        return fail(reason ? reason : "GEMINI ERROR");
    }
  }
  return fail("SERVER TIMEOUT");
}

static bool connectLiveWithModel(const String& rawModel) {
  closeSession();
  frameLeft = 0;
  lastCloseCode = 0;
  lastCloseReason[0] = 0;
  reason = nullptr;
  decoder.beginTurn();

  if (WiFi.status() != WL_CONNECTED) {
    failure("NO WIFI");
    return false;
  }

  String trimmedKey = cfgGeminiKey;
  trimmedKey.trim();
  if (trimmedKey.length() == 0) {
    failure("CHECK API KEY");
    return false;
  }

  String model = rawModel;
  model.trim();
  if (model.length() == 0) model = "gemini-2.5-flash-native-audio-preview-12-2025";

  tls = esp_transport_ssl_init();
  if (!tls) {
    failure("LOW MEMORY");
    return false;
  }
  esp_transport_ssl_crt_bundle_attach(tls, esp_crt_bundle_attach);

  ws = esp_transport_ws_init(tls);
  if (!ws) {
    closeSession();
    failure("LOW MEMORY");
    return false;
  }

  static char wsPath[640];
  int pLen = snprintf(wsPath, sizeof(wsPath),
                      "/ws/google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=%s",
                      trimmedKey.c_str());
  if (pLen <= 0 || pLen >= static_cast<int>(sizeof(wsPath))) {
    closeSession();
    failure("PATH TOO LONG");
    return false;
  }

  esp_transport_ws_config_t conf = {};
  conf.ws_path = wsPath;
  conf.propagate_control_frames = true;
  if (esp_transport_ws_set_config(ws, &conf) != ESP_OK) {
    closeSession();
    failure("WS CONFIG");
    return false;
  }

  if (esp_transport_connect(ws, "generativelanguage.googleapis.com", 443, 12000) < 0) {
    closeSession();
    failure("CONNECT FAIL");
    return false;
  }

  connected = true;
  opened = millis();
  lastDone = opened;
  lastPoll = opened;

  char setupJson[1024];
  int jLen = snprintf(setupJson, sizeof(setupJson),
                      "{\"setup\":{\"model\":\"models/%s\",\"generationConfig\":{\"responseModalities\":[\"AUDIO\"]}}}",
                      model.c_str());
  if (jLen <= 0 || jLen >= static_cast<int>(sizeof(setupJson)) || !message(setupJson)) {
    closeSession();
    failure("SETUP SEND");
    return false;
  }

  if (!waitFor(SetupOK)) {
    closeSession();
    return false;
  }
  return true;
}

static bool sendPcmChunk(const int16_t* pcm, size_t samples) {
  if (!pcm || samples == 0 || samples > 480) return false;
  size_t rawBytes = samples * sizeof(int16_t);
  static char b64[1100];
  size_t b64Len = 0;
  if (mbedtls_base64_encode(reinterpret_cast<unsigned char*>(b64), sizeof(b64) - 1, &b64Len,
                            reinterpret_cast<const unsigned char*>(pcm), rawBytes) != 0) {
    return false;
  }
  b64[b64Len] = 0;

  size_t startLen = strlen(audioStart);
  size_t endLen = strlen(audioEnd);
  if (startLen + b64Len + endLen >= sizeof(io)) return false;

  memcpy(io, audioStart, startLen);
  memcpy(io + startLen, b64, b64Len);
  memcpy(io + startLen + b64Len, audioEnd, endLen);
  return sendFrame(1, io, static_cast<int>(startLen + b64Len + endLen));
}

static bool question(bool manual = false) {
  (void)manual;
  if (!connected && !connectLiveWithModel(cfgGeminiModel)) return false;
  if (!Speaker::begin()) return fail("AUDIO INIT");

  decoder.beginTurn();
  drainMic();
  show("LISTENING", true);
  digitalWrite(LED_PIN, HIGH);

  static int16_t chunk[320];
  float noiseSum = 0.0f;
  for (int i = 0; i < 6; i++) {
    if (!capture(chunk, 320)) {
      digitalWrite(LED_PIN, LOW);
      Speaker::finish(true);
      return fail("MIC READ ERROR");
    }
    noiseSum += rms(chunk, 320);
  }
  SpeechEnd vad(noiseSum / 6.0f);

  if (!message(startJSON)) {
    if (!connectLiveWithModel(cfgGeminiModel) || !message(startJSON)) {
      digitalWrite(LED_PIN, LOW);
      Speaker::finish(true);
      return fail("SEND START ERR");
    }
  }

  uint32_t startedAt = millis();
  size_t totalSamples = 0;
  bool sendFailed = false;

  while (millis() - startedAt < 10000u) {
    if (!capture(chunk, 320)) {
      sendFailed = true;
      break;
    }
    float lvl = rms(chunk, 320);
    Screen::level(lvl);
    totalSamples += 320;
    if (!sendPcmChunk(chunk, 320)) {
      sendFailed = true;
      break;
    }
    if (vad.update(lvl, 320, totalSamples)) break;
  }

  if (connected) message(endJSON);
  digitalWrite(LED_PIN, LOW);

  if (sendFailed && !connected) {
    Speaker::finish(true);
    return fail("CONNECTION LOST");
  }

  show("THINKING");
  if (!waitFor(TurnDone)) {
    Speaker::finish(true);
    return false;
  }

  lastDone = millis();
  bool ok = Speaker::finish(false);
  if (!ok) return fail("PLAYBACK ERR");
  return true;
}
}  // namespace Cloud

