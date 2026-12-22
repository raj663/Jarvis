# JarvisGemini ESP32 Master Bundle

Complete, buttonless ESP32 DevKit V1 (30-pin) AI voice assistant package with GitHub Actions `factory.bin` build.

## Hardware Mapping
- OLED (I2C 0x3C): SDA = GPIO 4, SCL = GPIO 15
- I2S Mic: BCLK = GPIO 26, LRC = GPIO 25, DIN = GPIO 32
- I2S Amp: BCLK = GPIO 14, LRC = GPIO 33, DIN = GPIO 27
- LEDs: GPIO 18 (voice command / ON / OFF / BLINK), GPIO 2 (mic status)

## GitHub Actions Build
1. Create a **Private** GitHub repository and upload all files from this ZIP to the repo root (keeping `.github/workflows/build-factory-bin.yml`).
2. Go to **Actions** -> **Build ESP32 Factory BIN** (auto-runs on `main` push or via **Run workflow**).
3. Download the `esp32-factory-bin` artifact to get `factory.bin` (flash at `0x0`, 4MB, DIO, 40MHz) and `JarvisGemini.ino.bin`.

## First Boot & Portal
- Connect to `Jarvis-ESP32-Setup` Wi-Fi hotspot and open `http://192.168.4.1`.
- Enter Wi-Fi SSID/password, Gemini API key, and Gemini model name, then save & reboot.
- Once connected to home Wi-Fi, the same control portal is available at the ESP32's local IP (`/`, `/led?state=on|off|blink`, `/ask`, `/status`).
