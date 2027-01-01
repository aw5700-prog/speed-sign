// Standalone GPS speed and speed-limit sign. Advisory only: the posted sign always wins.
#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include "board.h"
#include "crash.h"
#include "nmea.h"
#include "ui.h"
#include "updater.h"

static Display tft;
static SPIClass sdSpi(VSPI);
static Preferences prefs;
static Gps gps;
static MapFile mapf;
static Matcher matcher(mapf);
static File mapFile, logFile;
static bool sdOk = false, logging = true;
static const int order[4] = PORTRAITS;
static int way = 0;                                                       // index into order

struct SdReader : Reader {
  bool readAt(uint32_t o, void* d, uint32_t n) override { return mapFile && mapFile.seek(o) && mapFile.read((uint8_t*)d, n) == n; }
  uint32_t size() override { return mapFile ? mapFile.size() : 0; }
} sdReader;

static bool openMap(const char* path) {
  if (mapFile) mapFile.close();
  mapFile = SD.open(path, FILE_READ);
  return mapFile && mapf.open(&sdReader);
}
static void openBestMap() {
  mapf.ok = false;
  if (!sdOk) return;
  if (!openMap("/map.bin") && openMap("/map.old")) Serial.println("map.bin unusable: running on map.old");
  Serial.printf("map %s version %lu, %lu cells\n", mapf.ok ? "ok" : "MISSING", (unsigned long)(mapf.ok ? mapf.h.version : 0), (unsigned long)(mapf.ok ? mapf.h.nCells : 0));
}
static void swapMap() {                                                   // after a verified download
  if (mapFile) mapFile.close();
  mapf.ok = false;
  SD.remove("/map.old"); SD.rename("/map.bin", "/map.old");
  if (!SD.rename("/map.new", "/map.bin")) Serial.println("swap failed");
  openBestMap(); matcher.reset();
  updater::phase = updater::DONE;
}
static void readConfig() {                                                // config.txt on the card: never put it on GitHub
  File f = SD.open("/config.txt");
  while (f && f.available()) {
    String l = f.readStringUntil('\n'); l.replace("\r", "");
    int e = l.indexOf('='); if (e < 1 || l[0] == '#') continue;
    String k = l.substring(0, e), v = l.substring(e + 1); k.trim();
    if (k == "ssid") updater::ssid = v; else if (k == "password") updater::pass = v;
    else if (k == "repo") { v.trim(); updater::repo = v; } else if (k == "log") logging = v.toInt() != 0;
  }
  if (f) f.close();
}

// Ask the M10S for 5 fixes a second and only the two sentences we use. RAM only, so a power cycle restores the module.
// If the GPS RX wire is not connected nothing breaks: it simply stays at 1 per second.
static void ubxSet(uint32_t key, uint16_t val, int bytes) {
  uint8_t m[18] = {0xB5, 0x62, 0x06, 0x8A, (uint8_t)(8 + bytes), 0, 0, 1, 0, 0, (uint8_t)key, (uint8_t)(key >> 8), (uint8_t)(key >> 16), (uint8_t)(key >> 24), (uint8_t)val};
  int n = 14; if (bytes == 2) m[15] = val >> 8; n += bytes;
  uint8_t a = 0, b = 0; for (int i = 2; i < n; i++) { a += m[i]; b += a; }
  Serial2.write(m, n); Serial2.write(a); Serial2.write(b); Serial2.flush(); delay(30);
}
static void setupGps() {
  Serial2.setRxBufferSize(2048);
  Serial2.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(100);
  ubxSet(0x209100C5, 0, 1); ubxSet(0x209100C0, 0, 1); ubxSet(0x209100CA, 0, 1); ubxSet(0x209100B1, 0, 1);   // GSV GSA GLL VTG off
  ubxSet(0x209100D4, 1, 1);                                                                                // GST: accuracy estimate
  ubxSet(0x30210001, 200, 2);                                                                              // 200 ms
}

static void logFix(const Fix& f, const Sign& s) {                         // one line a second, for checking the map afterwards
  static uint32_t last = 0, flushed = 0;
  if (!logging || !sdOk || f.ms - last < 1000 || f.utcMin <= 0) return;
  last = f.ms;
  if (!logFile) {
    SD.mkdir("/log"); char p[40]; snprintf(p, sizeof p, "/log/%ld.csv", (long)f.utcMin);
    logFile = SD.open(p, FILE_WRITE); if (!logFile) { logging = false; return; }
    logFile.println("utc_min,lat,lon,kmh,course,hdop,state,limit,school,osm,variable,assumed,road_dist_m,sats,accuracy_m,lines,misreads");
  }
  logFile.printf("%ld,%.6f,%.6f,%.1f,%.0f,%.1f,%d,%d,%d,%d,%d,%d,%.1f,%d,%d,%d,%lu\n", (long)f.utcMin, f.lat / 1e6, f.lon / 1e6, f.kmh, f.course == f.course ? f.course : -1, f.hdop,
                 s.state, s.limit, s.school, s.osm, s.variable, s.assumed, s.dist, gps.sats, gps.metres(f.ms), mapf.nRecs, (unsigned long)mapf.badReads);
  if (f.ms - flushed > 10000) { flushed = f.ms; logFile.flush(); }
}

static void checkForMap() { crash::wifiStarting(prefs); updater::start(mapf.ok ? mapf.h.version : 0); }

static void reportRestart() {
  Serial.printf("\nrestart: %s, loop: %s, net: %s, after %lu ms, heap %u\n", crash::why(), crash::loopName(), crash::netName(), (unsigned long)crash::last.upMs, (unsigned)ESP.getFreeHeap());
  if (!crash::abnormal()) return;
  char a[40], b[60];
  snprintf(a, sizeof a, "%s", crash::why());
  snprintf(b, sizeof b, "%s / %s", crash::loopName(), crash::netName());
  ui::message(tft, a, b);
  snprintf(b, sizeof b, "after %lu.%lu s", (unsigned long)crash::last.upMs / 1000, (unsigned long)crash::last.upMs / 100 % 10);
  ui::label(tft, "RESTARTED", 100, ui::AMBER, ui::BLACK); ui::label(tft, b, 210, ui::GREY, ui::BLACK);
  if (sdOk) {
    File f = SD.open("/restarts.txt", FILE_APPEND);
    if (f) { f.printf("%s, loop: %s, net: %s, after %lu ms\n", crash::why(), crash::loopName(), crash::netName(), (unsigned long)crash::last.upMs); f.close(); }
  }
  delay(6000); tft.fillScreen(0);
}

static Sign shown; static bool redraw = true;

static void button() {
  static uint32_t down = 0;
  bool b = digitalRead(BUTTON_PIN) == LOW;
  if (b && !down) down = millis();
  if (!b && down) {
    uint32_t held = millis() - down; down = 0;
    if (held > 1500) checkForMap();                                       // long press: check for a new map
    else if (held > 40) {                                                 // short press: next orientation
      way = (way + 1) % 4; prefs.putInt("way", way); tft.setRotation(order[way]); tft.fillScreen(0); redraw = true;
    }
  }
}

void setup() {
  Serial.begin(115200);
  crash::begin();
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  prefs.begin("sign"); way = prefs.getInt("way", 0) & 3;
  crash::at(crash::L_SCREEN);
  tft.init(); tft.setRotation(order[way]); tft.setBrightness(255); tft.fillScreen(0);
  Serial.printf("screen %dx%d\n", (int)tft.width(), (int)tft.height());
  crash::at(crash::L_SD);
  sdSpi.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  sdOk = SD.begin(SD_CS, sdSpi, 20000000, "/sd", 6);
  reportRestart();
  crash::at(crash::L_MAP);
  if (sdOk) { readConfig(); openBestMap(); } else ui::message(tft, "NO SD CARD", "map and updates off");
  if (!sdOk) { delay(2500); tft.fillScreen(0); }
  crash::at(crash::L_GPS);
  setupGps();
  if (!crash::wifiAllowed(prefs)) { Serial.println("Wi-Fi check skipped: it was running at the last restart. Hold BOOT to try it."); updater::phase = updater::FAILED; }
}

void loop() {
  static uint32_t lastFix = 0, lastUi = 0;
  const uint32_t now = millis();
  static bool checked = false;
  if (!checked && now > 10000) { checked = true; if (sdOk && crash::wifiAllowed(prefs) && updater::ssid.length()) checkForMap(); }   // let everything settle first
  if (updater::finished) { updater::finished = false; crash::wifiFinished(prefs); }
  crash::at(crash::L_DATA);
  // At most one fix per pass, so a slow card can never hold up the screen. If we fall behind, skip to the newest.
  while (Serial2.available()) {
    if (!gps.feed((char)Serial2.read(), millis())) continue;
    lastFix = gps.fix.ms;
    if (Serial2.available() > 300) continue;
    uint32_t t0 = millis(), r0 = mapf.reads;
    crash::at(crash::L_MATCH); matcher.update(gps.fix);
    uint32_t t1 = millis();
    crash::at(crash::L_LOG); logFix(gps.fix, matcher.sign());
    uint32_t t2 = millis();
    static bool first = true;
    if (first || t2 - t0 > 150) Serial.printf("%s: match %lu ms (%lu card reads, %d lines), log %lu ms\n", first ? "first fix" : "slow", (unsigned long)(t1 - t0),
                                              (unsigned long)(mapf.reads - r0), mapf.nRecs, (unsigned long)(t2 - t1));
    if (first) { const Sign& q = matcher.sign(); Serial.printf("sign: state %d, limit %d, variable %d, school %d, osm %d, road %.0f m away\n", q.state, q.limit, q.variable, q.school, q.osm, q.dist); }
    first = false;
    break;
  }
  const bool have = lastFix && now - lastFix < 3000;
  if (!have && matcher.sign().state != S_NOFIX) matcher.lost();
  if (updater::phase == updater::READY && !updater::busy()) { crash::at(crash::L_SWAP); swapMap(); }
  button();

  crash::at(crash::L_IDLE);
  if (now - lastUi < 100 && !redraw) { delay(2); return; }
  crash::at(crash::L_DRAW);
  lastUi = now;
  Sign s = matcher.sign();
  if (!have && !mapf.ok) s.state = S_NOMAP;
  if (redraw || !s.same(shown)) { ui::sign(tft, s); shown = s; }
  static int lastV = -2, lastOver = -1; int v = have ? (int)(gps.fix.kmh + .5f) : -1, lim = s.state == S_OK ? s.limit : 0;
  if (redraw || v != lastV || lim != lastOver) { ui::speed(tft, have, gps.fix.kmh, lim); lastV = v; lastOver = lim; }
  static uint16_t lastCorner = 1; uint16_t c = s.school ? ((now / 500) & 1 ? ui::AMBER : ui::BLACK) : 0;
  if (s.school && (redraw || c != lastCorner)) { ui::corners(tft, c); lastCorner = c; }
  // off once we are really moving, or once the access point has gone
  static uint32_t fastSince = 0;
  if (have && gps.fix.kmh > 15) { if (!fastSince) fastSince = now; } else fastSince = 0;
  if (!updater::busy() && fastSince && now - fastSince > 5000) updater::wifiOff();

  static ui::Bar lastBar; ui::Bar b;
  b.data = gps.lastOk && now - gps.lastOk < 3000; b.fix = have; b.sats = gps.sats; b.metres = gps.metres(now);
  b.wifi = updater::linked() ? ui::WIFI_YES : updater::phase == updater::CONNECTING ? ui::WIFI_JOINING : ui::WIFI_NO;
  b.map = updater::phase == updater::DOWNLOADING ? ui::MAP_LOADING : !mapf.ok ? ui::MAP_NONE : s.calUnknown || updater::phase == updater::FAILED ? ui::MAP_WARN
        : updater::phase == updater::DONE ? ui::MAP_CURRENT : ui::MAP_LOADED;
  b.percent = b.map == ui::MAP_LOADING ? updater::percent : 0;
  if (redraw || !(b == lastBar)) { ui::bar(tft, b); lastBar = b; }
  static uint32_t lastBad = 0; if (mapf.badReads != lastBad) { lastBad = mapf.badReads; Serial.printf("card misread, %lu so far\n", (unsigned long)lastBad); }
  redraw = false;
}
