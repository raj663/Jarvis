#pragma once
#include <Arduino.h>
#include <string.h>
#include <math.h>
#include "Face.h"

#ifndef OLED_DRIVER_SH1106
#define OLED_DRIVER_SH1106 1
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
static uint8_t fb[1024];

static void set(const char* text, Face::Mood mood) {
  portENTER_CRITICAL(&lock);
  view.mood = mood;
  view.since = millis();
  view.energy = 0;
  size_t n = strnlen(text, 21);
  memcpy(view.title, text, n);
  view.title[n] = 0;
  portEXIT_CRITICAL(&lock);
}

static void level(float rms) {
  uint8_t intensity = uint8_t(fminf(255.f, sqrtf(rms) * 2.6f));
  portENTER_CRITICAL(&lock);
  view.energy = intensity;
  portEXIT_CRITICAL(&lock);
}

static void drawText(int x, int y, const char* str) {
  int size = strlen(str) <= 10 ? 2 : 1;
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
  if (dst) {
    memcpy(dst, fb, sizeof(fb));
    u8g2Panel.sendBuffer();
  }
#else
  uint8_t* dst = panel.getBuffer();
  if (dst) {
    memcpy(dst, fb, sizeof(fb));
    panel.display();
  }
#endif
}

static void animate(void*) {
  TickType_t tick = xTaskGetTickCount();
  Face::Canvas renderer{fb};

#if !OLED_DRIVER_SH1106
  panel.setTextSize(1);
  panel.setTextColor(SSD1306_WHITE);
  panel.setTextWrap(false);
#endif

  for (;;) {
    portENTER_CRITICAL(&lock);
    Face::State state = view;
    if (view.energy > 0) view.energy = view.energy * 85 / 100;
    portEXIT_CRITICAL(&lock);

#if OLED_DRIVER_SH1106
    u8g2Panel.clearBuffer();
    renderer.draw(state, millis(), drawText);
    uint8_t* dst = u8g2Panel.getBufferPtr();
    if (dst) {
      // Merge canvas bits into U8g2's active page buffer before sendBuffer
      uint8_t* src = renderer.pixels;
      for (size_t i = 0; i < sizeof(fb); ++i) dst[i] |= src[i];
      u8g2Panel.sendBuffer();
    }
#else
    renderer.draw(state, millis(), drawText);
    presentBuffer();
#endif
    vTaskDelayUntil(&tick, pdMS_TO_TICKS(1000 / FACE_FPS));
  }
}

static void begin() {
  if (!displayOK) return;
  if (xTaskCreatePinnedToCore(animate, "eyes", 4096, nullptr, 1, nullptr, 1) != pdPASS) {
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
  Serial.println(label);
  Screen::set(label, mood);
}

static void show(const char* label, bool listen = false) {
  auto mood = Face::Trouble;
  if (listen) mood = strstr(label, "/3") ? Face::Learn : Face::Listen;
  else if (!strcmp(label, "JARVIS V4") || !strcmp(label, "JARVIS")) mood = Face::Boot;
  else if (!strcmp(label, "SAY JARVIS") || !strcmp(label, "READY")) mood = Face::Rest;
  else if (!strcmp(label, "PLAYBACK") || !strcmp(label, "SPEAKING")) mood = Face::Talk;
  else if (!strcmp(label, "QUIET 1 SEC") || !strcmp(label, "THINKING")) mood = Face::Think;
  else if (!strcmp(label, "GOT IT") || !strcmp(label, "TRAINED")) mood = Face::Smile;
  else if (!strcmp(label, "JOINING WI-FI") || !strcmp(label, "CONNECTING") || strstr(label, "192.168")) mood = Face::Link;
  else if (!strcmp(label, "LOCAL TEST")) mood = Face::Awake;
  statusFace(label, mood, listen);
}

static void demo() {
  struct Shot { const char* title; Face::Mood mood; int ms; };
  const Shot shots[] = {
    {"JARVIS", Face::Boot, 850}, {"SAY JARVIS", Face::Rest, 3210},
    {"LISTENING", Face::Listen, 2150}, {"THINKING", Face::Think, 1780},
    {"SPEAKING", Face::Talk, 2320}, {"READY", Face::Smile, 1050},
    {"SLEEP", Face::Sleep, 1550}
  };
  for (auto shot : shots) {
    statusFace(shot.title, shot.mood, shot.mood == Face::Listen);
    for (int t = 0; t < shot.ms; t += 40) {
      if (shot.mood == Face::Listen || shot.mood == Face::Talk)
        Screen::level(3000 + 2600 * sinf(t * .019f));
      delay(40);
    }
  }
}
