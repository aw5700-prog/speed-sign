// Screen drawing for a 240x320 portrait panel. Draws to any LovyanGFX target, so tools/preview renders it on a PC.
#pragma once
#include <stdio.h>
#include "digits.h"
#include "matcher.h"

namespace ui {
static const uint16_t BLACK = 0x0000, WHITE = 0xFFFF, RED = 0xD000, AMBER = 0xFD20, GREY = 0x8410, DARK = 0x3186, HOT = 0xF9E7;
static const int W = 240, H = 320, CY = 187, R = 108, BAR = 20;

static uint16_t mix(uint16_t f, uint16_t b, int a) {                      // a: 0..15
  int r = ((f >> 11) * a + (b >> 11) * (15 - a)) / 15, g = (((f >> 5) & 63) * a + ((b >> 5) & 63) * (15 - a)) / 15, l = ((f & 31) * a + (b & 31) * (15 - a)) / 15;
  return r << 11 | g << 5 | l;
}
static int textW(const DigitFont& f, const char* s) {
  int w = 0; for (const char* p = s; *p; p++) w += f.g[*p == '-' ? 10 : *p - '0'].w + f.gap; return w - f.gap;
}
// Smooth digits centred on cx. fillTo > 0 also clears that width, so updates never flicker.
static void digits(lgfx::LovyanGFX& g, const DigitFont& f, const char* s, int cx, int top, uint16_t fg, uint16_t bg, int fillTo = 0) {
  static uint16_t row[W];
  const int w = textW(f, s), full = fillTo > w ? fillTo : w, x0 = cx - full / 2;
  g.startWrite();
  for (int y = 0; y < f.h; y++) {
    for (int i = 0; i < full; i++) row[i] = bg;
    int x = (full - w) / 2;
    for (const char* p = s; *p; p++) {
      const Glyph& q = f.g[*p == '-' ? 10 : *p - '0'];
      const uint8_t* b = f.bits + q.off + y * ((q.w + 1) / 2);
      for (int i = 0; i < q.w; i++) { int a = i & 1 ? b[i >> 1] & 15 : b[i >> 1] >> 4; if (a && x + i < W) row[x + i] = mix(fg, bg, a); }
      x += q.w + f.gap;
    }
    g.pushImage(x0, top + y, full, 1, (const lgfx::rgb565_t*)row);
  }
  g.endWrite();
}
static void label(lgfx::LovyanGFX& g, const char* s, int y, uint16_t fg, uint16_t bg, const lgfx::IFont* f = &lgfx::fonts::FreeSansBold9pt7b) {
  g.setFont(f); g.setTextDatum(lgfx::middle_center); g.setTextColor(fg, bg); g.drawString(s, W / 2, y);
}
static void speed(lgfx::LovyanGFX& g, bool have, float kmh, int limit, int margin = 2) {
  char t[8]; int v = (int)(kmh + .5f); if (v < 3) v = 0;                   // GPS never reads exactly zero
  if (have) snprintf(t, sizeof t, "%d", v > 299 ? 299 : v); else strcpy(t, "--");
  digits(g, SPEED, t, W / 2, 4, have && limit && v > limit + margin ? HOT : WHITE, BLACK, 186);
}
// Amber corner blocks: flash while a school zone is in force
static void corners(lgfx::LovyanGFX& g, uint16_t c) {
  const int s = 30, t = CY - R, b = CY + R - s + 1;
  g.fillRect(0, t, s, s, c); g.fillRect(W - s, t, s, s, c); g.fillRect(0, b, s, s, c); g.fillRect(W - s, b, s, s, c);
}
static void sign(lgfx::LovyanGFX& g, const Sign& s) {
  const bool lit = s.state == S_OK;
  g.startWrite();
  g.fillRect(0, CY - R - 1, W, 2 * R + 2, BLACK);
  g.fillSmoothCircle(W / 2, CY, R, lit ? (s.assumed ? GREY : RED) : DARK);
  g.fillSmoothCircle(W / 2, CY, R - 17, lit ? WHITE : BLACK);
  g.endWrite();
  const uint16_t bg = lit ? WHITE : BLACK, fg = lit ? BLACK : GREY;
  const char* note = nullptr; uint16_t nc = fg;
  if (s.school) note = "SCHOOL"; else if (s.caution) { note = "SCHOOL?"; } else if (s.variable) note = "VARIABLE"; else if (s.assumed && lit) note = "DEFAULT";
  char t[8]; if (lit) snprintf(t, sizeof t, "%d", s.limit); else strcpy(t, "--");
  const DigitFont& f = strlen(t) > 2 ? SIGN3 : SIGN2;
  digits(g, f, t, W / 2, CY - f.h / 2 - (note ? 8 : 0), fg, bg);
  if (!lit && !note) {
    static const char* const why[] = {"NO GPS", "NO MAP", "NO ROAD", "UNSURE", "NO LIMIT", ""};
    note = why[s.state];
  }
  if (note) label(g, note, CY + 59, nc, bg);
  if (s.caution && !s.school) corners(g, AMBER);
}
// Status bar along the bottom: satellites, accuracy, map, Wi-Fi
enum { MAP_NONE, MAP_LOADED, MAP_CURRENT, MAP_WARN, MAP_LOADING, MAP_OLD };
enum { WIFI_NO, WIFI_JOINING, WIFI_YES };
struct Bar {
  bool data = false, fix = false; int sats = 0, metres = -1, map = MAP_NONE, percent = 0, wifi = WIFI_NO;
  bool operator==(const Bar& o) const { return data == o.data && fix == o.fix && sats == o.sats && metres == o.metres && map == o.map && percent == o.percent && wifi == o.wifi; }
};
static const uint16_t GREEN = 0x2E6A, BLUE = 0x3D1F, BAD = 0xF9E7, BARBG = 0x10A2;
static void bar(lgfx::LovyanGFX& screen, const Bar& b) {
  static lgfx::LGFX_Sprite g;                                             // drawn off screen first, so it never flickers
  if (!g.getBuffer()) { g.setColorDepth(16); if (!g.createSprite(W, BAR)) return; }
  char t[16];
  g.fillScreen(BARBG); g.setFont(&lgfx::fonts::Font2); g.setTextDatum(lgfx::middle_left);
  const int y = BAR / 2;
  if (!b.data) { g.setTextColor(BAD); g.drawString("NO GPS DATA", 6, y); }
  else {
    // satellites
    const uint16_t sc = !b.fix ? AMBER : b.sats >= 6 ? GREEN : b.sats >= 4 ? AMBER : BAD;
    g.fillRect(12, y - 3, 7, 7, sc); g.fillRect(5, y - 2, 5, 5, sc); g.fillRect(21, y - 2, 5, 5, sc); g.drawFastHLine(5, y, 21, sc);
    snprintf(t, sizeof t, "%d", b.sats); g.setTextColor(WHITE); g.drawString(t, 31, y);
    // accuracy
    if (b.fix && b.metres > 0) {
      const uint16_t ac = b.metres <= 5 ? GREEN : b.metres <= 10 ? AMBER : BAD;
      g.drawFastHLine(66, y - 2, 7, ac); g.drawFastVLine(69, y - 5, 7, ac); g.drawFastHLine(66, y + 4, 7, ac);   // plus-minus sign
      snprintf(t, sizeof t, b.metres > 99 ? "99+ m" : "%d m", b.metres); g.setTextColor(ac); g.drawString(t, 77, y);
    } else { g.setTextColor(AMBER); g.drawString("searching", 62, y); }
  }
  // map
  static const uint16_t mc[] = {BAD, GREY, GREEN, AMBER, BLUE, AMBER};
  if (b.map == MAP_LOADING) snprintf(t, sizeof t, "MAP %d%%", b.percent); else if (b.map == MAP_OLD) snprintf(t, sizeof t, "MAP %d mo", b.percent); else strcpy(t, b.map == MAP_NONE ? "NO MAP" : "MAP");
  g.setTextDatum(lgfx::middle_right); g.setTextColor(mc[b.map]); g.drawString(t, 204, y);
  // Wi-Fi: dim when off, amber while joining, blue when connected
  const uint16_t wc = b.wifi == WIFI_YES ? BLUE : b.wifi == WIFI_JOINING ? AMBER : 0x4208;
  g.fillCircle(222, y + 6, 1, wc);
  g.fillArc(222, y + 6, 5, 6, 225, 315, wc); g.fillArc(222, y + 6, 9, 10, 225, 315, wc); g.fillArc(222, y + 6, 13, 14, 225, 315, wc);
  g.pushSprite(&screen, 0, H - BAR);
}
static void message(lgfx::LovyanGFX& g, const char* a, const char* b) {
  g.fillScreen(BLACK); label(g, a, 140, WHITE, BLACK, &lgfx::fonts::FreeSansBold12pt7b); label(g, b, 180, GREY, BLACK);
}
}  // namespace ui
