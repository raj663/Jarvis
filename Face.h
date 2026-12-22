#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

namespace Face {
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
  uint8_t *pixels;
  void dot(int x, int y, bool on = true) {
    if ((unsigned)x >= 128 || (unsigned)y >= 64) return;
    auto &v = pixels[(y / 8) * 128 + x];
    uint8_t bit = 1u << (y % 8);
    if (on) v |= bit;
    else v &= ~bit;
  }
  void strip(int x, int y, int w, int h, bool on = true) {
    for (int i = 0; i < w; i++)
      for (int j = 0; j < h; j++) dot(x + i, y + j, on);
  }
  void disc(int x, int y, int r, bool on = true) {
    for (int j = -r; j <= r; j++)
      for (int i = -r; i <= r; i++)
        if (i * i + j * j <= r * r) dot(x + i, y + j, on);
  }
  void round(int x, int y, int w, int h, int r, bool on = true) {
    r = r * 2 > h ? h / 2 : r;
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++) {
        int dx = i < r ? r - i : i >= w - r ? i - w + r + 1 : 0;
        int dy = j < r ? r - j : j >= h - r ? j - h + r + 1 : 0;
        if (dx * dx + dy * dy <= r * r) dot(x + i, y + j, on);
      }
  }
  void curve(int cx, int cy, int width, int bend, int weight = 2) {
    for (int i = -width; i <= width; i++)
      strip(cx + i, cy + bend * i * i / (width * width), 1, weight);
  }
  static float ease(float x) {
    return x < 0 ? 0 : x > 1 ? 1 : x * x * (3 - 2 * x);
  }
  static float pulse(int t, int start, int stop, int edge) {
    return ease(float(t - start) / edge) * ease(float(stop - t) / edge);
  }
  void eye(int x, int y, int width, int height, int dx, int dy, bool alert) {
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
    memset(pixels, 0, 1024);
    const uint32_t t = now - s.since;
    const auto m = s.mood;
    const int cycle = t % 8750;
    float a = t * .001f, energy = s.energy / 255.f;
    int size = strlen(s.title) <= 10 ? 2 : 1;
    int titleW = strlen(s.title) * 6 * size;
    int l = (128 - titleW) / 2;
    if (m != Sleep || t < 1700) {
      text(l, size == 2 ? 0 : 4, s.title);
      if (l > 14) {
        int h = m == Talk || m == Listen ? int(2 + 4 * energy) : 2;
        for (int i = 0; i < 2; i++) {
          int x = i ? 128 - l + 5 : 5;
          int len = l - 10;
          strip(x, 7, len, 1);
          strip(i ? x + len - 2 : x, 8 - h, 2, h * 2 - 1);
        }
      }
    }
    if (m == Sleep) {
      int x = 2 * int(sinf(a * .73f) * 1.7f), y = 36 + int(sinf(a * 1.8f) * 2.4f);
      if (t < 45000) {
        curve(37 + x, y, 12, -3, 2);
        curve(91 + x, y, 12, -3, 2);
        curve(64 + x, y + 10, 4, 1, 1);
      } else if (t % 4500 < 440)
        dot(12 + int((t / 4500 * 17) % 104), 37);
      return;
    }
    if (m == Boot) {
      int edge = int(43 * ease(t / 420.f));
      for (int i = -1; i <= 1; i += 2) {
        int x = 64 + i * edge;
        strip(x, 28, 2, 16);
        strip(i > 0 ? x - 3 : x, 28, 5, 1);
        strip(i > 0 ? x - 3 : x, 43, 5, 1);
      }
      for (int i = -7; i <= 7; i++) {
        int h = 2 + int((5 + 4 * cosf(20 * a + i * .80f)) * ease(t / 340.f));
        strip(63 + i * 4, 36 - h, 2, h * 2);
      }
      return;
    }
    bool curious = m == Think || m == Link;
    bool hear = m == Listen || m == Learn || m == Awake;
    int bob = int(roundf(1.25f * sinf(2.25f * a)));
    float glance = pulse(cycle, 1040, 2280, 210) - pulse(cycle, 4450, 5950, 190);
    int gaze = curious ? int(roundf(sinf(a * 3.8f) * 5)) : hear ? 0 : int(roundf(glance * 4));
    int nod = int(3 * pulse(t, 30, 370, 145));
    float blink = pulse(cycle, 2830, 3070, 90) + pulse(cycle, 6600, 6840, 95) +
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
        int h = hear ? 28 : curious ? (k ? 24 : 18) : m == Talk ? int(20 + energy * 4) : 23;
        h = int(h * (1 - .94f * blink) * (.26f + .74f * ease(t / 160.f)));
        eye(x, y, hear ? 35 : 31, h, gaze, curious ? -3 : 0, hear);
        if (hear) {
          for (int j = 0; j < 3; j++) {
            int ht = 1 + int((2 + 7 * energy) * (1 - .24f * j));
            strip(63 + side * (49 + j * 4), y - ht, 2, 2 * ht + 1);
          }
        }
      }
    }
    if (m == Talk || m == Listen || m == Learn) {
      for (int i = -6; i <= 6; i++) {
        float w = (.50f + .50f * sinf(14 * a + i * 1.28f)) * (1.f - .09f * abs(i));
        int h = 1 + int(6 * energy * w);
        strip(63 + 3 * i, 55 - h, 2, 2 * h + 1);
      }
    } else if (curious) {
      for (int i = -1; i <= 1; i++) {
        float rise = fmaxf(0, sinf(6 * a - i * 1.6f));
        disc(64 + i * 9, 55 - int(4 * rise), rise > .65f ? 3 : 2);
      }
    } else if (m == Trouble)
      curve(64, 49, 7, 3, 2);
    else
      curve(64, 54 + bob, m == Smile ? 11 : 8, m == Smile ? -5 : -3, 2);
  }
};
}  // namespace Face
