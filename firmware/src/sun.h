// Backlight level from the height of the sun. No hardware dependencies.
#pragma once
#include <math.h>
#include <stdint.h>
// Degrees above the horizon, good to a fraction of a degree
static float sunElevation(double lat, double lon, int64_t utcMin) {
  const double R = M_PI / 180, d = utcMin / 1440.0 - 10957.5;
  const double g = (357.529 + 0.98560028 * d) * R, L = (280.459 + 0.98564736 * d + 1.915 * sin(g) + 0.020 * sin(2 * g)) * R, e = 23.439 * R;
  const double ra = atan2(cos(e) * sin(L), cos(L)), dec = asin(sin(e) * sin(L));
  const double H = (fmod(18.697374558 + 24.06570982441908 * d, 24.0) * 15 + lon) * R - ra;
  return asin(sin(lat * R) * sin(dec) + cos(lat * R) * cos(dec) * cos(H)) / R;
}
// setting 1..5. Full brightness by day, fading through dusk to the night level
static uint8_t backlight(int setting, float elevation) {
  static const uint8_t day[5] = {110, 170, 255, 255, 255}, night[5] = {6, 14, 30, 60, 120};
  int i = setting < 1 ? 0 : setting > 5 ? 4 : setting - 1;
  float t = (elevation + 6) / 10;                                          // -6 = dark, +4 = properly up
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return (uint8_t)lroundf(night[i] * powf((float)day[i] / night[i], t));
}
