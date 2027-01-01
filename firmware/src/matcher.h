// Chooses the road the vehicle is on and the limit to show. No hardware dependencies.
#pragma once
#include "mapfile.h"

struct Fix { int32_t lat, lon; float kmh, course, hdop; int64_t utcMin; int year; uint32_t ms; };
enum State { S_NOFIX, S_NOMAP, S_NOROAD, S_UNSURE, S_NOLIMIT, S_OK };
struct Sign {
  State state = S_NOFIX; int limit = 0;
  bool school = false;       // school zone in force: limit already reduced
  bool caution = false;      // zone that applies only when children are present (SA)
  bool variable = false, assumed = false, osm = false, calUnknown = false;
  float dist = 0;
  bool same(const Sign& o) const {
    return state == o.state && limit == o.limit && school == o.school && caution == o.caution && variable == o.variable && assumed == o.assumed;
  }
};

class Matcher {
  MapFile& m; Sign cur, cand; uint32_t candSince = 0, lastGood = 0;
  bool haveCourse = false; float course = 0;

  static float segDist(const Rec& r, float py, float px, float kx, float& brg) {
    float ay = r.y1 * 0.1111f, ax = r.x1 * kx, dy = (r.y2 - r.y1) * 0.1111f, dx = (r.x2 - r.x1) * kx;
    float L2 = dx * dx + dy * dy, t = L2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / L2 : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    brg = atan2f(dx, dy) * 57.29578f;
    float ey = py - ay - t * dy, ex = px - ax - t * dx;
    return sqrtf(ex * ex + ey * ey);
  }
  // degrees between travel and the road; a two-way road fits either way round
  float angle(const Rec& r, float brg) const {
    float a = fabsf(fmodf(course - brg + 720.0f, 360.0f)); if (a > 180) a = 360 - a;
    return (r.flags & F_ONEWAY) ? a : (a > 90 ? 180 - a : a);
  }
  Sign evaluate(const Fix& f) {
    Sign s;
    if (!m.ok) { s.state = S_NOMAP; return s; }
    if (!m.load(f.lat, f.lon)) { s.state = S_NOROAD; return s; }
    const float kx = 0.1113f * cosf(f.lat * 1.745329e-8f), py = (f.lat - m.cy) * 0.1111f, px = (f.lon - m.cx) * kx;
    const float reach = 25 + 5 * (f.hdop > 1 ? (f.hdop < 5 ? f.hdop - 1 : 4) : 0);
    float best = 1e9f, other = 1e9f; int bi = -1, oLimit = 0;
    for (int pass = 0; pass < 2; pass++)                                   // second pass: best road with a DIFFERENT limit
      for (int i = 0; i < m.nRecs; i++) {
        const Rec& r = m.recs[i];
        if (r.flags & F_SCHOOL) continue;
        if (pass && r.speed == m.recs[bi].speed) continue;
        float b, d = segDist(r, py, px, kx, b);
        if (d > reach) continue;
        float c = d;
        if (haveCourse) { float a = angle(r, b); if (a > 40) continue; c += a * 0.35f; }
        if (r.flags & F_OSM) c += 4;                                       // official data wins a near tie
        if (!pass) { if (c < best) { best = c; bi = i; s.dist = d; } }
        else if (c < other) { other = c; oLimit = r.speed; }
      if (!pass && bi < 0) { s.state = S_NOROAD; return s; }
      }
    const Rec& r = m.recs[bi];
    s.osm = r.flags & F_OSM; s.variable = r.flags & F_VARIABLE; s.assumed = r.flags & F_ASSUMED;
    s.limit = r.speed;
    if (other - best < 3.0f) {                                             // two roads fit equally well
      if (cur.state == S_OK && !cur.school && (cur.limit == oLimit || cur.limit == r.speed)) { Sign k = cur; k.dist = s.dist; k.caution = false; s = k; }
      else { Sign u; u.state = S_UNSURE; u.dist = s.dist; return u; }
    }
    s.state = s.limit ? S_OK : S_NOLIMIT;
    school(f, py, px, kx, s);
    return s;
  }
  void school(const Fix& f, float py, float px, float kx, Sign& s) {
    for (int i = 0; i < m.nRecs; i++) {
      const Rec& r = m.recs[i];
      if (!(r.flags & F_SCHOOL)) continue;
      float b, d = segDist(r, py, px, kx, b);
      if (d > s.dist + 8 || d > 30 || (haveCourse && angle(r, b) > 40)) continue;   // must be the road we matched
      Sched z;
      if (!m.sched(r.sched, z)) continue;
      if (z.caution) { s.caution = true; continue; }
      if (f.utcMin <= 0) { s.caution = true; continue; }                   // no clock yet: warn, do not guess
      int64_t loc = localMinutes(f.utcMin, f.year, z.tz);
      int32_t day = (int32_t)(loc / 1440); int mn = (int)(loc % 1440);
      if (!((mn >= z.t[0] && mn < z.t[1]) || (mn >= z.t[2] && mn < z.t[3]))) continue;
      int sd = m.schoolDay(z.cal, day);
      if (sd < 0) { s.calUnknown = true; if (weekday(day) < 5) s.caution = true; continue; }   // calendar has run out: warn, do not guess
      if (sd && (!s.limit || r.speed <= s.limit)) { s.limit = r.speed; s.school = true; s.state = S_OK; s.variable = s.assumed = false; }
    }
  }
public:
  explicit Matcher(MapFile& mf) : m(mf) {}
  void reset() { cur = Sign(); haveCourse = false; }
  const Sign& sign() const { return cur; }
  const Sign& lost() { cur = Sign(); haveCourse = false; return cur; }     // GPS gone
  // Call for every fix. Changes must persist briefly before they are shown.
  const Sign& update(const Fix& f) {
    bool moving = f.kmh >= 8 && f.course == f.course;
    if (moving) { course = f.course; haveCourse = true; }
    Sign n = (!moving && cur.state == S_OK && haveCourse) ? holdStill(f) : evaluate(f);
    if (n.same(cur)) { cur = n; candSince = 0; lastGood = f.ms; return cur; }
    if (!candSince || !n.same(cand)) { cand = n; candSince = f.ms ? f.ms : 1; }
    // a clear new limit shows in 0.8 s; losing one takes 3 s, so a brief wobble does not blank the sign
    uint32_t need = cur.state != S_OK ? 0 : n.state == S_OK ? 800 : 3000;
    if (f.ms - candSince >= need) { cur = n; candSince = 0; }
    return cur;
  }
private:
  Sign holdStill(const Fix& f) { return evaluate(f); }                     // stationary: keeps the last heading
};
