// Taps, holds and touch calibration. The logic has no hardware dependencies; the XPT2046 reader is at the bottom.
#pragma once
#include <math.h>
#include <stdint.h>

struct Calib {                                                            // raw readings -> screen pixels
  float a[6] = {0, 0, 0, 0, 0, 0};
  bool solve(const float raw[3][2], const float px[3][2]) {
    float d = (raw[0][0] - raw[2][0]) * (raw[1][1] - raw[2][1]) - (raw[1][0] - raw[2][0]) * (raw[0][1] - raw[2][1]);
    if (fabsf(d) < 100000) return false;                                  // points too close together
    for (int k = 0; k < 2; k++) {
      float p = ((px[0][k] - px[2][k]) * (raw[1][1] - raw[2][1]) - (px[1][k] - px[2][k]) * (raw[0][1] - raw[2][1])) / d;
      float q = ((raw[0][0] - raw[2][0]) * (px[1][k] - px[2][k]) - (raw[1][0] - raw[2][0]) * (px[0][k] - px[2][k])) / d;
      a[k * 3] = p; a[k * 3 + 1] = q; a[k * 3 + 2] = px[2][k] - p * raw[2][0] - q * raw[2][1];
    }
    return true;
  }
  void apply(float rx, float ry, bool flipped, int& x, int& y) const {
    x = lroundf(a[0] * rx + a[1] * ry + a[2]); y = lroundf(a[3] * rx + a[4] * ry + a[5]);
    if (flipped) { x = 239 - x; y = 319 - y; }
  }
};

enum TapEvent { TAP_NONE, TAP_SHORT, TAP_HOLD };
struct TapLogic {
  uint32_t since = 0, lastDown = 0; bool held = false; float x = 0, y = 0;
  // Reports a tap on release, at the place first touched; a hold after 2.5 s. Gaps under 60 ms are ignored as bounce.
  TapEvent update(bool down, float rx, float ry, uint32_t now) {
    if (down) {
      if (!since) { since = now ? now : 1; held = false; x = rx; y = ry; }
      lastDown = now;
      if (!held && now - since > 2500) { held = true; return TAP_HOLD; }
      return TAP_NONE;
    }
    if (!since || now - lastDown < 60) return TAP_NONE;
    uint32_t d = lastDown - since; since = 0;
    return !held && d >= 20 ? TAP_SHORT : TAP_NONE;
  }
};

#ifdef ARDUINO
#include <Arduino.h>
#ifndef TOUCH_CLK
#include "board.h"
#endif
namespace touch {
static uint16_t xfer(uint8_t cmd) {
  for (int i = 7; i >= 0; i--) { digitalWrite(TOUCH_MOSI, (cmd >> i) & 1); digitalWrite(TOUCH_CLK, 1); delayMicroseconds(1); digitalWrite(TOUCH_CLK, 0); delayMicroseconds(1); }
  digitalWrite(TOUCH_MOSI, 0);                                            // or the chip takes it as the start of another command
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) { digitalWrite(TOUCH_CLK, 1); delayMicroseconds(1); v = v << 1 | digitalRead(TOUCH_MISO); digitalWrite(TOUCH_CLK, 0); delayMicroseconds(1); }   // read while the clock is high
  return (v >> 3) & 0xFFF;
}
static void begin() {
  pinMode(TOUCH_CS, OUTPUT); digitalWrite(TOUCH_CS, 1); pinMode(TOUCH_CLK, OUTPUT); digitalWrite(TOUCH_CLK, 0); pinMode(TOUCH_MOSI, OUTPUT); pinMode(TOUCH_MISO, INPUT); pinMode(TOUCH_IRQ, INPUT);
}
struct Seen { int x = 0, y = 0, z1 = 0, z2 = 0; bool irq = false; };        // last raw values, for fault finding
static Seen seen;
static int middle(int* v, int n) { for (int i = 1; i < n; i++) for (int k = i; k > 0 && v[k] < v[k - 1]; k--) { int t = v[k]; v[k] = v[k - 1]; v[k - 1] = t; } return v[n / 2]; }
// true while pressed. Seven readings of each value, take the middle one. An untouched panel settles near zero on
// both axes and can look like a hard press, so anything under 128 is ignored, as LovyanGFX does.
static bool raw(float& x, float& y) {
  int xs[7], ys[7], n = 0, m = 0, firm = 0;
  seen.irq = digitalRead(TOUCH_IRQ) == LOW;
  digitalWrite(TOUCH_CS, 0);
  for (int i = 0; i < 7; i++) {
    int py = xfer(0x91), z1 = xfer(0xB1), px = xfer(0xD1), z2 = xfer(0xC1);
    seen.x = px; seen.y = py; seen.z1 = z1; seen.z2 = z2;
    if (px > 128 && px < 3968) xs[n++] = px;
    if (py > 128 && py < 3968) ys[m++] = py;
    if (z1 - z2 > -3000) firm++;
  }
  xfer(0x80);                                                             // power down between readings
  digitalWrite(TOUCH_CS, 1);
  if (n < 5 || m < 5 || firm < 5) return false;
  x = middle(xs, n); y = middle(ys, m);                                   // sorted now, so the ends show the spread
  return xs[n - 2] - xs[1] < 250 && ys[m - 2] - ys[1] < 250;
}
}  // namespace touch
#endif
