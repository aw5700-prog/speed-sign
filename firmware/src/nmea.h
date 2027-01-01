// Minimal NMEA reader: GGA + RMC, checksum checked. No hardware dependencies.
#pragma once
#include <stdlib.h>
#include "matcher.h"

struct Gps {
  char b[128]; int n = 0; bool over = false;
  int quality = 0, sats = 0; float hdop = 9.9f, sigma = 0; uint32_t sigmaMs = 0; Fix fix{}; uint32_t lastOk = 0, good = 0, bad = 0;

  static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
  static int32_t deg(const char* s, char h) {                              // ddmm.mmmmm -> micro-degrees
    double v = atof(s); int d = (int)(v / 100); double x = d + (v - d * 100.0) / 60.0;
    return (int32_t)llround((h == 'S' || h == 'W' ? -x : x) * 1e6);
  }
  static int two(const char* s) { return (s[0] - '0') * 10 + s[1] - '0'; }
  // true when a valid RMC completes a new fix
  bool feed(char c, uint32_t ms) {
    if (c == '\r') return false;
    if (c != '\n') { if (n < 127) b[n++] = c; else over = true; return false; }
    b[n] = 0; bool ok = n > 8 && !over; n = 0; over = false;
    return ok && line(ms);
  }
  bool line(uint32_t ms) {
    if (b[0] != '$') { bad++; return false; }
    uint8_t cs = 0; char* p = b + 1;
    while (*p && *p != '*') cs ^= (uint8_t)*p++;
    if (*p != '*' || hex(p[1]) < 0 || hex(p[2]) < 0 || cs != (hex(p[1]) << 4 | hex(p[2]))) { bad++; return false; }
    *p = 0; good++; lastOk = ms;
    char* f[20]; int k = 0; f[k++] = b + 1;
    for (p = b + 1; *p && k < 20; p++) if (*p == ',') { *p = 0; f[k++] = p + 1; }
    if (strlen(f[0]) != 5) return false;
    if (!strcmp(f[0] + 2, "GGA") && k > 8) {
      quality = atoi(f[6]); sats = atoi(f[7]); hdop = *f[8] ? atof(f[8]) : 9.9f; return false;
    }
    if (!strcmp(f[0] + 2, "GST") && k > 7) {                               // the receiver's own error estimate
      if (*f[6] && *f[7]) { sigma = hypot(atof(f[6]), atof(f[7])); sigmaMs = ms; }
      return false;
    }
    if (strcmp(f[0] + 2, "RMC") || k < 10) return false;
    if (strlen(f[1]) >= 6 && strlen(f[9]) >= 6) {
      fix.year = 2000 + two(f[9] + 4);
      fix.utcMin = (int64_t)daysFromCivil(fix.year, two(f[9] + 2), two(f[9])) * 1440 + two(f[1]) * 60 + two(f[1] + 2);
    }
    if (f[2][0] != 'A' || !*f[3] || !*f[5]) return false;
    fix.lat = deg(f[3], *f[4]); fix.lon = deg(f[5], *f[6]);
    fix.kmh = atof(f[7]) * 1.852f; fix.course = *f[8] ? atof(f[8]) : NAN; fix.hdop = hdop; fix.ms = ms;
    return true;
  }
  // Likely position error in metres: the receiver's figure if it sends one, otherwise estimated from HDOP
  int metres(uint32_t now) const {
    float m = sigmaMs && now - sigmaMs < 3000 ? sigma : hdop * 2.5f;
    return m < 1 ? 1 : m > 999 ? 999 : (int)ceilf(m);
  }
};
