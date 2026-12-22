#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

namespace Speaker {
struct Block {
  int16_t pcm[480];
  uint16_t count;
};

static QueueHandle_t queue = nullptr;
static SemaphoreHandle_t done = nullptr;
static TaskHandle_t task = nullptr;
static volatile bool started = false;
static volatile bool failed = false;
static volatile bool cancelled = false;
static volatile uint32_t firstAt = 0;

static void worker(void *) {
  Block b;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    bool error = false;
    for (;;) {
      if (xQueueReceive(queue, &b, portMAX_DELAY) != pdTRUE) continue;
      if (b.count == 0) break;
      if (!cancelled && !error) {
        if (!play(b.pcm, b.count, 24000)) error = true;
      }
    }
    failed = error;
    xSemaphoreGive(done);
  }
}

static bool begin() {
  if (!done) done = xSemaphoreCreateBinary();
  if (!queue) queue = xQueueCreate(10, sizeof(Block));
  if (!done || !queue) return false;

  if (!task) {
    BaseType_t ok = xTaskCreatePinnedToCore(worker, "reply", 4096, nullptr, 2, &task, 1);
    if (ok != pdPASS) {
      task = nullptr;
      return false;
    }
  }

  xQueueReset(queue);
  started = false;
  failed = false;
  cancelled = false;
  firstAt = 0;
  return true;
}

static bool enqueue(const int16_t *pcm, size_t count) {
  if (!queue || !task || !pcm || count == 0 || count > 480) return false;

  Block b = {};
  b.count = static_cast<uint16_t>(count);
  memcpy(b.pcm, pcm, count * sizeof(int16_t));

  if (!started && uxQueueMessagesWaiting(queue) == 0) {
    firstAt = millis();
  }
  if (xQueueSend(queue, &b, pdMS_TO_TICKS(1200)) != pdTRUE) return false;

  if (!started && uxQueueMessagesWaiting(queue) >= 4) {
    started = true;
    show("SPEAKING");
    xTaskNotifyGive(task);
  }
  return true;
}

static bool finish(bool cancel) {
  if (!task || !queue || !done) return false;

  if (!started && uxQueueMessagesWaiting(queue) == 0) {
    cancelled = false;
    failed = false;
    return true;
  }

  cancelled = cancel;
  if (cancel) {
    xQueueReset(queue);
  }

  if (!started) {
    if (!cancel) show("SPEAKING");
    started = true;
    xTaskNotifyGive(task);
  }

  Block stop = {};
  xQueueSend(queue, &stop, portMAX_DELAY);
  xSemaphoreTake(done, portMAX_DELAY);

  if (!cancel) delay(85);
  started = false;
  cancelled = false;
  return !failed;
}
}  // namespace Speaker
