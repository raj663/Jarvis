#pragma once
namespace Speaker {
struct Block {
  int16_t pcm[480];
  uint16_t count;
};
static QueueHandle_t queue = nullptr;
static SemaphoreHandle_t done = nullptr;
static bool started = false, failed = false;
static volatile bool cancelled = false;
static uint32_t firstAt = 0;

static void worker(void *) {
  Block b;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    bool error = false;
    for (;;) {
      if (xQueueReceive(queue, &b, portMAX_DELAY) != pdTRUE) continue;
      if (!b.count) break;
      if (!cancelled && !error && !play(b.pcm, b.count, 24000)) error = true;
    }
    failed = error;
    xSemaphoreGive(done);
  }
}
static TaskHandle_t task = nullptr;

static bool begin() {
  if (task) return true;
  if (!done) done = xSemaphoreCreateBinary();
  if (!queue) queue = xQueueCreate(10, sizeof(Block));
  return done && queue &&
         xTaskCreatePinnedToCore(worker, "reply", 4096, nullptr, 2, &task, 1) == pdPASS;
}

static bool enqueue(const int16_t *pcm, size_t count) {
  if (!queue || !task || !count || count > 480) return false;
  Block b = {};
  b.count = count;
  memcpy(b.pcm, pcm, count * 2);
  if (!started && !uxQueueMessagesWaiting(queue)) firstAt = millis();
  if (xQueueSend(queue, &b, pdMS_TO_TICKS(1200)) != pdTRUE) return false;
  if (!started && uxQueueMessagesWaiting(queue) >= 4) {
    started = true;
    show("SPEAKING");
    xTaskNotifyGive(task);
  }
  return true;
}

static bool finish(bool cancel) {
  if (!task) return false;
  if (!started && uxQueueMessagesWaiting(queue) == 0) return true;
  cancelled = cancel;
  if (!started) {
    if (!cancel) show("SPEAKING");
    xTaskNotifyGive(task);
  }
  Block stop = {};
  xQueueSend(queue, &stop, portMAX_DELAY);
  xSemaphoreTake(done, portMAX_DELAY);
  delay(85);
  started = false;
  cancelled = false;
  return !failed;
}
}  // namespace Speaker
