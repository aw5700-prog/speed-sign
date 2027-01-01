// Background map update: manifest -> /map.new -> check SHA-256 -> the main loop swaps it in.
// The old map stays in use throughout, so a dropped connection or the key going off costs nothing.
#pragma once
#include <HTTPClient.h>
#include <SD.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <mbedtls/sha256.h>
#include "crash.h"
#include "version.h"

extern const char ROOTS_PEM[] asm("_binary_src_roots_pem_start");

namespace updater {
enum Phase { IDLE, CONNECTING, CHECKING, DOWNLOADING, READY, DONE, FAILED };
static volatile Phase phase = IDLE;
static volatile int percent = 0;
static volatile bool finished = false;
static const char* volatile why = "";
static String ssid, pass, repo = "aw5700-prog/speed-sign";
static uint32_t haveVersion = 0;
static TaskHandle_t task = nullptr;
// Firmware uses the same download path. The file goes to the card, and the next start installs it.
enum Fw { FW_IDLE, FW_BUSY, FW_READY, FW_CURRENT, FW_FAILED };
static volatile Fw fw = FW_IDLE;
static const char* volatile fwWhy = "";
static volatile bool doingFw = false;
static bool testReleases = false;

static bool openUrl(HTTPClient& h, WiFiClientSecure& c, const String& file) {
  h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  h.setTimeout(15000);
  if (!h.begin(c, "https://github.com/" + repo + "/releases/" + (!doingFw ? "latest/download/" : testReleases ? "download/firmware-test/" : "download/firmware/") + file)) return false;
  int code = h.GET(); Serial.printf("get %s: %d\n", file.c_str(), code);      // negative = could not connect
  return code == 200;
}
static String field(const String& s, const char* key) {
  int i = s.indexOf(String(key) + "="); if (i < 0) return "";
  int e = s.indexOf('\n', i); return s.substring(i + strlen(key) + 1, e < 0 ? s.length() : e);
}
static const char* run() {
  phase = CONNECTING; crash::net(1);
  if (WiFi.status() != WL_CONNECTED) { WiFi.mode(WIFI_STA); WiFi.setTxPower(WIFI_POWER_15dBm); WiFi.begin(ssid.c_str(), pass.c_str());   // gentler on the 3.3 V supply
  }
  for (int i = 0; i < 100 && WiFi.status() != WL_CONNECTED; i++) delay(200);
  if (WiFi.status() != WL_CONNECTED) { Serial.printf("wifi: not joined, status %d\n", (int)WiFi.status()); return "no Wi-Fi"; }
  WiFi.setSleep(false);
  Serial.printf("wifi: joined, signal %d dBm, ip %s, gateway %s, dns %s\n", (int)WiFi.RSSI(), WiFi.localIP().toString().c_str(),
                WiFi.gatewayIP().toString().c_str(), WiFi.dnsIP().toString().c_str());
  IPAddress found; bool dns = false;
  for (int i = 0; i < 2 && !dns; i++) { dns = WiFi.hostByName("github.com", found); if (!dns) delay(1000); }
  if (!dns) {                                                             // the router's DNS is not answering: try public ones
    Serial.println("wifi: router DNS failed, trying 1.1.1.1 and 8.8.8.8");
    WiFi.config(WiFi.localIP(), WiFi.gatewayIP(), WiFi.subnetMask(), IPAddress(1, 1, 1, 1), IPAddress(8, 8, 8, 8));
    delay(500);
    for (int i = 0; i < 2 && !dns; i++) { dns = WiFi.hostByName("github.com", found); if (!dns) delay(1000); }
    if (!dns) return "joined Wi-Fi but no internet";
  }
  Serial.printf("wifi: github.com is %s\n", found.toString().c_str());
  phase = CHECKING; crash::net(2);
  configTime(0, 0, "pool.ntp.org", "time.google.com");                    // certificates need the date
  for (int i = 0; i < 50 && time(nullptr) < 1700000000; i++) delay(200);
  Serial.printf("wifi: clock %s, %u heap free\n", time(nullptr) < 1700000000 ? "NOT set" : "set", (unsigned)ESP.getFreeHeap());
  String man;
  { WiFiClientSecure c; c.setCACert(ROOTS_PEM); HTTPClient h;
    if (!openUrl(h, c, doingFw ? "firmware.txt" : "manifest.txt")) return doingFw ? "no release found" : "cannot read manifest";
    man = h.getString(); h.end(); }
  if (field(man, "format") != "1") return "needs newer firmware";
  const uint32_t version = field(man, "version").toInt(), size = strtoul(field(man, "size").c_str(), nullptr, 10);
  const String want = field(man, "sha256");
  if (!size || want.length() != 64) return "bad manifest";
  if (version <= (doingFw ? (uint32_t)FW_NUMBER : haveVersion)) return nullptr;

  phase = DOWNLOADING; crash::net(3);
  const char* err = nullptr;
  WiFiClientSecure c; c.setCACert(ROOTS_PEM); HTTPClient h;
  if (!openUrl(h, c, doingFw ? "update.bin" : "map.bin")) return "cannot download";
  const char* part = doingFw ? "/update.new" : "/map.new";
  SD.remove(part);
  File f = SD.open(part, FILE_WRITE);
  uint8_t* buf = (uint8_t*)malloc(4096);
  if (!f || !buf) { free(buf); return "card write failed"; }
  mbedtls_sha256_context sha; mbedtls_sha256_init(&sha); mbedtls_sha256_starts_ret(&sha, 0);
  WiFiClient* in = h.getStreamPtr();
  uint32_t got = 0, last = millis();
  while (got < size) {
    int n = in->available();
    if (n <= 0) { if (!in->connected() || millis() - last > 20000) { err = "download dropped"; break; } delay(5); continue; }
    n = in->read(buf, min(n, (int)min((uint32_t)4096, size - got)));
    if (n <= 0) continue;
    if (f.write(buf, n) != (size_t)n) { err = "card write failed"; break; }
    mbedtls_sha256_update_ret(&sha, buf, n);
    got += n; last = millis(); percent = (uint64_t)got * 100 / size;
  }
  f.close(); h.end(); free(buf);
  uint8_t d[32]; mbedtls_sha256_finish_ret(&sha, d); mbedtls_sha256_free(&sha);
  if (!err) { char hex[65]; for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", d[i]); if (!want.equalsIgnoreCase(hex)) err = "checksum wrong"; }
  if (err) { SD.remove(part); return err; }
  if (doingFw) { SD.remove("/update.bin"); if (!SD.rename(part, "/update.bin")) return "card write failed"; }
  phase = READY;
  return nullptr;
}
static void body(void*) {
  // Checking GitHub's certificates is several seconds of solid maths. Without this the watchdog takes it for a hang
  // and restarts the chip. Wi-Fi and the sign itself are unaffected: they outrank this task or run on the other core.
  const Phase mapPhase = phase;                                           // what the map was doing, if this is a firmware check
  disableCore0WDT();
  const char* e = run();
  enableCore0WDT();
  Serial.printf("update task: %u bytes of stack unused, %u heap free\n", (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)ESP.getFreeHeap());
  crash::net(4);
  if (WiFi.status() != WL_CONNECTED) { WiFi.disconnect(true); WiFi.mode(WIFI_OFF); }   // if joined, stay on until we drive off
  crash::net(0); finished = true;
  if (doingFw) {
    fwWhy = e ? e : ""; fw = e ? FW_FAILED : phase == READY ? FW_READY : FW_CURRENT;
    Serial.printf("firmware check: %s\n", e ? e : fw == FW_READY ? "downloaded" : "already current");
    phase = mapPhase; doingFw = false;
  } else if (e) { why = e; phase = FAILED; Serial.printf("update: %s\n", e); } else if (phase != READY) { phase = DONE; Serial.println("update: map is current"); }
  task = nullptr; vTaskDelete(nullptr);
}
static bool linked() { return WiFi.getMode() != WIFI_OFF && WiFi.status() == WL_CONNECTED; }
static void wifiOff() { if (WiFi.getMode() != WIFI_OFF) { WiFi.disconnect(true); WiFi.mode(WIFI_OFF); Serial.println("wifi: off, driving"); } }
static bool busy() { return task != nullptr; }
static void start(uint32_t have, bool firmware = false) {
  if (busy() || phase == READY || !ssid.length() || repo.indexOf('/') < 1) return;
  haveVersion = have; percent = 0; doingFw = firmware; if (firmware) { fw = FW_BUSY; fwWhy = ""; }
  xTaskCreatePinnedToCore(body, "update", 16384, nullptr, 1, &task, 0);
}
}  // namespace updater
