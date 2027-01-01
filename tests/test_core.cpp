// Host test: drives synthetic roads through the real matcher and the real builder output.
#include <cstdio>
#include <string>
#include "../firmware/src/nmea.h"
#include "../firmware/src/image.h"
#include "../firmware/src/sun.h"
#include "../firmware/src/touch.h"
struct FileReader : Reader {
  FILE* f; uint32_t n; FileReader(const char* p) { f = fopen(p, "rb"); fseek(f, 0, SEEK_END); n = ftell(f); }
  bool readAt(uint32_t o, void* d, uint32_t k) override { return !fseek(f, o, SEEK_SET) && fread(d, 1, k, f) == k; }
  uint32_t size() override { return n; }
};
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static int64_t utc(int y, int mo, int d, int h, int mi) { return (int64_t)daysFromCivil(y, mo, d) * 1440 + h * 60 + mi; }
static uint32_t ms = 1000;
static Sign drive(Matcher& M, double lat, double lon, float crs, float kmh, int64_t t, int secs = 5, int year = 2027) {
  for (int i = 0; i < secs * 5; i++) {
    Fix f{(int32_t)llround(lat * 1e6), (int32_t)llround(lon * 1e6), kmh, crs, 1.0f, t, year, ms}; ms += 200; M.update(f);
    double s = kmh / 3.6 * 0.2; lat += s * cos(crs / 57.29578) / 111100; lon += s * sin(crs / 57.29578) / (111300 * cos(lat / 57.29578));
  }
  return M.sign();
}
int main(int, char** v) {
  FileReader r(v[1]); MapFile m; CHECK(m.open(&r), "open"); Matcher M(m);
  const int64_t NOON = utc(2027, 2, 9, 1, 0);          // Tue 9 Feb 2027, 12:00 AEDT, school day
  // tests/make_fixture.py draws these roads
  Sign s = drive(M, -28.9000, 153.4005, 90, 50, NOON);  CHECK(s.state == S_OK && s.limit == 60 && !s.school, "main road %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 2, 8, 21, 30)); CHECK(s.limit == 40 && s.school, "8:30 school %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 2, 8, 20, 59)); CHECK(s.limit == 60, "7:59 %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 2, 8, 22, 30)); CHECK(s.limit == 60, "9:30 end %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 1, 4, 21, 30)); CHECK(s.limit == 60, "holidays %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 1, 28, 21, 30)); CHECK(s.limit == 40, "development day %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 6, 13, 22, 30)); CHECK(s.limit == 60, "King's Birthday %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 6, 14, 22, 30)); CHECK(s.limit == 40, "winter AEST 8:30 %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2027, 2, 12, 21, 30)); CHECK(s.limit == 60, "Saturday %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, utc(2029, 2, 12, 21, 30), 5, 2029); CHECK(s.limit == 60 && s.caution && s.calUnknown && !s.school, "past calendar %d", s.limit);
  M.reset(); s = drive(M, -28.9000, 153.4005, 90, 50, 0); CHECK(s.limit == 60 && s.caution, "no clock %d", s.limit);
  // crossing a side street must not change the sign
  M.reset(); drive(M, -28.9, 153.4005, 90, 60, NOON); int flips = 0;
  double lon = 153.4020; for (int i = 0; i < 100; i++) { Fix f{-28900000, (int32_t)(lon * 1e6), 60, 90, 1, NOON, 2027, ms}; ms += 200; if (M.update(f).limit != 60) flips++; lon += 3.33 / 97400; }
  CHECK(!flips, "side street changed the sign %d times", flips);
  // turning into it must
  s = drive(M, -28.9002, 153.4040, 180, 40, NOON, 3); CHECK(s.limit == 50, "turned into side street %d", s.limit);
  // one-way pair, 14 m apart, different limits: direction decides
  M.reset(); s = drive(M, -28.91003, 153.4005, 90, 80, NOON); CHECK(s.limit == 100, "eastbound %d", s.limit);
  M.reset(); s = drive(M, -28.91010, 153.4105, 270, 80, NOON); CHECK(s.limit == 80, "westbound %d", s.limit);
  // two parallel two-way roads, car exactly between: no guess
  M.reset(); s = drive(M, -28.92005, 153.4005, 90, 50, NOON); CHECK(s.state == S_UNSURE, "between parallel roads state %d limit %d", s.state, s.limit);
  // ... but arriving from one of them keeps its limit
  M.reset(); drive(M, -28.91995, 153.4005, 90, 50, NOON); s = drive(M, -28.92005, 153.4015, 90, 50, NOON, 3); CHECK(s.limit == 70, "hold known road %d", s.limit);
  // off road, then stationary with wandering heading
  M.reset(); s = drive(M, -28.95, 153.45, 90, 50, NOON); CHECK(s.state == S_NOROAD, "paddock %d", s.state);
  M.reset(); drive(M, -28.9, 153.4005, 90, 50, NOON); s = drive(M, -28.9, 153.4040, 183, 0.4f, NOON); CHECK(s.limit == 60, "stopped at side street %d", s.limit);
  // Queensland: OSM, no daylight saving. 21:30 UTC = 7:30 in Qld (zone on), but 8:30 in NSW
  M.reset(); s = drive(M, -27.5000, 153.0005, 90, 50, utc(2027, 2, 8, 21, 30)); CHECK(s.limit == 40 && s.school && s.osm, "Qld 7:30 %d", s.limit);
  M.reset(); s = drive(M, -27.5000, 153.0005, 90, 50, utc(2027, 2, 8, 23, 1)); CHECK(s.limit == 60, "Qld 9:01 %d", s.limit);
  M.reset(); s = drive(M, -27.5100, 153.0005, 90, 50, NOON); CHECK(s.limit == 50 && s.assumed, "untagged residential %d", s.limit);
  M.reset(); s = drive(M, -27.5200, 153.0005, 90, 50, NOON); CHECK(s.state == S_NOLIMIT, "untagged main road state %d", s.state);
  M.reset(); s = drive(M, -27.5300, 153.0005, 90, 50, NOON); CHECK(s.limit == 80, "forward %d", s.limit);
  M.reset(); s = drive(M, -27.5300, 153.0095, 270, 50, NOON); CHECK(s.limit == 60, "backward %d", s.limit);
  M.reset(); s = drive(M, -28.9300, 153.4005, 90, 50, NOON); CHECK(s.limit == 110 && !s.osm, "NSW replaces OSM %d", s.limit);
  M.reset(); s = drive(M, -28.9300, 153.43, 90, 110, NOON, 40); CHECK(s.limit == 110, "long straight across cells %d", s.limit);
  // daylight saving edges: first Sundays, 4 Apr and 3 Oct 2027
  CHECK(localMinutes(utc(2027, 4, 3, 15, 59), 2027, 0) == utc(2027, 4, 4, 2, 59), "before DST end");
  CHECK(localMinutes(utc(2027, 4, 3, 16, 0), 2027, 0) == utc(2027, 4, 4, 2, 0), "after DST end");
  CHECK(localMinutes(utc(2027, 10, 2, 16, 0), 2027, 0) == utc(2027, 10, 3, 3, 0), "DST start");
  CHECK(localMinutes(utc(2026, 12, 31, 20, 0), 2026, 0) == utc(2027, 1, 1, 7, 0), "New Year");
  // every cell in the index can be found, and its neighbours that are not in it are not
  { uint32_t n = m.h.nCells, bad = 0; for (uint32_t i = 0; i < n; i++) { uint32_t e[3]; r.readAt(m.h.indexOff + i * 12, e, 12);
      int32_t la = -45000000 + (int32_t)(e[0] / 4600) * 10000 + 5000, lo = 110000000 + (int32_t)(e[0] % 4600) * 10000 + 5000;
      if (!m.load(la, lo) || m.nRecs != (int)e[2]) bad++; if (m.load(la + 5000000, lo)) bad++; }
    CHECK(!bad, "%u of %u cells not found", bad, n); }
  { int y, mo, d; civilFromDays(m.calendarEnd(0), y, mo, d); CHECK(y == 2028 && mo == 1 && d == 28, "calendar end %d-%d-%d", y, mo, d);
    for (int32_t k = 15000; k < 40000; k += 7) { civilFromDays(k, y, mo, d); CHECK(daysFromCivil(y, mo, d) == k, "date %d", k); } }
  // sun: Ballina area, 1 Jan 2027. Published-style times: up about 5:55, down about 19:45 AEDT; noon near 84 degrees
  { float up = sunElevation(-29, 153, utc(2026, 12, 31, 18, 55)), dn = sunElevation(-29, 153, utc(2027, 1, 1, 8, 45)), noon = sunElevation(-29, 153, utc(2027, 1, 1, 1, 50)), mid = sunElevation(-29, 153, utc(2027, 1, 1, 14, 0));
    CHECK(fabsf(up) < 2.5f && fabsf(dn) < 2.5f && noon > 82 && mid < -30, "sun %.1f %.1f %.1f %.1f", up, dn, noon, mid);
    CHECK(backlight(3, 40) == 255 && backlight(3, -20) == 30 && backlight(3, 0) > 60 && backlight(3, 0) < 200 && backlight(1, -20) >= 5, "backlight"); }
  // touch: a rotated, mirrored, offset panel must calibrate; taps, holds and bounce
  { auto R = [](float x, float y, float* o) { o[0] = 3800 - y * 11; o[1] = 350 + x * 14; }; float px[3][2] = {{30, 40}, {210, 60}, {110, 290}}, rw[3][2], q[2]; for (int i = 0; i < 3; i++) R(px[i][0], px[i][1], rw[i]);
    Calib c; int x, y; CHECK(c.solve(rw, px), "calibration"); R(180, 220, q); c.apply(q[0], q[1], false, x, y); CHECK(x == 180 && y == 220, "touch %d %d", x, y); c.apply(q[0], q[1], true, x, y); CHECK(x == 59 && y == 99, "flipped touch");
    float same[3][2] = {{1, 1}, {1, 1}, {1, 1}}; CHECK(!c.solve(same, px), "bad calibration accepted");
    TapLogic t; int shorts = 0, holds = 0; auto run = [&](uint32_t a, uint32_t b, bool d) { for (; a < b; a += 15) { TapEvent e = t.update(d, 5, 6, a); shorts += e == TAP_SHORT; holds += e == TAP_HOLD; } };
    run(1000, 1200, true); run(1200, 1230, false); run(1230, 1300, true); run(1300, 1500, false); CHECK(shorts == 1 && !holds, "tap with bounce %d %d", shorts, holds);
    run(2000, 6000, true); run(6000, 6200, false); CHECK(shorts == 1 && holds == 1, "hold %d %d", shorts, holds); }
  // update files
  { struct Mem : Reader { std::string d; bool readAt(uint32_t o, void* p, uint32_t n) override { if (o + n > d.size()) return false; memcpy(p, d.data() + o, n); return true; } uint32_t size() override { return d.size(); } } f;
    char v[24]; auto app = [&](const char* mark, size_t at) { f.d.assign(300000, 'x'); f.d[0] = (char)0xE9; f.d[32] = 0x32; f.d[33] = 0x54; f.d[34] = (char)0xCD; f.d[35] = (char)0xAB; f.d.replace(at, strlen(mark), mark); };
    for (size_t at : {100u, 4090u, 8191u, 299970u}) { app("SPEEDSIGN-FW:1.0-beta5:", at); CHECK(checkImage(f, v, sizeof v, 1966080) == IMG_OK && !strcmp(v, "1.0-beta5"), "image at %zu: %s", at, v); }
    app("SPEEDSIGN-FX:", 500); CHECK(checkImage(f, v, sizeof v, 1966080) == IMG_NOT_OURS, "someone else's firmware");
    app("SPEEDSIGN-FW:1:", 500); CHECK(checkImage(f, v, sizeof v, 200000) == IMG_TOO_BIG, "too big");
    f.d.assign(300000, (char)0xFF); f.d[0x1000] = (char)0xE9; CHECK(checkImage(f, v, sizeof v, 1966080) == IMG_FULL_FLASH, "full flash file");
    f.d.assign(300000, 'P'); CHECK(checkImage(f, v, sizeof v, 1966080) == IMG_NOT_FIRMWARE, "a photo"); f.d = ""; CHECK(checkImage(f, v, sizeof v, 1966080) == IMG_UNREADABLE, "empty"); }
  // NMEA
  Gps g; bool got = false; auto send = [&](std::string b) { uint8_t c = 0; for (char x : b) c ^= x; char t[8]; sprintf(t, "*%02X\r\n", c); got = false; for (char x : "$" + b + t) if (x) got |= g.feed(x, 5); };
  send("GNGGA,203000.00,2854.00000,S,15324.03000,E,1,11,1.10,13.5,M,,M,,"); send("GNRMC,203000.00,A,2854.00000,S,15324.03000,E,32.397,90.0,311226,,,A,V");
  CHECK(got && g.fix.lat == -28900000 && g.fix.lon == 153400500 && fabsf(g.fix.kmh - 60) < .01f && g.fix.utcMin == utc(2026, 12, 31, 20, 30) && g.sats == 11, "NMEA");
  CHECK(g.metres(5) == 3, "accuracy from HDOP %d", g.metres(5)); send("GNGST,203000.00,20,,,,1.2,1.6,3.0"); CHECK(g.metres(5) == 2, "accuracy from GST %d", g.metres(5));
  for (char x : std::string("$GNRMC,203000.00,A,2854.0,S,15324.0,E,32,90,311226,,,A*00\n")) got = g.feed(x, 5);
  CHECK(!got && g.bad == 1, "bad checksum accepted");
  delete[] m.recs; fclose(r.f);
  printf(fails ? "%d FAILED\n" : "all core tests passed\n", fails); return fails != 0;
}
