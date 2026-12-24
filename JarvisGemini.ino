// JARVIS • ESP32 30-Pin Voice Assistant (Gemini Live)
// Buttonless + Captive Portal Wi-Fi/Gemini Config + Animated OLED + GPIO 18 Voice LED
#include <Arduino.h>
#include "Settings.h"
#include "App.h"

#if defined(SET_LOOP_TASK_STACK_SIZE)
SET_LOOP_TASK_STACK_SIZE(16384);
#endif

static_assert(MIC_CLK == 26 && MIC_WS == 25 && MIC_DATA == 32, "INMP441 pins mismatch");
static_assert(AMP_CLK == 14 && AMP_WS == 33 && AMP_DATA == 27, "MAX98357A pins mismatch");
static_assert(OLED_SDA == 4 && OLED_SCL == 15, "SH1106 OLED pins mismatch");
static_assert(LED_CMD_PIN == 18 && LED_PIN == 2, "Status LED pins mismatch");

void setup() {
  startJarvis();
}

void loop() {
  runJarvis();
  delay(1);
}
