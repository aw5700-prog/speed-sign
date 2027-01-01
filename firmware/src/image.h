// Checks that a file really is an update for this sign before anything is written. No hardware dependencies.
#pragma once
#include "mapfile.h"
enum ImageKind { IMG_OK, IMG_UNREADABLE, IMG_FULL_FLASH, IMG_NOT_FIRMWARE, IMG_NOT_OURS, IMG_TOO_BIG };
static ImageKind checkImage(Reader& r, char* version, uint32_t n, uint32_t slot) {
  static uint8_t b[4096 + 48]; *version = 0;                               // too big for the stack
  const uint32_t size = r.size();
  if (size < 65536 || !r.readAt(0, b, 64)) return IMG_UNREADABLE;
  const bool app = b[0] == 0xE9 && b[32] == 0x32 && b[33] == 0x54 && b[34] == 0xCD && b[35] == 0xAB;
  if (!app) { uint8_t m = 0; return b[0] == 0xFF && r.readAt(0x1000, &m, 1) && m == 0xE9 ? IMG_FULL_FLASH : IMG_NOT_FIRMWARE; }
  if (size > slot) return IMG_TOO_BIG;
  char key[] = "SPEEDSIGN-FX:"; key[11] = 'W';                             // spelt so that this line does not match itself
  const uint32_t kl = sizeof key - 1;
  for (uint32_t at = 0; at < size; at += 4096) {
    uint32_t len = size - at < sizeof b ? size - at : sizeof b;
    if (!r.readAt(at, b, len)) return IMG_UNREADABLE;
    for (uint32_t i = 0; i < 4096 && i + kl < len; i++) {
      if (b[i] != 'S' || memcmp(b + i, key, kl)) continue;
      uint32_t k = 0; const uint8_t* p = b + i + kl;
      while (k + 1 < n && i + kl + k < len && p[k] != ':' && p[k]) { version[k] = p[k]; k++; }
      version[k] = 0; return IMG_OK;
    }
  }
  return IMG_NOT_OURS;
}
