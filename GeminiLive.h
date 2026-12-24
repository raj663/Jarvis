#pragma once
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <esp_transport_ssl.h>
#include <esp_transport_ws.h>
#include "LiveDecoder.h"
#include "Playback.h"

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

static bool sendFrame(int op, char* data, int n) {
  return ws && esp_transport_ws_send_raw(ws, ws_transport_opcodes_t(0x80 | op), data, n, 4000) == n;
}

static bool message(const char* s) {
  if (!s) return false;
  size_t n = strlen(s);
  if (n == 0 || n >= sizeof(io)) return false;
  memcpy(io, s, n);
  return sendFrame(1, io, (int)n);
}

static void closeSession() {
  if (ws) {
    if (connected) {
      char code[] = {3, char(232)};
      sendFrame(8, code, 2);
    }
    esp_transport_close(ws);
    esp_transport_destroy(ws);
    ws = nullptr;
    tls = nullptr; // esp_transport_ws_init owns/destroys underlying transport on destroy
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
  if (!FOLLOW_UP_SECONDS || millis() - lastDone >= FOLLOW_UP_SECONDS * 1000u ||
      millis() - opened > 360000u || WiFi.status() != WL_CONNECTED) {
    closeSession();
    return;
  }
  if (millis() - lastPoll < 250) return;
  lastPoll = millis();
  if (esp_transport_poll_read(ws, 0) < 0) closeSession();
}

static bool allowed(bool manual) {
  if (!paused) return true;
  if (!manual) return false;
  if (!strcmp(lastError, "GEMINI LIMIT") && millis() - pausedAt < 60000u) {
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
  int ready = esp_transport_poll_read(ws, 120);
  if (ready < 0) { failure("CONNECTION LOST"); return Blocked; }
  if (!ready) return More;
  int n = esp_transport_read(ws, io, sizeof(io), 2500);
  if (n < 0) { failure("CONNECTION LOST"); return Blocked; }
  int op = esp_transport_ws_get_read_opcode(ws);
  if (op == 8) {
    int code = n >= 2 ? ((uint8_t)io[0] * 256 + (uint8_t)io[1]) : 1005;
    lastCloseCode = code;
    char rawWhy[126] = {};
    char lowWhy[126] = {};
    if (n > 2) {
      int len = min(n - 2, 123);
      memcpy(rawWhy, io + 2, len);
      rawWhy[len] = 0;
      for (int i = 0; i < len; ++i) lowWhy[i] = (char)tolower((unsigned char)rawWhy[i]);
    }
    snprintf(lastCloseReason, sizeof(lastCloseReason), "%d:%s", code, rawWhy);
    Serial.printf("Gemini closed WS %d | %s\n", code, rawWhy);
    closeSession();

    if (code == 1013 || strstr(lowWhy, "quota") || strstr(lowWhy, "resource_exhausted") || strstr(lowWhy, "rate limit")) {
      failure("GEMINI LIMIT");
      return Limit;
    }
    if (strstr(lowWhy, "api key") || strstr(lowWhy, "api_key") || strstr(lowWhy, "permission_denied") || strstr(lowWhy, "unauthenticated")) {
      failure("CHECK API KEY");
      return Auth;
    }
    failure((code == 1008 || code == 1007) ? "KEY OR MODEL" : "SESSION CLOSED");
    return Blocked;
  }
  if (op == 9) { if (!sendFrame(10, io, n)) return Blocked; return More; }
  if (op == 10 || !n) return More;
  if (op != 0 && op != 1 && op != 2) return BadData;
  if (!frameLeft) frameLeft = esp_transport_ws_get_read_payload_len(ws);
  frameLeft -= n;
  if (frameLeft < 0 || !decoder.feed(io, (size_t)n)) return BadData;
  if (frameLeft || !esp_transport_ws_get_fin_flag(ws)) return More;
  return decoder.finish();
}

static bool waitFor(Event expected) {
  uint32_t start = millis(), timeout = expected == SetupOK ? 12500u : 45000u;
  while (millis() - start < timeout) {
    if (cancelPressed()) { failure("CANCELLED"); return false; }
    Event e = receive();
    if (e == expected) return true;
    switch (e) {
      case More: continue;
      case Auth: return fail("CHECK API KEY");
      case Limit: return fail("GEMINI LIMIT");
      case GoAway: return fail("SESSION EXPIRED");
      case Interrupted: return fail("INTERRUPTED");
      case BadData: return fail("REPLY FORMAT");
      default: return fail(reason ? reason : "GEMINI ERROR");
    }
  }
  return fail("SERVER TIMEOUT");
}

static bool connectLiveWithModel(const String& rawModel) {
  closeSession();
  frameLeft = 0;
  lastCloseCode = 0;
  lastCloseReason[0] = 0;
  decoder.beginTurn();

  tls = esp_transport_ssl_init();
  if (!tls) { failure("LOW MEMORY"); return false; }
  esp_transport_ssl_crt_bundle_attach(tls, esp_crt_bundle_attach);
  ws = esp_transport_ws_init(tls);
  if (!ws) { closeSession(); failure("LOW MEMORY"); return false; }

  static char wsPath[512];
  int pLen = snprintf(wsPath, sizeof(wsPath),
                      "/ws/google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=%s",
                      cfgGeminiKey.c_str());
  if (pLen <= 0 || pLen >= (int)sizeof(wsPath)) {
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

  if (esp_transport_connect(ws, "generativelanguage.googleapis.com", 443, 12000) != 0) {
    int status = esp_transport_ws_get_upgrade_request_status(ws);
    Serial.printf("Upgrade status %d | errno %d\n", status, errno);
    closeSession();
    failure(status == 429 ? "GEMINI LIMIT"
            : status == 400 || status == 401 || status == 403 ? "CHECK API KEY"
                                                              : "CHECK TLS / WI-FI");
    return false;
  }
  connected = true;
  opened = millis();

  String modelId = rawModel;
  modelId.trim();
  if (modelId.startsWith("models/")) modelId.remove(0, 7);
  if (modelId.length() == 0) modelId = J_MODEL;

  static char dynamicSetup[1024];
  int sLen = snprintf(dynamicSetup, sizeof(dynamicSetup),
                      "{\"setup\":{\"model\":\"models/%s\","
                      "\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],"
                      "\"speechConfig\":{\"voiceConfig\":{\"prebuiltVoiceConfig\":{\"voiceName\":\"%s\"}}}},"
                      "\"realtimeInputConfig\":{\"automaticActivityDetection\":{\"disabled\":true}},"
                      "\"systemInstruction\":{\"parts\":[{\"text\":\"You are Jarvis, a calm, witty AI desk assistant. Respond concisely in the language used. Keep answers under 30 words.\"}]}}}",
                      modelId.c_str(), J_VOICE);
  if (sLen <= 0 || sLen >= (int)sizeof(dynamicSetup)) {
    closeSession();
    failure("SETUP TOO LONG");
    return false;
  }

  if (!message(dynamicSetup)) {
    closeSession();
    failure("SETUP SEND FAILED");
    return false;
  }
  if (!waitFor(SetupOK)) {
    closeSession();
    return false;
  }
  return true;
}

static bool connectLive() {
  if (connected) return true;
  if (connectLiveWithModel(cfgGeminiModel)) return true;

  if (lastCloseCode == 1008 || lastCloseCode == 1007 || !strcmp(lastError, "KEY OR MODEL")) {
    for (int i = 0; i < fetchedModelCount; i++) {
      if (fetchedModels[i] == cfgGeminiModel) continue;
      if (fetchedModels[i].indexOf("live") < 0 && fetchedModels[i].indexOf("audio") < 0) continue;
      Serial.println("Retrying Gemini Live with fetched model: " + fetchedModels[i]);
      if (connectLiveWithModel(fetchedModels[i])) {
        cfgGeminiModel = fetchedModels[i];
        saveConfig(cfgWifiSsid, cfgWifiPass, cfgGeminiKey, cfgGeminiModel);
        return true;
      }
    }
  }
  return false;
}

static float roomLevel() {
#if ACTIVE_WAKE_TEMPLATE
  if (trained) return wake.floor;
#endif
  float sample[12];
  drainMic();
  for (int i = 0; i < 12; i++) {
    if (!capture(frame, 256)) return 120;
    float v = rms(frame, 256);
    int j = i;
    while (j > 0 && sample[j - 1] > v) { sample[j] = sample[j - 1]; --j; }
    sample[j] = v;
  }
  return sample[6];
}

static bool sendMic() {
  SpeechEnd detector(roomLevel());
  int16_t audio[640];
  statusFace("READY", Face::Awake);
  chime();
  drainMic();
  if (!message(startJSON)) { failure("SESSION CLOSED"); return false; }
  show("SPEAK NOW", true);
  uint32_t start = millis();
  for (size_t sent = 0; sent < 16000u * QUESTION_SECONDS; sent += 640) {
    if (cancelPressed()) { failure("CANCELLED"); return false; }
    if (!capture(audio, 640)) { failure("MIC READ ERROR"); return false; }
    float level = rms(audio, 640);
    Screen::level(level);
    size_t pre = sizeof(audioStart) - 1, out = 0;
    size_t suf = sizeof(audioEnd) - 1;
    memcpy(io, audioStart, pre);
    if (mbedtls_base64_encode((uint8_t*)io + pre, sizeof(io) - pre - suf - 1, &out,
                              (uint8_t*)audio, sizeof(audio)) != 0) {
      failure("ENCODER ERROR"); return false;
    }
    memcpy(io + pre + out, audioEnd, suf);
    if (!sendFrame(1, io, (int)(pre + out + suf))) { failure("AUDIO SEND FAILED"); return false; }
    if (detector.update(level, 640, sent + 640)) break;
  }
  Serial.printf("Speech gate %.0f | mic time %lu ms\n", detector.threshold, (unsigned long)(millis() - start));
  show("THINKING");
  if (!message(endJSON)) { failure("TURN SEND FAILED"); return false; }
  return true;
}

static bool question(bool manual = false) {
  (void)manual;
  reason = nullptr;
  decoder.beginTurn();
  if (!Speaker::begin()) return fail("LOW MEMORY");
  idlePoll();
  if (!connected) show("CONNECTING");
  if (!connectLive()) {
    Speaker::finish(true);
    return fail(reason ? reason : lastError);
  }
  if (!sendMic()) {
    closeSession();
    return fail(reason ? reason : lastError);
  }
  uint32_t end = millis();
  bool ok = waitFor(TurnDone);
  bool audioOK = Speaker::finish(!ok);
  if (!ok || !audioOK) {
    closeSession();
    return fail(reason ? reason : lastError);
  }
  lastDone = millis();
  if (!FOLLOW_UP_SECONDS) closeSession();
  if (!decoder.heard) {
    closeSession();
    return fail("NO AUDIO");
  }
  Serial.printf("First audio %lu ms after speech\n", (unsigned long)(Speaker::firstAt - end));
  lastError = "none";
  lastCloseReason[0] = 0;
  lastCloseCode = 0;
  paused = false;
  statusFace("READY", Face::Smile);
  delay(680);
  return true;
}
}  // namespace Cloud
