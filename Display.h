
#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Face.h"

#ifndef OLED_DRIVER_SH1106
#define OLED_DRIVER_SH1106 1
#endif

#ifndef FACE_FPS
#define FACE_FPS 12
#endif

#if OLED_DRIVER_SH1106
#include <U8g2lib.h>
// 128x64 SH1106 over HW I2C; SDA/SCL & address are configured in App.h
extern U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2Panel;
#else
#include <Adafruit_SSD1306.h>
extern Adafruit_SSD1306 panel;
#endif

extern bool displayOK;

namespace Screen {
static Face::State view;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t fb[Face::BUFFER_BYTES];
static TaskHandle_t animTask = nullptr;

static void set(const char* text, Face::Mood mood) {
  portENTER_CRITICAL(&lock);
  view.mood = mood;
  view.since = millis();
  view.energy = 0;
  if (text) {
    size_t n = strnlen(text, sizeof(view.title) - 1);
    memcpy(view.title, text, n);
    view.title[n] = 0;
  } else {
    view.title[0] = 0;
  }
  portEXIT_CRITICAL(&lock);
}

static void level(float rms) {
  if (rms < 0.f || isnan(rms)) rms = 0.f;
  uint8_t intensity = static_cast<uint8_t>(fminf(255.f, sqrtf(rms) * 2.6f));
  portENTER_CRITICAL(&lock);
  view.energy = intensity;
  portEXIT_CRITICAL(&lock);
}

static void drawText(int x, int y, const char* str) {
  if (!str || !displayOK) return;
  size_t len = strnlen(str, 32);
  int size = len <= 10 ? 2 : 1;
#if OLED_DRIVER_SH1106
  u8g2Panel.setFont(size == 2 ? u8g2_font_6x12_tr : u8g2_font_5x8_tr);
  u8g2Panel.setDrawColor(1);
  u8g2Panel.drawStr(x, y + (size == 2 ? 11 : 8), str);
#else
  panel.setTextSize(size);
  panel.setCursor(x, y);
  panel.print(str);
#endif
}

static void presentBuffer() {
#if OLED_DRIVER_SH1106
  uint8_t* dst = u8g2Panel.getBufferPtr();
  size_t bufBytes = static_cast<size_t>(u8g2Panel.getBufferTileHeight()) * 128u;
  if (dst && bufBytes >= sizeof(fb)) {
    memcpy(dst, fb, sizeof(fb));
    u8g2Panel.sendBuffer();
  }
#else
  uint8_t* dst = panel.getBuffer();
  if (dst) {
    panel.clearDisplay();
    memcpy(dst, fb, sizeof(fb));
    panel.display();
  }
#endif
}

static void animate(void*) {
  uint32_t fps = (FACE_FPS < 1) ? 12u : static_cast<uint32_t>(FACE_FPS);
  TickType_t tick = xTaskGetTickCount();
  Face::Canvas renderer{fb};

#if !OLED_DRIVER_SH1106
  panel.setTextSize(1);
  panel.setTextColor(SSD1306_WHITE);
  panel.setTextWrap(false);
#endif

  for (;;) {
    if (!displayOK) {
      tick = xTaskGetTickCount();
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }

    portENTER_CRITICAL(&lock);
    Face::State state = view;
    if (view.energy > 0) {
      view.energy = static_cast<uint8_t>((static_cast<uint16_t>(view.energy) * 85u) / 100u);
    }
    portEXIT_CRITICAL(&lock);

#if OLED_DRIVER_SH1106
    u8g2Panel.clearBuffer();
    renderer.draw(state, millis(), drawText);
    uint8_t* dst = u8g2Panel.getBufferPtr();
    size_t bufBytes = static_cast<size_t>(u8g2Panel.getBufferTileHeight()) * 128u;
    if (dst && bufBytes >= sizeof(fb)) {
      const uint8_t* src = renderer.pixels;
      for (size_t i = 0; i < sizeof(fb); ++i) dst[i] |= src[i];
      u8g2Panel.sendBuffer();
    }
#else
    renderer.draw(state, millis(), drawText);
    presentBuffer();
#endif
    vTaskDelayUntil(&tick, pdMS_TO_TICKS(1000u / fps));
  }
}

static void begin() {
  if (!displayOK || animTask) return;
  memset(fb, 0, sizeof(fb));
  if (xTaskCreatePinnedToCore(animate, "eyes", 6144, nullptr, 1, &animTask, 1) != pdPASS) {
    animTask = nullptr;
    displayOK = false;
    Serial.println("Eye task unavailable. Check heap.");
  }
}
}  // namespace Screen

static void setStatusLed(Face::Mood mood, bool listening) {
  bool on = listening || mood == Face::Boot || mood == Face::Link || mood == Face::Talk || mood == Face::Smile;
  digitalWrite(LED_PIN, on ? HIGH : LOW);
}

static void statusFace(const char* label, Face::Mood mood, bool listening = false) {
  setStatusLed(mood, listening);
  static char lastLabel[32] = "";
  static Face::Mood lastMood = Face::Boot;
  static uint32_t lastPrintMs = 0;
  const char* safeLabel = label ? label : "";
  uint32_t now = millis();
  if (strcmp(lastLabel, safeLabel) != 0 || lastMood != mood || (now - lastPrintMs) > 1500) {
    Serial.println(safeLabel);
    snprintf(lastLabel, sizeof(lastLabel), "%s", safeLabel);
    lastMood = mood;
    lastPrintMs = now;
  }
  Screen::set(safeLabel, mood);
}

static void show(const char* label, bool listen = false) {
  const char* safe = label ? label : "";
  auto mood = Face::Trouble;
  if (listen) mood = strstr(safe, "/3") ? Face::Learn : Face::Listen;
  else if (!strcmp(safe, "JARVIS V4") || !strcmp(safe, "JARVIS")) mood = Face::Boot;
  else if (!strcmp(safe, "SAY JARVIS") || !strcmp(safe, "READY")) mood = Face::Rest;
  else if (!strcmp(safe, "PLAYBACK") || !strcmp(safe, "SPEAKING")) mood = Face::Talk;
  else if (!strcmp(safe, "QUIET 1 SEC") || !strcmp(safe, "THINKING")) mood = Face::Think;
  else if (!strcmp(safe, "GOT IT") || !strcmp(safe, "TRAINED")) mood = Face::Smile;
  else if (!strcmp(safe, "JOINING WI-FI") || !strcmp(safe, "CONNECTING") || strstr(safe, "192.168")) mood = Face::Link;
  else if (!strcmp(safe, "LOCAL TEST")) mood = Face::Awake;
  statusFace(safe, mood, listen);
}

static void demo() {
  struct Shot { const char* title; Face::Mood mood; int ms; };
  const Shot shots[] = {
    {"JARVIS", Face::Boot, 850}, {"SAY JARVIS", Face::Rest, 3210},
    {"LISTENING", Face::Listen, 2150}, {"THINKING", Face::Think, 1780},
    {"SPEAKING", Face::Talk, 2320}, {"READY", Face::Smile, 1050},
    {"SLEEP", Face::Sleep, 1550}
  };
  for (const auto& shot : shots) {
    statusFace(shot.title, shot.mood, shot.mood == Face::Listen);
    for (int t = 0; t < shot.ms; t += 40) {
      if (shot.mood == Face::Listen || shot.mood == Face::Talk)
        Screen::level(3000.f + 2600.f * sinf(t * 0.019f));
      portal.handleClient();
      delay(40);
    }
  }
}
