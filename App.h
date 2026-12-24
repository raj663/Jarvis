#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <Preferences.h>
#include <esp_log.h>
#include <esp_crt_bundle.h>
#include <mbedtls/base64.h>
#include <time.h>
#include "Settings.h"

#ifndef OLED_DRIVER_SH1106
#define OLED_DRIVER_SH1106 1
#endif

#if OLED_DRIVER_SH1106
#include <U8g2lib.h>
#else
#include <Adafruit_SSD1306.h>
#endif

#ifndef EI_WAKE_READY
#define EI_WAKE_READY 0
#endif

#if WAKE_MODE == 0 || (WAKE_MODE == 1 && !EI_WAKE_READY)
#include "Templates.h"
static Templates::Detector wake;
static bool trained = false;
static int training = -1;
static Templates::Take take;
static int retries = 0;
#define ACTIVE_WAKE_TEMPLATE 1
#else
#define ACTIVE_WAKE_TEMPLATE 0
#endif

// ESP32 Arduino Core 3.1.1 compatible (0-arg I2S constructors)
static I2SClass mic;
static I2SClass amp;

#if OLED_DRIVER_SH1106
static U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2Panel(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
#else
static Adafruit_SSD1306 panel(128, 64, &Wire, -1);
#endif

static WebServer portal(80);
static DNSServer dnsServer;
static bool hotspotActive = false;

static String cfgWifiSsid = J_WIFI_NAME;
static String cfgWifiPass = J_WIFI_PASS;
static String cfgGeminiKey = J_GEMINI_KEY;
static String cfgGeminiModel = J_MODEL;
static String ledCmdMode = "off"; // on, off, blink
static unsigned long lastLedBlink = 0;
static bool ledBlinkState = false;

static constexpr int MAX_FETCHED_MODELS = 20;
static String fetchedModels[MAX_FETCHED_MODELS];
static int fetchedModelCount = 0;
static uint32_t lastModelFetchMs = 0;
static int lastModelHttpCode = 0;
static String lastModelError = "";
static bool timeSynced = false;
static uint32_t wifiDisconnects = 0;
static uint32_t lastWifiAttemptMs = 0;

bool displayOK = false;
static bool hardware = false, meter = false;
static int16_t frame[256];
static int32_t rx[512];
static int16_t tx[1024];
static uint32_t lastLog = 0;
static bool asleep = false;
static float dc = 0;

static String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '\\') out += "\\\\";
    else if (c == '\"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else out += c;
  }
  return out;
}

static String normalizeModelId(String m) {
  m.trim();
  if (m.startsWith("models/")) m.remove(0, 7);
  return m;
}

static bool cloudConfigured() {
  return cfgWifiSsid.length() > 0 && cfgGeminiKey.length() > 0;
}

static void configureTlsClient(WiFiClientSecure& client, uint32_t timeoutMs) {
#if defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE)
  extern const uint8_t x509_crt_bundle_start[] asm("_binary_x509_crt_bundle_start");
  extern const uint8_t x509_crt_bundle_end[] asm("_binary_x509_crt_bundle_end");
  if (x509_crt_bundle_end > x509_crt_bundle_start) {
    client.setCACertBundle(x509_crt_bundle_start, size_t(x509_crt_bundle_end - x509_crt_bundle_start));
  } else {
    client.setInsecure();
  }
#else
  client.setInsecure();
#endif
  client.setTimeout(timeoutMs / 1000 > 0 ? timeoutMs / 1000 : 5);
}

static void loadConfig() {
  Preferences p;
  if (p.begin("jarvis_cfg", true)) {
    String s = p.getString("ssid", "");
    String pw = p.getString("pass", "");
    String k = p.getString("gkey", "");
    String m = p.getString("gmodel", "");
    if (s.length()) cfgWifiSsid = s;
    if (pw.length()) cfgWifiPass = pw;
    if (k.length()) cfgGeminiKey = k;
    if (m.length()) cfgGeminiModel = normalizeModelId(m);
    p.end();
  }
}

static void saveConfig(const String& ssid, const String& pass, const String& gkey, const String& gmodel) {
  String cleanModel = normalizeModelId(gmodel);
  if (cleanModel.length() == 0) cleanModel = J_MODEL;
  Preferences p;
  if (p.begin("jarvis_cfg", false)) {
    p.putString("ssid", ssid);
    p.putString("pass", pass);
    p.putString("gkey", gkey);
    p.putString("gmodel", cleanModel);
    p.end();
  }
  cfgWifiSsid = ssid;
  cfgWifiPass = pass;
  cfgGeminiKey = gkey;
  cfgGeminiModel = cleanModel;
}

static void syncClock() {
  configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
  for (int i = 0; i < 20; i++) {
    if (time(nullptr) > 1700000000) {
      timeSynced = true;
      return;
    }
    delay(200);
  }
  timeSynced = (time(nullptr) > 1700000000);
}

static bool fetchAvailableModels(bool autoSelectIfNeeded = true) {
  lastModelError = "";
  lastModelHttpCode = 0;
  if (cfgGeminiKey.length() == 0) {
    lastModelError = "missing_api_key";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    lastModelError = "wifi_not_connected";
    return false;
  }

  WiFiClientSecure client;
  configureTlsClient(client, MODEL_FETCH_TIMEOUT_MS);

  String url = String(J_MODELS_URL) + "?key=" + cfgGeminiKey;
  HTTPClient http;
  if (!http.begin(client, url)) {
    lastModelError = "http_begin_failed";
    return false;
  }
  http.setTimeout(MODEL_FETCH_TIMEOUT_MS);

  int code = http.GET();
  lastModelHttpCode = code;
  if (code != HTTP_CODE_OK) {
    lastModelError = "http_" + String(code);
    Serial.printf("Model fetch failed: HTTP %d\n", code);
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  fetchedModelCount = 0;
  int pos = 0;
  while (fetchedModelCount < MAX_FETCHED_MODELS) {
    int keyIdx = body.indexOf("\"name\"", pos);
    if (keyIdx < 0) break;
    int colon = body.indexOf(':', keyIdx);
    if (colon < 0) break;
    int q1 = body.indexOf('"', colon + 1);
    if (q1 < 0) break;
    int q2 = body.indexOf('"', q1 + 1);
    if (q2 < 0) break;

    String id = normalizeModelId(body.substring(q1 + 1, q2));
    if (id.startsWith("gemini-") &&
        (id.indexOf("live") >= 0 || id.indexOf("flash") >= 0 || id.indexOf("audio") >= 0)) {
      bool dup = false;
      for (int i = 0; i < fetchedModelCount; i++) {
        if (fetchedModels[i] == id) { dup = true; break; }
      }
      if (!dup) fetchedModels[fetchedModelCount++] = id;
    }
    pos = q2 + 1;
  }
  lastModelFetchMs = millis();

  if (autoSelectIfNeeded && fetchedModelCount > 0) {
    bool currentExists = false;
    for (int i = 0; i < fetchedModelCount; i++) {
      if (fetchedModels[i] == cfgGeminiModel) { currentExists = true; break; }
    }
    if (!currentExists) {
      int chosen = 0;
      for (int i = 0; i < fetchedModelCount; i++) {
        if (fetchedModels[i].indexOf("live") >= 0 || fetchedModels[i].indexOf("native-audio") >= 0) {
          chosen = i;
          break;
        }
      }
      cfgGeminiModel = fetchedModels[chosen];
      saveConfig(cfgWifiSsid, cfgWifiPass, cfgGeminiKey, cfgGeminiModel);
      Serial.println("Auto-selected Gemini model: " + cfgGeminiModel);
    }
  }
  return fetchedModelCount > 0;
}

static void updateCmdLed() {
  if (ledCmdMode == "on") digitalWrite(LED_CMD_PIN, HIGH);
  else if (ledCmdMode == "off") digitalWrite(LED_CMD_PIN, LOW);
  else if (ledCmdMode == "blink") {
    if (millis() - lastLedBlink > 300) {
      lastLedBlink = millis();
      ledBlinkState = !ledBlinkState;
      digitalWrite(LED_CMD_PIN, ledBlinkState ? HIGH : LOW);
    }
  }
}

#include "Display.h"

static bool capture(int16_t *out, size_t count) {
  while (count) {
    size_t n = count > 256 ? 256 : count;
    size_t need = n * 8;
    if (mic.readBytes((char *)rx, need) != need) return false;
    for (size_t i = 0; i < n; i++) {
      int32_t x = rx[i * 2] >> MIC_SHIFT;
      dc += (x - dc) / 128.0f;
      *out++ = int16_t(constrain(x - dc, -32768.f, 32767.f));
    }
    count -= n;
  }
  return true;
}

static float rms(const int16_t *p, size_t n) {
  float s = 0;
  for (size_t i = 0; i < n; i++) s += float(p[i]) * p[i];
  return sqrtf(s / n);
}

static void drainMic() {
  for (int i = 0; i < 8; i++)
    if (!capture(frame, 256)) break;
}

static bool play(const int16_t *p, size_t n, uint32_t rate) {
  if (amp.txSampleRate() != rate &&
      !amp.configureTX(rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
    return false;
  while (n) {
    size_t a = n > 512 ? 512 : n;
    Screen::level(rms(p, a));
    for (size_t i = 0; i < a; i++)
      tx[2 * i] = tx[2 * i + 1] = int32_t(p[i]) * VOLUME_PERCENT / 100;
    if (amp.write((uint8_t *)tx, a * 4) != a * 4) return false;
    n -= a;
    p += a;
  }
  return true;
}

static void chime() {
  int16_t part[160];
  for (int f : {660, 990}) {
    for (int k = 0; k < 6; k++) {
      for (int i = 0; i < 160; i++) {
        int t = k * 160 + i;
        part[i] = int16_t(8500 * sinf(6.2831853f * f * t / 16000) * sinf(3.14159265f * t / 960));
      }
      play(part, 160, 16000);
    }
  }
  delay(114);
}

static void echoTest() {
  constexpr int n = 24000;
  auto *clip = (int16_t *)malloc(n * 2);
  if (!clip) { show("LOW MEMORY"); delay(1200); return; }
  drainMic();
  show("SPEAK 1.5s", true);
  bool ok = true;
  for (int i = 0; i < n; i += 480) {
    if (!capture(clip + i, 480)) { ok = false; break; }
    Screen::level(rms(clip + i, 480));
  }
  if (ok) {
    show("PLAYBACK");
    ok = play(clip, n, 16000);
    delay(160);
  }
  if (!ok) { show("AUDIO ERROR"); delay(1400); }
  free(clip);
}

#include "GeminiLive.h"

static void setupPortalRoutes() {
  portal.on("/", HTTP_GET, []() {
    String optionsHtml;
    for (int i = 0; i < fetchedModelCount; i++) {
      String sel = (fetchedModels[i] == cfgGeminiModel) ? " selected" : "";
      optionsHtml += "<option value='" + jsonEscape(fetchedModels[i]) + "'" + sel + ">" +
                     jsonEscape(fetchedModels[i]) + "</option>";
    }
    if (optionsHtml.length() == 0) {
      optionsHtml = "<option value='" + jsonEscape(cfgGeminiModel) + "' selected>" +
                    jsonEscape(cfgGeminiModel) + "</option>";
    }

    String html = "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Jarvis ESP32 Setup</title></head><body style='font-family:sans-serif;max-width:460px;margin:20px auto'>"
                  "<h2>Jarvis AI Setup</h2>"
                  "<form method='POST' action='/save'>"
                  "<label>Wi-Fi SSID</label><br><input name='ssid' style='width:100%' value='" + jsonEscape(cfgWifiSsid) + "' required><br><br>"
                  "<label>Wi-Fi Password</label><br><input name='pass' type='password' style='width:100%' value='" + jsonEscape(cfgWifiPass) + "'><br><br>"
                  "<label>Gemini API Key</label><br><input name='gkey' style='width:100%' value='" + jsonEscape(cfgGeminiKey) + "' required><br><br>"
                  "<label>Active Gemini Model</label><br><select name='gmodel_select' style='width:100%' onchange='document.getElementById(\"gm\").value=this.value'>" +
                  optionsHtml + "</select><br><br>"
                  "<input id='gm' name='gmodel' style='width:100%' value='" + jsonEscape(cfgGeminiModel) + "' required><br><br>"
                  "<button type='submit' style='padding:10px 18px'>Save & Reboot</button></form>"
                  "<hr><h3>Controls</h3>"
                  "<p>GPIO 18 LED: <a href='/led?state=on'>ON</a> | <a href='/led?state=off'>OFF</a> | <a href='/led?state=blink'>BLINK</a></p>"
                  "<p>Display Mood: <a href='/face?mood=rest'>REST</a> | <a href='/face?mood=listen'>LISTEN</a> | "
                  "<a href='/face?mood=think'>THINK</a> | <a href='/face?mood=talk'>TALK</a> | "
                  "<a href='/face?mood=smile'>SMILE</a> | <a href='/face?mood=sleep'>SLEEP</a> | <a href='/face?mood=demo'>DEMO</a></p>"
                  "<p>Action: <a href='/models'>Auto-Fetch Models</a> | <a href='/ask'>Talk Now</a> | <a href='/status'>Status JSON</a></p>"
                  "</body></html>";
    portal.send(200, "text/html", html);
  });

  portal.on("/models", HTTP_GET, []() {
    bool ok = fetchAvailableModels(true);
    String list = "[";
    for (int i = 0; i < fetchedModelCount; i++) {
      if (i) list += ",";
      list += "\"" + jsonEscape(fetchedModels[i]) + "\"";
    }
    list += "]";
    String json = "{\"ok\":" + String(ok ? "true" : "false") +
                  ",\"httpCode\":" + String(lastModelHttpCode) +
                  ",\"error\":\"" + jsonEscape(lastModelError) +
                  "\",\"activeModel\":\"" + jsonEscape(cfgGeminiModel) +
                  "\",\"models\":" + list + "}";
    portal.send(200, "application/json", json);
  });

  portal.on("/save", HTTP_POST, []() {
    String s = portal.arg("ssid");
    String pw = portal.arg("pass");
    String k = portal.arg("gkey");
    String m = portal.arg("gmodel");
    if (m.length() == 0) m = portal.arg("gmodel_select");
    s.trim(); k.trim(); m.trim();
    saveConfig(s, pw, k, m);
    portal.send(200, "text/html", "<h3>Saved! Rebooting ESP32...</h3>");
    delay(600);
    ESP.restart();
  });

  portal.on("/led", HTTP_GET, []() {
    String st = portal.arg("state");
    st.toLowerCase();
    if (st == "on" || st == "off" || st == "blink") ledCmdMode = st;
    portal.send(200, "application/json", "{\"led18\":\"" + jsonEscape(ledCmdMode) + "\"}");
  });

  portal.on("/face", HTTP_GET, []() {
    String mood = portal.arg("mood");
    mood.toLowerCase();
    if (mood == "rest") statusFace("READY", Face::Rest, false);
    else if (mood == "listen") statusFace("LISTENING", Face::Listen, true);
    else if (mood == "think") statusFace("THINKING", Face::Think, false);
    else if (mood == "talk") statusFace("SPEAKING", Face::Talk, false);
    else if (mood == "smile") statusFace("READY", Face::Smile, false);
    else if (mood == "sleep") statusFace("SLEEP", Face::Sleep, false);
    else if (mood == "demo") {
      portal.send(200, "application/json", "{\"face\":\"demo\"}");
      demo();
      return;
    } else {
      portal.send(400, "application/json", "{\"error\":\"unknown mood\"}");
      return;
    }
    portal.send(200, "application/json", "{\"face\":\"" + jsonEscape(mood) + "\"}");
  });

  portal.on("/status", HTTP_GET, []() {
    String ip = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
    String json = "{\"wifi\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") +
                  ",\"rssi\":" + String(WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0) +
                  ",\"disconnects\":" + String(wifiDisconnects) +
                  ",\"timeSynced\":" + String(timeSynced ? "true" : "false") +
                  ",\"ip\":\"" + jsonEscape(ip) +
                  "\",\"model\":\"" + jsonEscape(cfgGeminiModel) +
                  "\",\"modelHttp\":" + String(lastModelHttpCode) +
                  ",\"modelError\":\"" + jsonEscape(lastModelError) +
                  "\",\"fetchedCount\":" + String(fetchedModelCount) +
                  ",\"led18\":\"" + jsonEscape(ledCmdMode) +
                  "\",\"display\":" + String(displayOK ? "true" : "false") +
                  ",\"connected\":" + String(Cloud::connected ? "true" : "false") +
                  ",\"paused\":" + String(Cloud::paused ? "true" : "false") +
                  ",\"heap\":" + String(ESP.getFreeHeap()) +
                  ",\"lastError\":\"" + jsonEscape(String(Cloud::lastError)) +
                  "\",\"wsClose\":\"" + jsonEscape(String(Cloud::lastCloseReason)) + "\"}";
    portal.send(200, "application/json", json);
  });

  portal.on("/ask", HTTP_GET, []() {
    portal.send(200, "application/json", "{\"status\":\"triggered\"}");
    Cloud::question(true);
  });

  portal.onNotFound([]() {
    String target = (WiFi.status() == WL_CONNECTED) ? ("http://" + WiFi.localIP().toString() + "/") : "http://192.168.4.1/";
    portal.sendHeader("Location", target);
    portal.send(302, "text/plain", "");
  });
  portal.begin();
}

static void startHotspotPortal() {
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  WiFi.setTxPower(WIFI_POWER_15dBm);
  IPAddress apIP(192, 168, 4, 1);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  WiFi.softAP("Jarvis-ESP32-Setup");
  dnsServer.stop();
  dnsServer.start(53, "*", apIP);
  hotspotActive = true;
  setupPortalRoutes();
  show("AP 192.168.4.1");
  Serial.println("Setup Hotspot active: Jarvis-ESP32-Setup -> http://192.168.4.1");
  chime();
}

static void maintainWiFi() {
  if (hotspotActive || cfgWifiSsid.length() == 0) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (!timeSynced && time(nullptr) > 1700000000) timeSynced = true;
    return;
  }
  uint32_t now = millis();
  if (now - lastWifiAttemptMs < 8000) return;
  lastWifiAttemptMs = now;
  wifiDisconnects++;
  Serial.printf("Wi-Fi reconnect #%lu...\n", (unsigned long)wifiDisconnects);
  WiFi.disconnect();
  WiFi.begin(cfgWifiSsid.c_str(), cfgWifiPass.c_str());
}

#if ACTIVE_WAKE_TEMPLATE
static bool measureRoom() {
  show("QUIET 1 SEC");
  drainMic();
  float levels[64];
  for (float &v : levels) {
    if (!capture(frame, 256)) { show("MIC READ ERROR"); return false; }
    v = rms(frame, 256);
  }
  wake.calibrate(levels);
  return true;
}
#endif

static void idle() {
  digitalWrite(LED_PIN, LOW);
  drainMic();
#if ACTIVE_WAKE_TEMPLATE
  wake.reset();
  if (training >= 0) {
    show(training == 0 ? "1/3 SAY JARVIS" : training == 1 ? "2/3 SAY JARVIS" : "3/3 SAY JARVIS", true);
    take.clear();
    return;
  }
  show(Cloud::paused ? "PAUSED" : (trained ? "SAY JARVIS" : "READY"));
#elif WAKE_MODE == 1 && EI_WAKE_READY
  if (!JarvisWake::begin()) show("CHECK MODEL");
  else show(Cloud::paused ? "PAUSED" : "SAY JARVIS");
#else
  show("READY");
#endif
}

static void ask(bool manual = false) {
  if (!Cloud::allowed(manual)) { if (manual) idle(); return; }
  if (!cloudConfigured()) { show("AP 192.168.4.1"); chime(); echoTest(); idle(); return; }
  if (WiFi.status() != WL_CONNECTED) { maintainWiFi(); show("CHECK WI-FI"); delay(1300); idle(); return; }
  if (!timeSynced && time(nullptr) < 1700000000) syncClock();
  bool ok = Cloud::question(manual);
  if (!ok) {
    Serial.printf("Cloud::question failed. lastError=%s wsClose=%s\n", Cloud::lastError, Cloud::lastCloseReason);
    delay(1600);
  }
  idle();
}

static void initDisplayHardware() {
  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(100000);
  Wire.beginTransmission(OLED_ADDRESS);
  bool found = (Wire.endTransmission() == 0);

#if OLED_DRIVER_SH1106
  u8g2Panel.setI2CAddress(OLED_ADDRESS << 1);
  displayOK = found && u8g2Panel.begin();
#else
  displayOK = found && panel.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, false, false);
  if (displayOK) {
    panel.ssd1306_command(SSD1306_SETCONTRAST);
    panel.ssd1306_command(0x8F);
  }
#endif

  if (!displayOK) Serial.println("OLED unavailable. Continuing without display.");
}

static void startJarvis() {
  Serial.begin(115200);
  delay(400);
  pinMode(LED_PIN, OUTPUT);
  pinMode(LED_CMD_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  digitalWrite(LED_CMD_PIN, LOW);

  loadConfig();
  initDisplayHardware();
  esp_log_level_set("TRANSPORT_WS", ESP_LOG_NONE);

  Screen::begin();
  show("JARVIS V4");
  delay(860);

  mic.setPins(MIC_CLK, MIC_WS, -1, MIC_DATA);
  amp.setPins(AMP_CLK, AMP_WS, AMP_DATA, -1);
  mic.setTimeout(600);
  hardware = mic.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO) &&
             amp.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  if (!hardware) { show("I2S SETUP ERROR"); return; }

#if ACTIVE_WAKE_TEMPLATE
  Templates::init();
  Preferences pref;
  if (pref.begin("jarvis", true)) {
    trained = pref.getBytesLength("v1") == sizeof wake.bank &&
              pref.getBytes("v1", &wake.bank, sizeof wake.bank) == sizeof wake.bank;
    pref.end();
  }
#endif

  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
      wifiDisconnects++;
      Serial.printf("Wi-Fi disconnected (reason=%d)\n", info.wifi_sta_disconnected.reason);
    } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
      Serial.println("Wi-Fi IP: " + WiFi.localIP().toString());
    }
  });

  if (cloudConfigured()) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setTxPower(WIFI_POWER_15dBm);
    WiFi.setAutoReconnect(true);
    WiFi.begin(cfgWifiSsid.c_str(), cfgWifiPass.c_str());
    lastWifiAttemptMs = millis();
    show("JOINING WI-FI");
    for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED; i++) delay(250);
    if (WiFi.status() == WL_CONNECTED) {
      syncClock();
#if J_MODEL_AUTO_FETCH
      fetchAvailableModels(true);
#endif
      setupPortalRoutes();
      Serial.println("Connected! Portal IP: " + WiFi.localIP().toString());
    } else {
      startHotspotPortal();
    }
  } else {
    startHotspotPortal();
  }

  Serial.println("g talk | p sleep | d eye demo | s tone | m mic meter | e echo | t train | x erase | i info | c close session");
#if ACTIVE_WAKE_TEMPLATE
  if (trained && !hotspotActive) measureRoom();
#endif
  if (!hotspotActive) idle();
}

static void runJarvis() {
  if (!hardware) { delay(1000); return; }
  portal.handleClient();
  if (hotspotActive) dnsServer.processNextRequest();
  else maintainWiFi();
  updateCmdLed();

  int cmd = Serial.read();
  Cloud::idlePoll();
  if (cmd == 'i') {
    Serial.printf("Configured=%d WiFi=%d RSSI=%d Disc=%lu NTP=%d IP=%s Model=%s HTTP=%d Err=%s Heap=%u\n",
                  cloudConfigured(), WiFi.status() == WL_CONNECTED,
                  (WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0),
                  (unsigned long)wifiDisconnects, timeSynced,
                  (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "192.168.4.1"),
                  cfgGeminiModel.c_str(), lastModelHttpCode, lastModelError.c_str(), ESP.getFreeHeap());
  }
  if (cmd == 'c') { Cloud::closeSession(); Serial.println("Session closed."); }
  if (cmd == 'p') {
    asleep = !asleep; meter = false; Cloud::closeSession();
    if (asleep) statusFace("PAUSED", Face::Sleep);
    else { statusFace("HELLO", Face::Smile); delay(550); idle(); }
    return;
  }
  if (asleep) { delay(24); return; }
  if (cmd == 'd') { Cloud::closeSession(); demo(); idle(); return; }
  if (cmd == 'm') meter = !meter;
  if (cmd == 's') { chime(); idle(); return; }
  if (cmd == 'e') { echoTest(); idle(); return; }
  if (cmd == 'g') { ask(true); return; }

#if ACTIVE_WAKE_TEMPLATE
  if (cmd == 'x' || cmd == 't') {
    if (cmd == 'x') {
      Preferences p;
      if (p.begin("jarvis", false)) { p.remove("v1"); p.end(); }
      memset(&wake.bank, 0, sizeof wake.bank);
      trained = false;
    } else {
      meter = false;
      if (measureRoom()) training = 0;
    }
    idle();
    return;
  }
#endif

  if (hotspotActive) { delay(10); return; }
  if (!capture(frame, 256)) { delay(100); return; }
  float level = rms(frame, 256);
  if (meter && millis() - lastLog > 250) { Serial.printf("RMS %.1f\n", level); lastLog = millis(); }

#if ACTIVE_WAKE_TEMPLATE
  if ((!trained || Cloud::paused) && training < 0) return;
  if (training >= 0) {
    Screen::level(level);
    if (!take.add(frame, level)) return;
    bool accepted = take.finish(wake);
    if (!accepted) {
      show(wake.peak < 4 ? "NO MIC SIGNAL" : "RETRY CLOSER");
      delay(1400);
      if (++retries >= 3) { training = -1; show("SEND t TO RETRY"); delay(1500); }
      idle();
      return;
    }
    retries = 0;
    show("GOT IT");
    delay(800);
    static Templates::Bank pending;
    pending.clips[training++] = wake.cur;
    if (training == 3) {
      wake.bank = pending;
      Preferences p;
      bool saved = false;
      if (p.begin("jarvis", false)) {
        saved = p.putBytes("v1", &wake.bank, sizeof wake.bank) == sizeof wake.bank;
        p.end();
      }
      trained = true; training = -1;
      show(saved ? "TRAINED" : "RAM ONLY");
      delay(800);
    }
    idle();
    return;
  }
  if (!wake.feed(frame, level)) return;
  float score = wake.score();
  wake.reset();
  if (score <= MATCH_LIMIT) ask();
#elif WAKE_MODE == 1 && EI_WAKE_READY
  if (Cloud::paused) return;
  auto status = JarvisWake::feed(frame, 256);
  if (status == JarvisWake::Detected) ask();
  if (status == JarvisWake::Error) { show("MODEL ERROR"); delay(1200); idle(); }
#endif
}
