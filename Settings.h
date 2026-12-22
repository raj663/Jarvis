#pragma once
// --- USER PIN CONFIGURATION (ESP32 DevKit V1 - 30 Pin) ---
constexpr int MIC_CLK = 26, MIC_WS = 25, MIC_DATA = 32;
constexpr int AMP_CLK = 14, AMP_WS = 33, AMP_DATA = 27;
constexpr int OLED_SDA = 4, OLED_SCL = 15;
constexpr int LED_CMD_PIN = 18;   // Voice command / status LED
constexpr int LED_PIN = 2;        // Built-in D2 / Mic listening LED
constexpr int OLED_ADDRESS = 0x3C;

// OLED driver selection: 0 = SSD1306 (Adafruit_SSD1306), 1 = SH1106 (if white/garbled screen)
#define OLED_DRIVER_SH1106 0

// Default fallback values (can be updated via Wi-Fi Setup Portal at 192.168.4.1)
#define J_WIFI_NAME ""
#define J_WIFI_PASS ""
#define J_GEMINI_KEY ""
#define J_MODEL "gemini-2.5-flash-native-audio-preview-12-2025"
#define J_VOICE "Charon"

constexpr unsigned FOLLOW_UP_SECONDS = 35;
constexpr int END_PAUSE_MS = 720;
constexpr int FACE_FPS = 12;
constexpr int VOLUME_PERCENT = 25;   // Safe start to avoid ultrasonic/high-pitched whine
constexpr int MIC_SHIFT = 13;
constexpr float MATCH_LIMIT = 0.48f;
constexpr int QUESTION_SECONDS = 7;

// 0 = Always-on / template mode (buttonless), 1 = Edge Impulse wake, 2 = serial/voice trigger
#define WAKE_MODE 0

#if WAKE_MODE == 1
#include <Jarvis_inferencing.h>
#include "JarvisWake.h"
static_assert(EI_CLASSIFIER_FREQUENCY == 16000, "Export a 16 kHz microphone model.");
#endif

static_assert(FOLLOW_UP_SECONDS <= 75 && END_PAUSE_MS >= 400 && END_PAUSE_MS <= 1800 &&
              FACE_FPS >= 10 && FACE_FPS <= 24, "Check timing settings");
static_assert(VOLUME_PERCENT > 0 && VOLUME_PERCENT <= 100 && MIC_SHIFT >= 9 && MIC_SHIFT <= 20,
              "Check audio settings");
