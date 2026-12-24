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
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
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
      bool isCancelled = false;
      portENTER_CRITICAL(&lock);
      isCancelled = cancelled;
      portEXIT_CRITICAL(&lock);
      if (!isCancelled && !error) {
        if (!play(b.pcm, b.count, 24000)) error = true;
      }
    }
    portENTER_CRITICAL(&lock);
    failed = error;
    started = false;
    cancelled = false;
    portEXIT_CRITICAL(&lock);
    xSemaphoreGive(done);
  }
}

static bool begin() {
  if (!done) done = xSemaphoreCreateBinary();
  if (!queue) queue = xQueueCreate(12, sizeof(Block));
  if (!done || !queue) return false;

  if (!task) {
    BaseType_t ok = xTaskCreatePinnedToCore(worker, "reply", 5120, nullptr, 2, &task, 1);
    if (ok != pdPASS) {
      task = nullptr;
      return false;
    }
  }

  // Drain any stale semaphore signal before a new turn
  while (xSemaphoreTake(done, 0) == pdTRUE) {}
  xQueueReset(queue);

  portENTER_CRITICAL(&lock);
  started = false;
  failed = false;
  cancelled = false;
  firstAt = 0;
  portEXIT_CRITICAL(&lock);
  return true;
}

static bool enqueue(const int16_t *pcm, size_t count) {
  if (!queue || !task || !pcm || count == 0 || count > 480) return false;

  bool isCancelled = false;
  portENTER_CRITICAL(&lock);
  isCancelled = cancelled;
  portEXIT_CRITICAL(&lock);
  if (isCancelled) return false;

  Block b = {};
  b.count = static_cast<uint16_t>(count);
  memcpy(b.pcm, pcm, count * sizeof(int16_t));

  UBaseType_t waitingBefore = uxQueueMessagesWaiting(queue);
  if (waitingBefore == 0) {
    portENTER_CRITICAL(&lock);
    if (!started && firstAt == 0) firstAt = millis();
    portEXIT_CRITICAL(&lock);
  }

  if (xQueueSend(queue, &b, pdMS_TO_TICKS(1500)) != pdTRUE) return false;

  bool notifyWorker = false;
  portENTER_CRITICAL(&lock);
  if (!started && uxQueueMessagesWaiting(queue) >= 4) {
    started = true;
    notifyWorker = true;
  }
  portEXIT_CRITICAL(&lock);

  if (notifyWorker) {
    show("SPEAKING");
    xTaskNotifyGive(task);
  }
  return true;
}

static bool finish(bool cancel) {
  if (!task || !queue || !done) return false;

  bool wasStarted = false;
  UBaseType_t waiting = uxQueueMessagesWaiting(queue);
  portENTER_CRITICAL(&lock);
  wasStarted = started;
  if (!wasStarted && waiting == 0) {
    cancelled = false;
    failed = false;
    portEXIT_CRITICAL(&lock);
    return true;
  }
  cancelled = cancel;
  portEXIT_CRITICAL(&lock);

  if (cancel) {
    xQueueReset(queue);
  }

  bool notifyWorker = false;
  portENTER_CRITICAL(&lock);
  if (!started) {
    started = true;
    notifyWorker = true;
  }
  portEXIT_CRITICAL(&lock);

  if (notifyWorker) {
    if (!cancel) show("SPEAKING");
    xTaskNotifyGive(task);
  }

  Block stop = {};
  if (xQueueSend(queue, &stop, pdMS_TO_TICKS(2000)) != pdTRUE) {
    xQueueReset(queue);
    xQueueSend(queue, &stop, pdMS_TO_TICKS(1000));
  }

  if (xSemaphoreTake(done, pdMS_TO_TICKS(15000)) != pdTRUE) {
    portENTER_CRITICAL(&lock);
    started = false;
    cancelled = false;
    failed = true;
    portEXIT_CRITICAL(&lock);
    return false;
  }

  if (!cancel) delay(85);

  bool ok = false;
  portENTER_CRITICAL(&lock);
  ok = !failed;
  portEXIT_CRITICAL(&lock);
  return ok;
}
}  // namespace Speaker
