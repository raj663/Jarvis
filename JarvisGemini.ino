// JARVIS • ESP32 30-Pin Voice Assistant (Gemini Live)
// Buttonless + Captive Portal Wi-Fi/Gemini Config + Animated OLED + GPIO 18 Voice LED
#include "App.h"

SET_LOOP_TASK_STACK_SIZE(16384);

void setup() {
  startJarvis();
}

void loop() {
  runJarvis();
}
