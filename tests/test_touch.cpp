// Runs the real touch reader against a simulated XPT2046. The chip listens for a new command while it is still
// sending the last answer, so anything left on the data line then is taken as one.
#define ARDUINO 1
#include <cstdio>
#include <Arduino.h>
#include "touch_board.h"
#include "../firmware/src/touch.h"
struct Chip {
  int cs = 1, clk = 0, din = 0, out = 0, ctl = 0, got = 0, bit = -1, value = 0; bool taking = false, eight = false; int ch[8] = {};
  int pending = -1;
  void rise() {
    if (!taking) { if (din && bit < 4) { taking = true; ctl = 1; got = 1; } return; }   // start bit, allowed once the last answer is nearly out
    ctl = ctl << 1 | din; if (++got == 8) pending = 1;
  }
  void fall() {
    if (pending == 1) { pending = -1; taking = false; eight = ctl & 8; value = ch[ctl >> 4 & 7]; if (eight) value >>= 4; bit = eight ? 8 : 12; out = 0; return; }
    if (bit > 0) { bit--; out = value >> bit & 1; } else { bit = -1; out = 0; }
  }
} chip;
void pinMode(int, int) {} void delayMicroseconds(int) {}
void digitalWrite(int p, int v) {
  if (p == TOUCH_CS) { chip.cs = v; if (v) { int c[8]; for (int i = 0; i < 8; i++) c[i] = chip.ch[i]; chip = Chip(); for (int i = 0; i < 8; i++) chip.ch[i] = c[i]; } }
  else if (p == TOUCH_MOSI) chip.din = v;
  else if (p == TOUCH_CLK && v != chip.clk) { chip.clk = v; if (!chip.cs) { if (v) chip.rise(); else chip.fall(); } }
}
int digitalRead(int p) { return p == TOUCH_MISO ? chip.out : 1; }
int main() {
  float x, y; int bad = 0; touch::begin();
  for (int px = 300; px < 3900; px += 171) for (int py = 300; py < 3900; py += 333) {
    chip.ch[5] = px; chip.ch[1] = py; chip.ch[3] = 900; chip.ch[4] = 2100;                          // X, Y, Z1, Z2 pressed
    if (!touch::raw(x, y) || x != px || y != py) { if (!bad++) printf("wanted %d,%d got %.0f,%.0f (x %d y %d z1 %d z2 %d)\n", px, py, x, y, touch::seen.x, touch::seen.y, touch::seen.z1, touch::seen.z2); }
  }
  chip.ch[5] = 40; chip.ch[1] = 4095; chip.ch[3] = 5; chip.ch[4] = 4090; if (touch::raw(x, y)) { bad++; puts("idle panel read as a press"); }
  puts(bad ? "touch test FAILED" : "touch test passed"); return bad != 0;
}
