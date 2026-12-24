#pragma once
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <mbedtls/base64.h>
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
  if (!ws || !data || n <= 0) return false;
  return esp_transport_ws_send_raw(ws, ws_transport_opcodes_t(0x80 | op), data, n, 4000) == n;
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
  if (op == 9) {
    if (n > 0 && !sendFrame(10, io, n)) return Blocked;
    return More;
  }
  if (op == 10 || n <= 0) return More;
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

  String trimmedKey = cfgGeminiKey;
  trimmedKey.trim();
  if (trimmedKey.length() == 0) {
    failure("CHECK API KEY");
    return false;
  }

  tls = esp_transport_ssl_init();
  if (!tls) { failure("LOW MEMORY"); return false; }
  esp_transport_ssl_crt_bundle_attach(tls, esp_crt_bundle_attach);
  ws = esp_transport_ws_init(tls);
  if (!ws) { closeSession(); failure("LOW MEMORY"); return false; }

  static char wsPath[512];
  int pLen = snprintf(wsPath, sizeof(wsPath),
                      "/ws/google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=%s",
                      trimmedKey.c_str());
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

  if (esp_transport_connect(ws, "generativelanguage.googleapis.
  
