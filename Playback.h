#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Must be defined by your audio/OLED layer (e.g., App.h / AudioOut.h / Display.h)
bool play(const int16_t *samples, size_t count, uint32_t sampleRate);
void show(const char *state);

namespace Speaker {
inline constexpr size_t kBlockSamples = 480;
inline constexpr uint32_t kSampleRate = 24000;
inline constexpr UBaseType_t kQueueDepth = 12;

struct Block {
  int16_t pcm[kBlockSamples];
  uint16_t count;
};

struct State {
  QueueHandle_t queue = nullptr;
  SemaphoreHandle_t done = nullptr;
  TaskHandle_t task = nullptr;
  portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
  volatile bool started = false;
  volatile bool failed = false;
  volatile bool cancelled = false;
  volatile uint32_t firstAt = 0;
};

inline State &state() {
  static State s;
  return s;
}

inline void worker(void *) {
  State &s = state();
  Block b;

  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    bool error = false;

    for (;;) {
      if (xQueueReceive(s.queue, &b, portMAX_DELAY) != pdTRUE) continue;
      if (b.count == 0) break;

      portENTER_CRITICAL(&s.lock);
      bool isCancelled = s.cancelled;
      portEXIT_CRITICAL(&s.lock);

      if (!isCancelled && !error) {
        if (!play(b.pcm, b.count, kSampleRate)) {
          error = true;
        }
      }
    }

    portENTER_CRITICAL(&s.lock);
    s.failed = error;
    s.started = false;
    s.cancelled = false;
    portEXIT_CRITICAL(&s.lock);

    xSemaphoreGive(s.done);
  }
}

inline bool begin() {
  State &s = state();

  if (!s.done) s.done = xSemaphoreCreateBinary();
  if (!s.queue) s.queue = xQueueCreate(kQueueDepth, sizeof(Block));
  if (!s.done || !s.queue) return false;

  if (!s.task) {
    BaseType_t ok = xTaskCreatePinnedToCore(worker, "reply", 8192, nullptr, 2, &s.task, 1);
    if (ok != pdPASS) {
      s.task = nullptr;
      return false;
    }
  }

  while (xSemaphoreTake(s.done, 0) == pdTRUE) {}
  xQueueReset(s.queue);

  portENTER_CRITICAL(&s.lock);
  s.started = false;
  s.failed = false;
  s.cancelled = false;
  s.firstAt = 0;
  portEXIT_CRITICAL(&s.lock);
  return true;
}

inline bool enqueue(const int16_t *pcm, size_t count) {
  State &s = state();
  if (!s.queue || !s.task || !pcm || count == 0 || count > kBlockSamples) return false;

  portENTER_CRITICAL(&s.lock);
  bool isCancelled = s.cancelled;
  if (!isCancelled && !s.started && s.firstAt == 0 && uxQueueMessagesWaiting(s.queue) == 0) {
    s.firstAt = millis();
  }
  portEXIT_CRITICAL(&s.lock);
  if (isCancelled) return false;

  Block b = {};
  b.count = static_cast<uint16_t>(count);
  memcpy(b.pcm, pcm, count * sizeof(int16_t));

  if (xQueueSend(s.queue, &b, pdMS_TO_TICKS(1500)) != pdTRUE) return false;

  bool notifyWorker = false;
  portENTER_CRITICAL(&s.lock);
  if (!s.started && uxQueueMessagesWaiting(s.queue) >= 4) {
    s.started = true;
    notifyWorker = true;
  }
  portEXIT_CRITICAL(&s.lock);

  if (notifyWorker) {
    show("SPEAKING");
    xTaskNotifyGive(s.task);
  }
  return true;
}

inline bool finish(bool cancel) {
  State &s = state();
  if (!s.task || !s.queue || !s.done) return false;

  UBaseType_t waiting = uxQueueMessagesWaiting(s.queue);
  portENTER_CRITICAL(&s.lock);
  bool wasStarted = s.started;
  if (!wasStarted && waiting == 0) {
    s.cancelled = false;
    s.failed = false;
    portEXIT_CRITICAL(&s.lock);
    return true;
  }
  s.cancelled = cancel;
  portEXIT_CRITICAL(&s.lock);

  if (cancel) {
    xQueueReset(s.queue);
  }

  bool notifyWorker = false;
  portENTER_CRITICAL(&s.lock);
  if (!s.started) {
    s.started = true;
    notifyWorker = true;
  }
  portEXIT_CRITICAL(&s.lock);

  if (notifyWorker) {
    if (!cancel) show("SPEAKING");
    xTaskNotifyGive(s.task);
  }

  Block stop = {};
  if (xQueueSend(s.queue, &stop, pdMS_TO_TICKS(2000)) != pdTRUE) {
    xQueueReset(s.queue);
    xQueueSend(s.queue, &stop, pdMS_TO_TICKS(1000));
  }

  if (xSemaphoreTake(s.done, pdMS_TO_TICKS(15000)) != pdTRUE) {
    portENTER_CRITICAL(&s.lock);
    s.started = false;
    s.cancelled = false;
    s.failed = true;
    portEXIT_CRITICAL(&s.lock);
    return false;
  }

  if (!cancel) delay(85);

  portENTER_CRITICAL(&s.lock);
  bool ok = !s.failed;
  portEXIT_CRITICAL(&s.lock);
  return ok;
}
}  // namespace Speaker

