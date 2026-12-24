#pragma once
#include <stdint.h>

// --- USER PIN CONFIGURATION (ESP32 DevKit V1 - 30 Pin) ---
constexpr int MIC_CLK = 26, MIC_WS = 25, MIC_DATA = 32;
constexpr int AMP_CLK = 14, AMP_WS = 33, AMP_DATA = 27;
constexpr int OLED_SDA = 4, OLED_SCL = 15;
constexpr int LED_CMD_PIN = 18;   // Voice command / status LED (220R -> Anode, Cathode -> GND)
constexpr int LED_PIN = 2;        // Built-in D2 / Mic listening LED
constexpr int OLED_ADDRESS = 0x3C;

// Keep 1 so the working SH1106 (U8g2) display & animation path is preserved
#ifndef OLED_DRIVER_SH1106
#define OLED_DRIVER_SH1106 1
#endif

// Default fallback values (can be updated via Wi-Fi Setup Portal at 192.168.4.1)
#define J_WIFI_NAME ""
#define J_WIFI_PASS ""
#define J_GEMINI_KEY ""
#define J_MODEL "gemini-2.5-flash-native-audio-preview-12-2025"
#define J_VOICE "Charon"

// Dynamic model discovery from Gemini API for the active key/plan
#define J_MODEL_AUTO_FETCH 1
#define J_MODELS_URL "https://generativelanguage.googleapis.com/v1beta/models"
constexpr uint32_t MODEL_FETCH_TIMEOUT_MS = 8000;

constexpr unsigned FOLLOW_UP_SECONDS = 35;
constexpr int END_PAUSE_MS = 720;
constexpr int FACE_FPS = 12;
constexpr int VOLUME_PERCENT = 25;   // Safe start to avoid ultrasonic/high-pitched whine
constexpr int MIC_SHIFT = 13;
constexpr float MATCH_LIMIT = 0.48f;
constexpr int QUESTION_SECONDS = 7;

// 0 = Always-on / template mode (buttonless + 3-take 't' training), 1 = Edge Impulse wake, 2 = serial/portal trigger
#ifndef WAKE_MODE
#define WAKE_MODE 0
#endif

#ifndef EI_WAKE_READY
#define EI_WAKE_READY 0
#endif

#if WAKE_MODE == 1
#if defined(__has_include)
#if __has_include(<Jarvis_inferencing.h>) && __has_include("JarvisWakeup.h")
#include <Jarvis_inferencing.h>
#include "JarvisWakeup.h"
#undef EI_WAKE_READY
#define EI_WAKE_READY 1
static_assert(EI_CLASSIFIER_FREQUENCY == 16000, "Export a 16 kHz microphone model.");
#elif __has_include(<Jarvis_inferencing.h>) && __has_include("JarvisWake.h")
#include <Jarvis_inferencing.h>
#include "JarvisWake.h"
#undef EI_WAKE_READY
#define EI_WAKE_READY 1
static_assert(EI_CLASSIFIER_FREQUENCY == 16000, "Export a 16 kHz microphone model.");
#endif
#endif
#endif

static_assert(FOLLOW_UP_SECONDS <= 75 && END_PAUSE_MS >= 400 && END_PAUSE_MS <= 1800 &&
              FACE_FPS >= 10 && FACE_FPS <= 24, "Check timing settings");
static_assert(VOLUME_PERCENT > 0 && VOLUME_PERCENT <= 100 && MIC_SHIFT >= 9 && MIC_SHIFT <= 20,
              "Check audio settings");
