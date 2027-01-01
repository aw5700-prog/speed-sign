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

static int lastCode = 0;
static bool openUrl(HTTPClient& h, WiFiClientSecure& c, const String& file) {
  h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  h.setTimeout(15000);
  if (!h.begin(c, "https://github.com/" + repo + "/releases/" + (!doingFw ? "latest/download/" : testReleases ? "download/firmware-test/" : "download/firmware/") + file)) return false;
  int code = lastCode = h.GET(); Serial.printf("get %s: %d\n", file.c_str(), code);      // negative = could not connect
  return code == 200;
}
// Why was a certificate refused? Fetches the chain without trusting it, prints it, and checks it three times: the same
// flags each time mean a root is missing, different results mean the sums are going wrong. Nothing is downloaded.
static void explain(const char* host) {
  WiFiClientSecure c; c.setInsecure();
  if (!c.connect(host, 443)) { Serial.printf("cert: cannot connect to %s\n", host); return; }
  mbedtls_x509_crt ca; mbedtls_x509_crt_init(&ca);
  int bad = mbedtls_x509_crt_parse(&ca, (const unsigned char*)ROOTS_PEM, strlen(ROOTS_PEM) + 1);
  const mbedtls_x509_crt* chain = c.getPeerCertificate();
  Serial.printf("cert: %s, roots unread %d, %u heap free\n", host, bad, (unsigned)ESP.getFreeHeap());
  char t[160];
  for (const mbedtls_x509_crt* k = chain; k && k->version; k = k->next) {
    mbedtls_x509_dn_gets(t, sizeof t, &k->subject); Serial.printf("cert:   %s\n", t);
    mbedtls_x509_dn_gets(t, sizeof t, &k->issuer); Serial.printf("cert:     from %s, until %04d-%02d-%02d\n", t, k->valid_to.year, k->valid_to.mon, k->valid_to.day);
  }
  for (int i = 0; i < 3 && chain; i++) {
    uint32_t flags = 0, t0 = millis(); int r = mbedtls_x509_crt_verify(const_cast<mbedtls_x509_crt*>(chain), &ca, nullptr, host, &flags, nullptr, nullptr);
    Serial.printf("cert:   check %d: result %d, flags 0x%lx, %lu ms\n", i + 1, r, (unsigned long)flags, (unsigned long)(millis() - t0));
  }
  mbedtls_x509_crt_free(&ca); c.stop();
}
static bool openWithRetry(HTTPClient& h, WiFiClientSecure& c, const String& file) {
  for (int i = 0; i < 4; i++) {
    if (openUrl(h, c, file)) return true;
    if (lastCode > 0) return false;                                       // the server answered: trying again will not help
    h.end(); c.stop();
    static bool explained = false;
    if (!explained) { explained = true; explain("github.com"); explain("release-assets.githubusercontent.com"); }
    delay(1000 * (i + 1));
  }
  return false;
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
    if (!openWithRetry(h, c, doingFw ? "firmware.txt" : "manifest.txt")) return !doingFw ? "cannot read manifest" : lastCode == 404 ? (testReleases ? "No test release yet" : "No stable release yet") : "Cannot reach GitHub";
    man = h.getString(); h.end(); }
  if (field(man, "format") != "1") return "needs newer firmware";
  const uint32_t version = field(man, "version").toInt(), size = strtoul(field(man, "size").c_str(), nullptr, 10);
  const String want = field(man, "sha256");
  if (!size || want.length() != 64) return "bad manifest";
  if (version <= (doingFw ? (uint32_t)FW_NUMBER : haveVersion)) return nullptr;

  phase = DOWNLOADING; crash::net(3);
  const char* err = nullptr;
  const char* part = doingFw ? "/update.new" : "/map.new";
  // Open the file before the connection takes its share of memory
  uint8_t* buf = (uint8_t*)malloc(4096);
  if (!buf) return "out of memory";
  SD.remove(part); errno = 0;
  File f = SD.open(part, FILE_WRITE);
  if (!f) { Serial.printf("card: cannot create %s, error %d (%s)\n", part, errno, strerror(errno)); free(buf); return "card: cannot create file"; }
  // The list above came over a verified connection and holds this file's SHA-256, which is checked at the end. That is
  // what makes the file trustworthy, so this connection does not repeat the slow certificate check.
  WiFiClientSecure c; c.setInsecure(); HTTPClient h;
  if (!openWithRetry(h, c, doingFw ? "update.bin" : "map.bin")) { f.close(); free(buf); return "cannot download"; }
  mbedtls_sha256_context sha; mbedtls_sha256_init(&sha); mbedtls_sha256_starts_ret(&sha, 0);
  WiFiClient* in = h.getStreamPtr();
  uint32_t got = 0, last = millis();
  while (got < size && !err) {
    // whole 4 KB blocks: much kinder to the card than whatever size happens to arrive
    const uint32_t block = min((uint32_t)4096, size - got); uint32_t n = 0;
    while (n < block && !err) {
      if (in->available() <= 0) { if (!in->connected() || millis() - last > 20000) err = "download dropped"; else delay(5); continue; }
      int k = in->read(buf + n, block - n);
      if (k > 0) { n += k; last = millis(); }
    }
    if (err) break;
    for (int attempt = 1;; attempt++) {
      errno = 0;
      if (f && f.seek(got) && f.write(buf, block) == block) { f.flush(); if (!f.getWriteError()) break; }
      Serial.printf("card: write failed at %lu, try %d, error %d (%s), %u heap free\n", (unsigned long)got, attempt, errno, strerror(errno), (unsigned)ESP.getFreeHeap());
      if (attempt == 5) { err = "card write failed"; break; }
      if (f) f.close();                                                   // the handle is no use after an error: open it again
      delay(200 * attempt); f = SD.open(part, "r+");
    }
    if (err) break;
    mbedtls_sha256_update_ret(&sha, buf, block);
    got += block; percent = (uint64_t)got * 100 / size;
  }
  if (f) f.close();
  h.end(); free(buf);
  uint8_t d[32]; mbedtls_sha256_finish_ret(&sha, d); mbedtls_sha256_free(&sha);
  if (!err) { char hex[65]; for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", d[i]); if (!want.equalsIgnoreCase(hex)) err = "checksum wrong"; }
  if (err) { SD.remove(part); return err; }
  if (doingFw) { SD.remove("/update.bin"); if (!SD.rename(part, "/update.bin")) return "card write failed"; }
  phase = READY;
  return nullptr;
}
// After a failed write: can the card be written at all? Run with Wi-Fi on and again with it off.
static bool cardTest(const char* when) {
  static uint8_t b[512]; bool ok = false; errno = 0;
  File f = SD.open("/cardtest.tmp", FILE_WRITE);
  if (f) { ok = true; for (int i = 0; i < 128 && ok; i++) { memset(b, i, sizeof b); ok = f.write(b, sizeof b) == sizeof b; } f.flush(); ok = ok && !f.getWriteError(); f.close(); }
  if (ok) { f = SD.open("/cardtest.tmp"); for (int i = 0; i < 128 && ok; i++) ok = f.read(b, sizeof b) == sizeof b && b[0] == i && b[511] == i; f.close(); }
  Serial.printf("card test, %s: %s, error %d (%s)\n", when, ok ? "good" : "FAILED", errno, strerror(errno));
  SD.remove("/cardtest.tmp"); return ok;
}
static void cardReport() {
  Serial.printf("card: type %d, %llu MB, %llu MB used\n", (int)SD.cardType(), SD.totalBytes() >> 20, SD.usedBytes() >> 20);
  bool on = cardTest("Wi-Fi on");
  WiFi.disconnect(true); WiFi.mode(WIFI_OFF); delay(500);
  bool off = cardTest("Wi-Fi off");
  why = fwWhy = off ? (on ? "card error, now OK: try again" : "card fails with Wi-Fi on") : "card cannot be written";
}
static void body(void*) {
  // Checking GitHub's certificates is several seconds of solid maths. Without this the watchdog takes it for a hang
  // and restarts the chip. Wi-Fi and the sign itself are unaffected: they outrank this task or run on the other core.
  const Phase mapPhase = phase;                                           // what the map was doing, if this is a firmware check
  disableCore0WDT();
  const char* e = run();
  const bool cardBad = e && !strncmp(e, "card", 4);
  if (cardBad) { cardReport(); e = why; }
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
