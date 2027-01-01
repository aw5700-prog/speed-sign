// map.bin reader: no hardware dependencies. Format: docs/FORMAT.md
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

enum { F_ONEWAY = 1, F_SCHOOL = 2, F_OSM = 4, F_VARIABLE = 8, F_ASSUMED = 16 };
static const int MAX_RECS = 3000, MAX_SCHED = 2001;

struct __attribute__((packed)) MapHeader {
  char magic[8]; uint32_t version, size, nCells, indexOff, schedOff, calOff;
  uint16_t nSched, nCal; uint32_t calBase; uint16_t calDays;
};
struct Rec { int16_t y1, x1, y2, x2; uint8_t speed, flags; uint16_t sched; };
struct Sched { uint8_t cal, tz, caution, pad; uint16_t t[4]; };
static_assert(sizeof(Rec) == 12 && sizeof(Sched) == 12, "layout");

struct Reader {   // SD card on the sign, a plain file in the tests
  virtual bool readAt(uint32_t off, void* dst, uint32_t n) = 0;
  virtual uint32_t size() = 0;
  virtual ~Reader() {}
};

struct MapFile {
  Reader* rd = nullptr; MapHeader h; bool ok = false;
  Rec* recs = nullptr; int nRecs = 0; uint32_t cellKey = 0xFFFFFFFF; int32_t cy = 0, cx = 0;
  // Keys met in the first steps of the search are remembered, and the last steps read one block, because every
  // jump around a large file on an SD card is slow.
  static const int MEMO = 1023, BLOCK = 64;
  uint32_t memo[MEMO]; uint32_t blk[BLOCK * 3]; uint32_t reads = 0, badReads = 0;

  bool open(Reader* r) {
    ok = false; nRecs = 0; cellKey = 0xFFFFFFFF; rd = r; memset(memo, 0xFF, sizeof memo);
    if (!r || !r->readAt(0, &h, sizeof h) || memcmp(h.magic, "SPDMAP1", 8)) return false;
    if (h.size != r->size() || h.nSched > MAX_SCHED) return false;
    if (!recs) recs = new Rec[MAX_RECS];
    return ok = true;
  }
  // A card misread must never turn into a limit on the screen
  bool sane(int n) const {
    for (int i = 0; i < n; i++) {
      const Rec& r = recs[i];
      if (r.flags > 31 || (r.speed && (r.speed < 5 || r.speed > 130)) || r.sched >= h.nSched || ((r.flags & F_SCHOOL) != 0) != (r.sched != 0)) return false;
      if (r.y1 < -5701 || r.y1 > 5701 || r.x1 < -5701 || r.x1 > 5701 || r.y2 < -5701 || r.y2 > 5701 || r.x2 < -5701 || r.x2 > 5701) return false;
    }
    return true;
  }
  bool fail() { cellKey = 0xFFFFFFFF; nRecs = 0; return false; }
  // Load the cell under this position. Each cell carries a 70 m margin, so one is enough.
  bool load(int32_t lat, int32_t lon) {
    if (!ok) return false;
    int32_t r = (lat + 45000000) / 10000, c = (lon - 110000000) / 10000;
    if (lat < -45000000 || lon < 110000000 || c >= 4600) { nRecs = 0; cellKey = 0xFFFFFFFF; return false; }
    uint32_t key = (uint32_t)r * 4600 + c;
    if (key == cellKey) return nRecs > 0;
    cy = -45000000 + r * 10000 + 5000; cx = 110000000 + c * 10000 + 5000;
    uint32_t lo = 0, hi = h.nCells, node = 0;
    nRecs = 0;
    while (hi - lo > (uint32_t)BLOCK) {
      uint32_t mid = (lo + hi) / 2, k = node < (uint32_t)MEMO ? memo[node] : 0xFFFFFFFF;
      if (k == 0xFFFFFFFF) {
        reads++;
        if (!rd->readAt(h.indexOff + mid * 12, &k, 4)) return fail();
        if (node < (uint32_t)MEMO) memo[node] = k;
      }
      if (k <= key) { lo = mid; node = node * 2 + 2; } else { hi = mid; node = node * 2 + 1; }
    }
    reads++;
    if (!rd->readAt(h.indexOff + lo * 12, blk, (hi - lo) * 12)) return fail();
    for (uint32_t i = 0; i < hi - lo; i++) {
      const uint32_t* e = blk + i * 3;
      if (e[0] != key) continue;
      reads++;
      if (e[2] > (uint32_t)MAX_RECS) { badReads++; return fail(); }
      if (!rd->readAt(e[1], recs, e[2] * 12) || !sane(e[2])) { badReads++; return fail(); }   // tried again on the next fix
      nRecs = e[2]; break;
    }
    cellKey = key;
    return nRecs > 0;
  }
  bool sched(uint16_t id, Sched& s) {
    return ok && id && id < h.nSched && rd->readAt(h.schedOff + id * 12u, &s, 12);
  }
  // 1 = school day, 0 = not, -1 = calendar does not say
  int schoolDay(uint8_t cal, int32_t day) {
    int32_t i = day - (int32_t)h.calBase;
    if (cal >= h.nCal || i < 0 || i >= h.calDays) return -1;
    uint32_t nb = (h.calDays + 7) / 8; uint8_t on, known;
    uint32_t o = h.calOff + cal * 2 * nb + (i >> 3);
    if (!rd->readAt(o, &on, 1) || !rd->readAt(o + nb, &known, 1)) return -1;
    if (!((known >> (i & 7)) & 1)) return -1;
    return (on >> (i & 7)) & 1;
  }
  // Last date this school calendar covers, in days since 1970; 0 if none
  int32_t calendarEnd(uint8_t cal) {
    uint32_t nb = (h.calDays + 7) / 8; uint8_t b;
    if (!ok || cal >= h.nCal) return 0;
    for (int i = nb - 1; i >= 0; i--) {
      if (!rd->readAt(h.calOff + cal * 2 * nb + nb + i, &b, 1)) return 0;
      for (int k = 7; k >= 0; k--) if ((b >> k) & 1) return h.calBase + i * 8 + k;
    }
    return 0;
  }
};

// ---------------------------------------------------------------- local time
static int32_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2; int era = y / 400; unsigned yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + (int)(yoe * 365 + yoe / 4 - yoe / 100 + doy) - 719468;
}
static void civilFromDays(int32_t z, int& y, int& m, int& d) {
  z += 719468; int era = z / 146097; unsigned doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1; m = mp < 10 ? mp + 3 : mp - 9; y = yoe + era * 400 + (m <= 2);
}
static int weekday(int32_t day) { return (int)((day + 3) % 7); }            // 0 = Monday
static int32_t firstSunday(int y, int m) { int32_t d = daysFromCivil(y, m, 1); return d + (6 - weekday(d)); }
// UTC minutes since 1970 -> local minutes. tz: 0 NSW/Vic/Tas/ACT, 1 Qld, 2 SA + Broken Hill, 3 NT, 4 WA
static int64_t localMinutes(int64_t utc, int year, uint8_t tz) {
  static const int off[5] = {600, 600, 570, 570, 480};
  int64_t std = utc + off[tz > 4 ? 0 : tz];
  if (tz == 0 || tz == 2) {                                                // daylight saving, 2 am standard time both ways
    int64_t start = (int64_t)firstSunday(year, 10) * 1440 + 120, end = (int64_t)firstSunday(year, 4) * 1440 + 120;
    if (std < end || std >= start) std += 60;
  }
  return std;
}
