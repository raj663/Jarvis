#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace Templates {
constexpr unsigned B = 16, N = 256, L = 80;
struct Feature { int8_t x[B]; };
struct Clip { Feature f[L]; uint8_t n = 0; };
struct Bank { Clip clips[3]; };
static float coeff[B * 2], window[N];

static void init() {
  constexpr float pi = 3.14159265f;
  for (int k = 0; k < B * 2; k++) {
    float hz = 180.0f * powf(6600.0f / 180.0f, float(k) / 31.0f);
    coeff[k] = 2.0f * cosf(2.0f * pi * hz / 16000.0f);
  }
  for (int i = 0; i < N; i++) {
    window[i] = 0.5f - 0.5f * cosf(2.0f * pi * float(i) / float(N - 1));
  }
}

static void features(const int16_t *p, Feature &f) {
  memset(&f, 0, sizeof(f));
  if (!p) return;

  float x[N], b[B] = {}, mean = 0.0f, ss = 0.0f;
  for (int i = 0; i < N; i++) {
    float prev = (i > 0) ? float(p[i - 1]) : float(p[0]);
    x[i] = window[i] * (float(p[i]) - 0.93f * prev);
  }

  for (int k = 0; k < B * 2; k++) {
    float u = 0.0f, v = 0.0f;
    for (int i = 0; i < N; i++) {
      float t = x[i] + coeff[k] * u - v;
      v = u;
      u = t;
    }
    b[k / 2] += u * u + v * v - coeff[k] * u * v;
  }

  for (unsigned k = 0; k < B; k++) {
    b[k] = logf(fmaxf(1.0f, b[k]));
    mean += b[k] / float(B);
  }
  for (unsigned k = 0; k < B; k++) {
    b[k] -= mean;
    ss += b[k] * b[k];
  }

  float scale = 100.0f / sqrtf(ss + 0.001f);
  for (unsigned k = 0; k < B; k++) {
    float val = b[k] * scale;
    if (val > 127.0f) val = 127.0f;
    if (val < -128.0f) val = -128.0f;
    f.x[k] = int8_t(val);
  }
}

static float distance(const Clip &a, const Clip &b) {
  if (a.n < 12 || a.n > L || b.n < 12 || b.n > L) return 2.0f;
  if (a.n > 2 * b.n || b.n > 2 * a.n) return 2.0f;

  float prev[L + 1], now[L + 1];
  for (unsigned j = 0; j <= L; j++) prev[j] = 1000.0f;
  prev[0] = 0.0f;

  for (int i = 1; i <= a.n; i++) {
    now[0] = 1000.0f;
    for (int j = 1; j <= b.n; j++) {
      int d = 0;
      for (unsigned k = 0; k < B; k++) {
        int u = int(a.f[i - 1].x[k]) - int(b.f[j - 1].x[k]);
        d += u * u;
      }
      float step = fminf(prev[j - 1], 0.09f + fminf(prev[j], now[j - 1]));
      now[j] = float(d) / 20000.0f + step;
    }
    memcpy(prev, now, (b.n + 1) * sizeof(float));
  }
  return prev[b.n] * 2.0f / float(a.n + b.n);
}

struct Detector {
  Bank bank = {};
  Clip cur = {};
  float floor = 80.0f;
  float levels[L] = {};
  float history[64] = {};
  int index = 0, quiet = 0;
  float peak = 0.0f;

  static float median(const float *values, int n) {
    if (!values || n <= 0) return 0.0f;
    if (n > 160) n = 160;
    float tmp[160] = {};
    for (int i = 0; i < n; i++) {
      float v = values[i];
      int j = i;
      while (j > 0 && tmp[j - 1] > v) {
        tmp[j] = tmp[j - 1];
        --j;
      }
      tmp[j] = v;
    }
    return tmp[n / 2];
  }

  void calibrate(const float *p) {
    if (!p) return;
    memcpy(history, p, sizeof(history));
    floor = fmaxf(3.0f, median(history, 64));
    index = 0;
    reset();
  }

  void reset() {
    cur.n = 0;
    quiet = 0;
  }

  float trigger() const { return fmaxf(floor * 2.1f, floor + 5.0f); }

  bool crop(const Feature *all, const float *e, int n, float base) {
    if (!all || !e || n < 12) return false;
    int center = 0;
    peak = 0.0f;
    for (int i = 2; i < n - 2; i++) {
      float mean = (e[i - 2] + e[i - 1] + e[i] + e[i + 1] + e[i + 2]) / 5.0f;
      if (mean > peak) {
        peak = mean;
        center = i;
      }
    }
    if (peak < fmaxf(base * 1.85f, base + 4.0f)) return false;

    float gate = fmaxf(1.46f * base, 0.10f * peak);
    int a = center, b = center, count = 0;
    for (int i = center - 1; i >= 0 && i >= a - 10; i--) {
      if (e[i] > gate) a = i;
    }
    for (int i = center + 1; i < n && i <= b + 10; i++) {
      if (e[i] > gate) b = i;
    }
    for (int i = a; i <= b; i++) {
      if (e[i] > gate) count++;
    }
    if (count < 8 || b - a + 1 < 10) return false;

    if (a > 0) --a;
    if (b + 1 < n) ++b;
    if (b - a + 1 < 12) return false;

    if (b - a + 1 > int(L)) {
      int start = center - int(L) / 2;
      if (start < a) start = a;
      if (start + int(L) - 1 > b) start = b - int(L) + 1;
      a = start;
      b = a + int(L) - 1;
    }

    int len = b - a + 1;
    if (len <= 0 || len > int(L)) return false;
    cur.n = uint8_t(len);
    memmove(cur.f, all + a, cur.n * sizeof(Feature));
    return true;
  }

  bool feed(const int16_t *p, float level) {
    if (!p) return false;
    if (!cur.n && level < trigger()) {
      history[index++] = level;
      if (index == 64) index = 0;
      if (index % 8 == 0) floor = fmaxf(3.0f, median(history, 64));
      return false;
    }
    if (cur.n >= L) reset();
    levels[cur.n] = level;
    features(p, cur.f[cur.n++]);
    quiet = (level < floor * 1.50f) ? (quiet + 1) : 0;
    if (cur.n < L && quiet < 10) return false;
    if (crop(cur.f, levels, cur.n, floor)) return true;
    if (cur.n == L) calibrate(levels + L - 64);
    reset();
    return false;
  }

  float score() {
    float a = distance(cur, bank.clips[0]);
    float b = distance(cur, bank.clips[1]);
    float c = distance(cur, bank.clips[2]);
    return fminf(fmaxf(a, b), fminf(fmaxf(a, c), fmaxf(b, c)));
  }
};

struct Take {
  static constexpr int frames = 150;
  Feature f[frames];
  float e[frames];
  int n = 0;

  void clear() { n = 0; }

  bool add(const int16_t *p, float level) {
    if (!p) return false;
    if (n >= frames) return true;
    features(p, f[n]);
    e[n++] = level;
    return n == frames;
  }

  bool finish(Detector &d) {
    if (n != frames) return false;
    float base = fmaxf(3.0f, fmaxf(0.65f * d.floor, fminf(1.35f * d.floor, Detector::median(e, n))));
    return d.crop(f, e, n, base);
  }
};
}  // namespace Templates
