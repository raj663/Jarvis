
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace Face {
inline constexpr int WIDTH = 128;
inline constexpr int HEIGHT = 64;
inline constexpr int BUFFER_BYTES = (WIDTH * HEIGHT) / 8;

enum Mood : uint8_t {
  Boot, Rest, Awake, Listen, Think, Talk, Smile, Sleep, Trouble, Link, Learn
};

struct State {
  Mood mood = Boot;
  char title[22] = "JARVIS";
  uint32_t since = 0;
  uint8_t energy = 0;
};

struct Canvas {
  uint8_t *pixels = nullptr;

  void clear() {
    if (pixels) memset(pixels, 0, BUFFER_BYTES);
  }

  void dot(int x, int y, bool on = true) {
    if (!pixels) return;
    if (static_cast<unsigned>(x) >= static_cast<unsigned>(WIDTH) ||
        static_cast<unsigned>(y) >= static_cast<unsigned>(HEIGHT)) {
      return;
    }
    auto &v = pixels[(y / 8) * WIDTH + x];
    uint8_t bit = static_cast<uint8_t>(1u << (y % 8));
    if (on) v |= bit;
    else v &= static_cast<uint8_t>(~bit);
  }

  void strip(int x, int y, int w, int h, bool on = true) {
    if (!pixels || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > WIDTH ? WIDTH : x + w;
    int y1 = y + h > HEIGHT ? HEIGHT : y + h;
    for (int j = y0; j < y1; j++) {
      for (int i = x0; i < x1; i++) {
        dot(i, j, on);
      }
    }
  }

  void disc(int x, int y, int r, bool on = true) {
    if (!pixels || r < 0) return;
    int r2 = r * r;
    for (int j = -r; j <= r; j++) {
      for (int i = -r; i <= r; i++) {
        if (i * i + j * j <= r2) dot(x + i, y + j, on);
      }
    }
  }

  void round(int x, int y, int w, int h, int r, bool on = true) {
    if (!pixels || w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    int r2 = r * r;
    for (int j = 0; j < h; j++) {
      for (int i = 0; i < w; i++) {
        int dx = i < r ? r - i : (i >= w - r ? i - w + r + 1 : 0);
        int dy = j < r ? r - j : (j >= h - r ? j - h + r + 1 : 0);
        if (dx * dx + dy * dy <= r2) dot(x + i, y + j, on);
      }
    }
  }

  void curve(int cx, int cy, int width, int bend, int weight = 2) {
    if (!pixels || width <= 0 || weight <= 0) return;
    float denom = static_cast<float>(width * width);
    for (int i = -width; i <= width; i++) {
      int dy = static_cast<int>(static_cast<float>(bend) * static_cast<float>(i * i) / denom);
      strip(cx + i, cy + dy, 1, weight);
    }
  }

  static float ease(float x) {
    return x < 0.f ? 0.f : (x > 1.f ? 1.f : x * x * (3.f - 2.f * x));
  }

  static float pulse(int t, int start, int stop, int edge) {
    if (edge <= 0 || stop <= start) return 0.f;
    return ease(static_cast<float>(t - start) / static_cast<float>(edge)) *
           ease(static_cast<float>(stop - t) / static_cast<float>(edge));
  }

  void eye(int x, int y, int width, int height, int dx, int dy, bool alert) {
    if (!pixels) return;
    if (height <= 5) {
      curve(x, y, width / 2, -2, 3);
      return;
    }
    round(x - width / 2, y - height / 2, width, height, 8);
    int r = alert ? 9 : 8;
    if (height >= 10) {
      int half = (height - 1) / 2;
      if (r > half - 1) r = half - 1;
      int reach = half - r - 1;
      if (reach < 0) reach = 0;
      if (dy < -reach) dy = -reach;
      if (dy > reach) dy = reach;
      int px = x + dx, py = y + dy;
      disc(px, py, r, false);
      if (r >= 6) {
        disc(px - r / 3, py - r / 3, r >= 7 ? 2 : 1);
        dot(px + 3, py + 2);
        dot(px + 4, py + 2);
      }
    }
  }

  template <class Letters>
  void draw(const State &s, uint32_t now, Letters text) {
    if (!pixels) return;
    clear();

    const uint32_t t = now - s.since;
    const auto m = s.mood;
    const int cycle = static_cast<int>(t % 8750u);
    float a = static_cast<float>(t) * 0.001f;
    float energy = static_cast<float>(s.energy) / 255.f;

    size_t titleLen = strnlen(s.title, sizeof(s.title) - 1);
    int size = titleLen <= 10 ? 2 : 1;
    int titleW = static_cast<int>(titleLen) * 6 * size;
    int l = (WIDTH - titleW) / 2;
    if (l < 0) l = 0;

    if (m != Sleep || t < 1700) {
      text(l, size == 2 ? 0 : 4, s.title);
      if (l > 14) {
        int h = (m == Talk || m == Listen) ? static_cast<int>(2.f + 4.f * energy) : 2;
        for (int i = 0; i < 2; i++) {
          int x = i ? (WIDTH - l + 5) : 5;
          int len = l - 10;
          if (len > 0) {
            strip(x, 7, len, 1);
            strip(i ? (x + len - 2) : x, 8 - h, 2, h * 2 - 1);
          }
        }
      }
    }

    if (m == Sleep) {
      int x = 2 * static_cast<int>(sinf(a * 0.73f) * 1.7f);
      int y = 36 + static_cast<int>(sinf(a * 1.8f) * 2.4f);
      if (t < 45000) {
        curve(37 + x, y, 12, -3, 2);
        curve(91 + x, y, 12, -3, 2);
        curve(64 + x, y + 10, 4, 1, 1);
      } else if ((t % 4500u) < 440u) {
        dot(12 + static_cast<int>(((t / 4500u) * 17u) % 104u), 37);
      }
      return;
    }

    if (m == Boot) {
      int edge = static_cast<int>(43.f * ease(static_cast<float>(t) / 420.f));
      for (int i = -1; i <= 1; i += 2) {
        int x = 64 + i * edge;
        strip(x, 28, 2, 16);
        strip(i > 0 ? x - 3 : x, 28, 5, 1);
        strip(i > 0 ? x - 3 : x, 43, 5, 1);
      }
      for (int i = -7; i <= 7; i++) {
        int h = 2 + static_cast<int>((5.f + 4.f * cosf(20.f * a + i * 0.80f)) *
                                      ease(static_cast<float>(t) / 340.f));
        strip(63 + i * 4, 36 - h, 2, h * 2);
      }
      return;
    }

    bool curious = (m == Think || m == Link);
    bool hear = (m == Listen || m == Learn || m == Awake);
    int bob = static_cast<int>(roundf(1.25f * sinf(2.25f * a)));
    float glance = pulse(cycle, 1040, 2280, 210) - pulse(cycle, 4450, 5950, 190);
    int gaze = curious ? static_cast<int>(roundf(sinf(a * 3.8f) * 5.f))
                       : (hear ? 0 : static_cast<int>(roundf(glance * 4.f)));
    int nod = static_cast<int>(3.f * pulse(static_cast<int>(t), 30, 370, 145));
    float blink = pulse(cycle, 2830, 3070, 90) +
                  pulse(cycle, 6600, 6840, 95) +
                  pulse(cycle, 6960, 7160, 85);

    for (int k = 0; k < 2; k++) {
      int side = k ? 1 : -1;
      int x = 64 + side * (hear ? 28 : 27) + gaze / 2;
      int y = 35 + bob + nod + (curious ? (k ? -3 : 1) : 0);
      if (m == Smile) {
        if (t < 390 && !k) {
          eye(x, y, 31, 21, 2, 0, false);
          continue;
        }
        if (t < 390 && k) curve(x, y + 1, 13, 4, 4);
        else curve(x, y - 4, 13, 7, 4);
        strip(x - 5, y + 9, 2, 3);
        strip(x, y + 9, 2, 3);
        strip(x + 5, y + 9, 2, 3);
      } else if (m == Trouble) {
        for (int i = -10; i <= 10; i++) strip(x + i, y + side * i / 3, 1, 4);
      } else {
        int h = hear ? 28 : (curious ? (k ? 24 : 18) : (m == Talk ? static_cast<int>(20.f + energy * 4.f) : 23));
        h = static_cast<int>(static_cast<float>(h) * (1.f - 0.94f * blink) *
                             (0.26f + 0.74f * ease(static_cast<float>(t) / 160.f)));
        eye(x, y, hear ? 35 : 31, h, gaze, curious ? -3 : 0, hear);
        if (hear) {
          for (int j = 0; j < 3; j++) {
            int ht = 1 + static_cast<int>((2.f + 7.f * energy) * (1.f - 0.24f * j));
            strip(63 + side * (49 + j * 4), y - ht, 2, 2 * ht + 1);
          }
        }
      }
    }

    if (m == Talk || m == Listen || m == Learn) {
      for (int i = -6; i <= 6; i++) {
        int absI = i < 0 ? -i : i;
        float w = (0.50f + 0.50f * sinf(14.f * a + i * 1.28f)) * (1.f - 0.09f * absI);
        int h = 1 + static_cast<int>(6.f * energy * w);
        strip(63 + 3 * i, 55 - h, 2, 2 * h + 1);
      }
    } else if (curious) {
      for (int i = -1; i <= 1; i++) {
        float rise = fmaxf(0.f, sinf(6.f * a - i * 1.6f));
        disc(64 + i * 9, 55 - static_cast<int>(4.f * rise), rise > 0.65f ? 3 : 2);
      }
    } else if (m == Trouble) {
      curve(64, 49, 7, 3, 2);
    } else {
      curve(64, 54 + bob, m == Smile ? 11 : 8, m == Smile ? -5 : -3, 2);
    }
  }
};
}  // namespace Face
