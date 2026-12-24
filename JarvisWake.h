#pragma once
#include <ctype.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifndef EI_CLASSIFIER_SLICE_SIZE
#error "Include your Edge Impulse audio project's inferencing header first."
#endif

namespace JarvisWake {
enum Status { Listening, Detected, Error };

static constexpr float threshold = 0.85f;
static int16_t pcm[EI_CLASSIFIER_SLICE_SIZE];
static size_t used = 0;
static int labelIndex = -1;
static bool armed = false;
static float score = 0.0f;
static ei_impulse_result_t result = {};

static bool equalsIgnoreCase(const char *a, const char *b) {
  if (!a || !b) return false;
  while (*a && *b) {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

static int readPcm(size_t offset, size_t length, float *out) {
  if (!out) return -1;
  if (offset > EI_CLASSIFIER_SLICE_SIZE || length > EI_CLASSIFIER_SLICE_SIZE - offset) return -1;
  for (size_t i = 0; i < length; ++i) out[i] = (float)pcm[offset + i];
  return 0;
}

static void reset() {
  used = 0;
  score = 0.0f;
  armed = false;
  memset(&result, 0, sizeof(result));
}

static float lastScore() { return score; }

static bool begin() {
  reset();
  labelIndex = -1;
  for (int i = 0; i < EI_CLASSIFIER_LABEL_COUNT; ++i) {
    if (equalsIgnoreCase(ei_classifier_inferencing_categories[i], "jarvis")) {
      labelIndex = i;
      break;
    }
  }
  if (labelIndex < 0) return false;
  run_classifier_init();
  armed = true;
  return true;
}

static Status feed(const int16_t *samples, size_t count) {
  if (!armed || labelIndex < 0 || labelIndex >= EI_CLASSIFIER_LABEL_COUNT || (count > 0 && !samples)) {
    return Error;
  }
  while (count > 0) {
    const size_t room = EI_CLASSIFIER_SLICE_SIZE - used;
    const size_t n = count < room ? count : room;
    memcpy(pcm + used, samples, n * sizeof(int16_t));
    samples += n;
    count -= n;
    used += n;
    if (used != EI_CLASSIFIER_SLICE_SIZE) continue;
    used = 0;

    signal_t signal = {};
    signal.total_length = EI_CLASSIFIER_SLICE_SIZE;
    signal.get_data = readPcm;

    memset(&result, 0, sizeof(result));
    EI_IMPULSE_ERROR err = run_classifier_continuous(&signal, &result, false);
    if (err != EI_IMPULSE_OK) {
      armed = false;
      return Error;
    }

    score = result.classification[labelIndex].value;
    if (score >= threshold) {
      armed = false;
      return Detected;
    }
  }
  return Listening;
}
}  // namespace JarvisWake
