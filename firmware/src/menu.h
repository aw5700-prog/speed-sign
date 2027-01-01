// Touch menus and the status page. Draws to any LovyanGFX target; no hardware code.
#pragma once
#include "ui.h"

namespace menu {
enum Page { CLOSED, MAIN, BRIGHT, WIFI, PHONE, STATUS_PAGE, ADVANCED, FIRMWARE };
enum Action { NOTHING, CLOSE, BACK, GO_BRIGHT, GO_WIFI, GO_STATUS, GO_ADVANCED, FLIP, BRIGHTER, DARKER, PHONE_SETUP, CHECK_MAP, FORGET, LOG, MARGIN, CALIBRATE, GO_FIRMWARE, CHECK_FW, CHANNEL, TITLE };
struct View {                                                             // everything the pages show
  bool advanced = false, log = false, test = false; int bright = 3, margin = 2;
  char wifi[34] = "", apName[20] = "", apPass[12] = "", note[40] = "", version[20] = "";
  struct Row { const char* label; char value[30]; uint16_t colour; } rows[12]; int nRows = 0;
  void row(const char* l, const char* v, uint16_t c = ui::WHITE) { if (nRows < 12) { rows[nRows].label = l; snprintf(rows[nRows].value, sizeof rows[0].value, "%s", v); rows[nRows++].colour = c; } }
};
struct Item { const char* label; Action action; };
static int items(Page p, const View& v, const Item*& out) {
  static const Item main[] = {{"Brightness", GO_BRIGHT}, {"Flip screen", FLIP}, {"Wi-Fi", GO_WIFI}, {"Status", GO_STATUS}, {"Close", CLOSE}, {"", NOTHING}};
  static const Item mainAdv[] = {{"Brightness", GO_BRIGHT}, {"Flip screen", FLIP}, {"Wi-Fi", GO_WIFI}, {"Status", GO_STATUS}, {"Advanced", GO_ADVANCED}, {"Close", CLOSE}};
  static const Item bright[] = {{"Brighter", BRIGHTER}, {"Darker", DARKER}, {"Back", BACK}};
  static const Item wifi[] = {{"Set up with phone", PHONE_SETUP}, {"Check for new map", CHECK_MAP}, {"Forget network", FORGET}, {"Back", BACK}};
  static const Item adv[] = {{"Drive log", LOG}, {"Red speed above", MARGIN}, {"Touch calibration", CALIBRATE}, {"Firmware", GO_FIRMWARE}, {"Back", BACK}};
  static const Item fw[] = {{"Check for update", CHECK_FW}, {"Releases", CHANNEL}, {"Back", BACK}};
  static const Item phone[] = {{"Cancel", BACK}};
  switch (p) {
    case MAIN: out = v.advanced ? mainAdv : main; return v.advanced ? 6 : 5;
    case BRIGHT: out = bright; return 3;
    case WIFI: out = wifi; return 4;
    case ADVANCED: out = adv; return 5;
    case FIRMWARE: out = fw; return 3;
    case PHONE: out = phone; return 1;
    default: out = nullptr; return 0;
  }
}
static void box(Page p, int n, int i, int& y, int& h) {
  const int top = p == BRIGHT || p == FIRMWARE ? 110 : p == WIFI ? 84 : p == PHONE ? 272 : 42, pitch = p == PHONE ? 46 : p == MAIN ? 276 / n : p == WIFI ? 58 : p == ADVANCED ? 55 : 66;
  y = top + i * pitch; h = pitch - 8;
}
static Action hit(Page p, const View& v, int x, int y) {
  if (p == STATUS_PAGE) return y < 40 ? TITLE : BACK;
  const Item* it; int n = items(p, v, it);
  for (int i = 0; i < n; i++) { int by, bh; box(p, n, i, by, bh); if (x >= 0 && x < ui::W && y >= by - 4 && y < by + bh + 4) return it[i].action; }
  return y < 40 ? TITLE : NOTHING;
}
static void draw(lgfx::LovyanGFX& g, Page p, const View& v) {
  static const char* const titles[] = {"", "Menu", "Brightness", "Wi-Fi", "Phone setup", "Status", "Advanced", "Firmware"};
  const uint16_t CARD = 0x2124, EDGE = 0x4A69;
  g.startWrite(); g.fillScreen(ui::BLACK);
  ui::label(g, titles[p], 20, ui::WHITE, ui::BLACK, &lgfx::fonts::FreeSansBold12pt7b);
  const Item* it; int n = items(p, v, it);
  for (int i = 0; i < n; i++) {
    int y, h; box(p, n, i, y, h); char val[16] = "";
    if (it[i].action == LOG) strcpy(val, v.log ? "On" : "Off");
    if (it[i].action == MARGIN) snprintf(val, sizeof val, "+%d", v.margin);
    if (it[i].action == CHANNEL) strcpy(val, v.test ? "Test" : "Stable");
    g.fillRoundRect(8, y, 224, h, 8, CARD); g.drawRoundRect(8, y, 224, h, 8, EDGE);
    g.setFont(&lgfx::fonts::FreeSansBold9pt7b); g.setTextColor(ui::WHITE, CARD);
    g.setTextDatum(*val ? lgfx::middle_left : lgfx::middle_center); g.drawString(it[i].label, *val ? 20 : ui::W / 2, y + h / 2);
    if (*val) { g.setTextDatum(lgfx::middle_right); g.setTextColor(ui::BLUE, CARD); g.drawString(val, 220, y + h / 2); }
  }
  if (p == BRIGHT) for (int i = 0; i < 5; i++) g.fillRoundRect(30 + i * 37, 54, 30, 34, 4, i < v.bright ? ui::AMBER : ui::DARK);
  if (p == WIFI) {
    char t[48]; snprintf(t, sizeof t, *v.wifi ? "Saved: %.28s" : "No network saved", v.wifi);
    ui::label(g, t, 48, ui::GREY, ui::BLACK, &lgfx::fonts::Font2); ui::label(g, v.note, 67, ui::AMBER, ui::BLACK, &lgfx::fonts::Font2);
  }
  if (p == FIRMWARE) {
    char t[40]; snprintf(t, sizeof t, "This sign has %s", v.version);
    ui::label(g, t, 56, ui::GREY, ui::BLACK, &lgfx::fonts::Font2); ui::label(g, v.note, 82, ui::AMBER, ui::BLACK, &lgfx::fonts::Font2);
  }
  if (p == PHONE) {
    char q[80]; snprintf(q, sizeof q, "WIFI:T:WPA;S:%s;P:%s;;", v.apName, v.apPass);
    g.fillRect(50, 62, 140, 140, ui::WHITE); g.qrcode(q, 59, 71, 122, 3);
    ui::label(g, "Scan with your phone's camera", 48, ui::WHITE, ui::BLACK, &lgfx::fonts::Font2);
    char t[40]; snprintf(t, sizeof t, "or join %s", v.apName); ui::label(g, t, 214, ui::GREY, ui::BLACK, &lgfx::fonts::Font2);
    snprintf(t, sizeof t, "password %s", v.apPass); ui::label(g, t, 231, ui::GREY, ui::BLACK, &lgfx::fonts::Font2);
    ui::label(g, "then open 192.168.4.1", 248, ui::GREY, ui::BLACK, &lgfx::fonts::Font2);
  }
  if (p == STATUS_PAGE) {
    for (int i = 0; i < v.nRows; i++) {
      const int y = 50 + i * 21; g.setFont(&lgfx::fonts::Font2);
      g.setTextDatum(lgfx::middle_left); g.setTextColor(ui::GREY, ui::BLACK); g.drawString(v.rows[i].label, 6, y);
      g.setTextDatum(lgfx::middle_right); g.setTextColor(v.rows[i].colour, ui::BLACK); g.drawString(v.rows[i].value, 234, y);
    }
    ui::label(g, "Tap to close", 308, ui::GREY, ui::BLACK, &lgfx::fonts::Font2);
  }
  g.endWrite();
}
}  // namespace menu
