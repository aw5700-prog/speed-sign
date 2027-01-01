// Renders the real screen code to PPM images on a PC.
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/LGFX_Sprite.hpp>
#include "../../firmware/src/ui.h"
int main() {
  struct { const char* n; bool fix; float v; Sign s; } t[7];
  for (auto& x : t) { x.fix = true; x.s.state = S_OK; }
  t[0] = {"60", true, 58, t[0].s}; t[0].s.limit = 60;
  t[1] = {"110", true, 108, t[1].s}; t[1].s.limit = 110;
  t[2] = {"school", true, 47, t[2].s}; t[2].s.limit = 40; t[2].s.school = true;
  t[3] = {"default", true, 43, t[3].s}; t[3].s.limit = 50; t[3].s.assumed = true;
  t[4] = {"variable", true, 99, t[4].s}; t[4].s.limit = 100; t[4].s.variable = true;
  t[5] = {"noroad", true, 12, Sign()}; t[5].s.state = S_NOROAD;
  t[6] = {"nogps", false, 0, Sign()};
  for (auto& x : t) {
    lgfx::LGFX_Sprite g; g.setColorDepth(16); if (!g.createSprite(240, 320)) return 1;
    g.fillScreen(0); ui::speed(g, x.fix, x.v, x.s.state == S_OK ? x.s.limit : 0); ui::sign(g, x.s); { ui::Bar b; int i = &x - t; b.data = i != 6; b.fix = x.fix; b.sats = i == 5 ? 5 : 12; b.metres = i == 5 ? 9 : 2; b.map = i == 1 ? ui::MAP_LOADED : i == 2 ? ui::MAP_LOADED : i == 3 ? ui::MAP_LOADING : ui::MAP_CURRENT; b.percent = 45; b.wifi = i == 1 || i == 2 ? ui::WIFI_NO : i == 6 ? ui::WIFI_JOINING : ui::WIFI_YES; ui::bar(g, b); } if (x.s.school) ui::corners(g, ui::AMBER);
    char p[64]; snprintf(p, 64, "%s.ppm", x.n); FILE* f = fopen(p, "wb"); fprintf(f, "P6 240 320 255\n");
    for (int y = 0; y < 320; y++) for (int i = 0; i < 240; i++) { auto c = g.readPixelRGB(i, y); uint8_t b[3] = {c.r, c.g, c.b}; fwrite(b, 1, 3, f); }
    fclose(f);
  }
}
