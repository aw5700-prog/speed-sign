// Says why the last restart happened: on screen, on serial and in /restarts.txt on the card.
// Also stops a restart loop if the Wi-Fi check is what brings it down.
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>

namespace crash {
struct Trace { uint32_t magic; volatile uint32_t loopStage, netStage, upMs; };
RTC_NOINIT_ATTR static Trace now;                 // survives a crash, not a power cut
static Trace last;
static bool valid = false;
static esp_reset_reason_t reason;

static const char* const LOOP[] = {"start", "screen", "SD card", "map", "GPS setup", "GPS data", "matching", "drive log", "map swap", "drawing", "idle"};
enum { L_START, L_SCREEN, L_SD, L_MAP, L_GPS, L_DATA, L_MATCH, L_LOG, L_SWAP, L_DRAW, L_IDLE };
static const char* const NET[] = {"off", "joining Wi-Fi", "checking map", "downloading", "stopping Wi-Fi", "phone setup"};
static void at(uint32_t s) { now.loopStage = s; now.upMs = millis(); }
static void net(uint32_t s) { now.netStage = s; }

static const char* why() {
  switch (reason) {
    case ESP_RST_POWERON:  return "POWER ON";
    case ESP_RST_EXT:      return "RESET PIN";
    case ESP_RST_SW:       return "SOFTWARE";
    case ESP_RST_PANIC:    return "CRASH";
    case ESP_RST_INT_WDT:  return "WATCHDOG INT";
    case ESP_RST_TASK_WDT: return "WATCHDOG TASK";
    case ESP_RST_WDT:      return "WATCHDOG";
    case ESP_RST_BROWNOUT: return "LOW VOLTAGE";
    default:               return "UNKNOWN";
  }
}
static bool abnormal() { return reason != ESP_RST_POWERON && reason != ESP_RST_EXT; }
static const char* loopName() { return valid && last.loopStage <= L_IDLE ? LOOP[last.loopStage] : "?"; }
static const char* netName() { return valid && last.netStage <= 5 ? NET[last.netStage] : "?"; }
static void begin() {
  reason = esp_reset_reason();
  valid = now.magic == 0x51675369;
  last.loopStage = now.loopStage; last.netStage = now.netStage; last.upMs = now.upMs;
  now.magic = 0x51675369; now.loopStage = 0; now.netStage = 0; now.upMs = 0;
}
// A count kept in flash goes up before Wi-Fi starts and back to 0 when it has finished.
// Skip Wi-Fi this time if it was running when we went down, or if it has failed to finish three times running.
static bool wifiAllowed(Preferences& p) { int n = p.getInt("net", 0); return !((n >= 1 && abnormal()) || n >= 3); }
static void wifiStarting(Preferences& p) { p.putInt("net", p.getInt("net", 0) + 1); }
static void wifiFinished(Preferences& p) { p.putInt("net", 0); }
}  // namespace crash
