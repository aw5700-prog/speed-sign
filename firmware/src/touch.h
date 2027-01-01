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
#include "board.h"
namespace touch {
static uint16_t xfer(uint8_t cmd) {
  for (int i = 7; i >= 0; i--) { digitalWrite(TOUCH_MOSI, (cmd >> i) & 1); digitalWrite(TOUCH_CLK, 1); delayMicroseconds(1); digitalWrite(TOUCH_CLK, 0); delayMicroseconds(1); }
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) { digitalWrite(TOUCH_CLK, 1); delayMicroseconds(1); v = v << 1 | digitalRead(TOUCH_MISO); digitalWrite(TOUCH_CLK, 0); delayMicroseconds(1); }   // read while the clock is high
  return (v >> 3) & 0xFFF;
}
static void begin() {
  pinMode(TOUCH_CS, OUTPUT); digitalWrite(TOUCH_CS, 1); pinMode(TOUCH_CLK, OUTPUT); digitalWrite(TOUCH_CLK, 0); pinMode(TOUCH_MOSI, OUTPUT); pinMode(TOUCH_MISO, INPUT);
}
static int lastZ = 0;                                                      // pressure, for fault finding
// true while pressed firmly enough to give a steady reading
static bool raw(float& x, float& y) {
  digitalWrite(TOUCH_CS, 0);
  int z = xfer(0xB1) + 4095 - xfer(0xC1); lastZ = z; bool ok = z > 400; int sx = 0, sy = 0, lox = 4095, hix = 0, loy = 4095, hiy = 0;
  if (ok) {
    xfer(0x91);                                                           // first reading after a change of axis is unsteady
    for (int i = 0; i < 4; i++) { int v = xfer(0x91); sx += v; if (v < lox) lox = v; if (v > hix) hix = v; }
    xfer(0xD1);
    for (int i = 0; i < 4; i++) { int v = xfer(0xD1); sy += v; if (v < loy) loy = v; if (v > hiy) hiy = v; }
    ok = hix - lox < 200 && hiy - loy < 200 && lox > 20 && hix < 4080;
  }
  xfer(0x80);                                                             // power down between readings
  digitalWrite(TOUCH_CS, 1);
  x = sx / 4.0f; y = sy / 4.0f;
  return ok;
}
}  // namespace touch
#endif
