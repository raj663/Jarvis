#pragma once
#include <ctype.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifndef EI_CLASSIFIER_SLICE_SIZE
#error "Include your Edge Impulse audio project's inferencing header first."
#endif

#ifndef EI_CLASSIFIER_RAW_SAMPLE_COUNT
#define JARVIS_WAKE_WINDOW_SIZE EI_CLASSIFIER_SLICE_SIZE
#else
#define JARVIS_WAKE_WINDOW_SIZE EI_CLASSIFIER_RAW_SAMPLE_COUNT
#endif

namespace JarvisWake {
enum Status { Listening, Detected, Error };

inline constexpr float threshold = 0.85f;
inline constexpr const char *kTargetLabel = "jarvis";

struct State {
  int16_t pcm[EI_CLASSIFIER_SLICE_SIZE];
  size_t used = 0;
  int labelIndex = -1;
  bool armed = false;
  float score = 0.0f;
  ei_impulse_result_t result = {};
};

inline State &state() {
  static State s;
  return s;
}

inline bool equalsIgnoreCase(const char *a, const char *b) {
  if (!a || !b) return false;
  while (*a && *b) {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

inline int readPcm(size_t offset, size_t length, float *out) {
  State &s = state();
  if (!out) return -1;
  if (offset > EI_CLASSIFIER_SLICE_SIZE || length > EI_CLASSIFIER_SLICE_SIZE - offset) return -1;
  for (size_t i = 0; i < length; ++i) {
    out[i] = static_cast<float>(s.pcm[offset + i]);
  }
  return 0;
}

inline void reset() {
  State &s = state();
  s.used = 0;
  s.score = 0.0f;
  s.armed = false;
  memset(s.pcm, 0, sizeof(s.pcm));
  memset(&s.result, 0, sizeof(s.result));
}

inline float lastScore() { return state().score; }

inline int detectedLabelIndex() { return state().labelIndex; }

inline bool begin(const char *targetLabel = kTargetLabel) {
  reset();
  State &s = state();
  s.labelIndex = -1;

  for (int i = 0; i < EI_CLASSIFIER_LABEL_COUNT; ++i) {
    if (equalsIgnoreCase(ei_classifier_inferencing_categories[i], targetLabel)) {
      s.labelIndex = i;
      break;
    }
  }
  if (s.labelIndex < 0) return false;

  run_classifier_init();
  s.armed = true;
  return true;
}

inline Status feed(const int16_t *samples, size_t count) {
  State &s = state();
  if (!s.armed || s.labelIndex < 0 || s.labelIndex >= EI_CLASSIFIER_LABEL_COUNT ||
      (count > 0 && !samples)) {
    return Error;
  }

  while (count > 0) {
    const size_t room = EI_CLASSIFIER_SLICE_SIZE - s.used;
    const size_t n = count < room ? count : room;
    memcpy(s.pcm + s.used, samples, n * sizeof(int16_t));
    samples += n;
    count -= n;
    s.used += n;

    if (s.used != EI_CLASSIFIER_SLICE_SIZE) continue;
    s.used = 0;

    signal_t signal = {};
    signal.total_length = EI_CLASSIFIER_SLICE_SIZE;
    signal.get_data = readPcm;

    memset(&s.result, 0, sizeof(s.result));
    EI_IMPULSE_ERROR err = run_classifier_continuous(&signal, &s.result, false);
    if (err != EI_IMPULSE_OK) {
      s.armed = false;
      return Error;
    }

    s.score = s.result.classification[s.labelIndex].value;
    if (s.score >= threshold) {
      s.armed = false;
      return Detected;
    }
  }

  return Listening;
}
}  // namespace JarvisWake
