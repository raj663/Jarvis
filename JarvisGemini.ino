// JARVIS • ESP32 30-Pin Voice Assistant (Gemini Live)
// Buttonless + Captive Portal Wi-Fi/Gemini Config + Animated OLED + GPIO 18 Voice LED
#include <Arduino.h>
#include <esp_task_wdt.h>
#include "Settings.h"
#include "App.h"

#if defined(SET_LOOP_TASK_STACK_SIZE)
SET_LOOP_TASK_STACK_SIZE(16384);
#endif

// Verify pin macros exist and match expected 30-pin wiring
#if !defined(MIC_CLK) || !defined(MIC_WS) || !defined(MIC_DATA)
#error "Missing INMP441 pin definitions in Settings.h"
#endif
#if !defined(AMP_CLK) || !defined(AMP_WS) || !defined(AMP_DATA)
#error "Missing MAX98357A pin definitions in Settings.h"
#endif
#if !defined(OLED_SDA) || !defined(OLED_SCL)
#error "Missing SH1106 OLED pin definitions in Settings.h"
#endif
#if !defined(LED_CMD_PIN) || !defined(LED_PIN)
#error "Missing LED pin definitions in Settings.h"
#endif

static_assert(MIC_CLK == 26 && MIC_WS == 25 && MIC_DATA == 32, "INMP441 pins mismatch");
static_assert(AMP_CLK == 14 && AMP_WS == 33 && AMP_DATA == 27, "MAX98357A pins mismatch");
static_assert(OLED_SDA == 4 && OLED_SCL == 15, "SH1106 OLED pins mismatch");
static_assert(LED_CMD_PIN == 18 && LED_PIN == 2, "Status LED pins mismatch");

static uint32_t lastHeartbeatMs = 0;

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(LED_CMD_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_CMD_PIN, LOW);
  digitalWrite(LED_PIN, LOW);

  startJarvis();
  Serial.println("[JARVIS] Boot complete (30-pin ESP32)");
}

void loop() {
  runJarvis();

  // Yield to FreeRTOS / Wi-Fi / captive portal tasks without starving IDLE
  vTaskDelay(pdMS_TO_TICKS(2));

  uint32_t now = millis();
  if (now - lastHeartbeatMs >= 15000) {
    lastHeartbeatMs = now;
    Serial.printf("[JARVIS] Heap free: %u bytes, min: %u bytes\n",
                  ESP.getFreeHeap(), ESP.getMinFreeHeap());
  }
}
