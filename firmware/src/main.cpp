// Standalone GPS speed and speed-limit sign. Advisory only: the posted sign always wins.
#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include "board.h"
#include "crash.h"
#include "image.h"
#include "menu.h"
#include "nmea.h"
#include "portal.h"
#include "sun.h"
#include "touch.h"
#include "ui.h"
#include "updater.h"
#include "version.h"
#include <Update.h>
#include <esp_ota_ops.h>

// A new firmware is on trial until it has run for 20 s. If it crashes or is switched off before then, the chip goes
// back to the previous one by itself.
extern "C" bool verifyRollbackLater() { return true; }

static Display tft;
static SPIClass sdSpi(VSPI);
static Preferences prefs;
static Gps gps;
static MapFile mapf;
static Matcher matcher(mapf);
static File mapFile, logFile;
static bool sdOk = false, logging = false;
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
    // settings made on the screen win over the card
    const bool own = prefs.getBool("wifiset", false);
    if (k == "ssid") { if (!own) updater::ssid = v; } else if (k == "password") { if (!own) updater::pass = v; }
    else if (k == "repo") { v.trim(); updater::repo = v; } else if (k == "log") { if (!prefs.isKey("log")) logging = v.toInt() != 0; }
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

// ------------------------------------------------------------------ settings, menus, touch
static menu::Page page = menu::CLOSED;
static menu::View view;
static uint32_t pageSince = 0, lastFix = 0;
static Calib calib;
static bool calibrated = false;
static TapLogic taps;
static char unit[5];

static bool gpsNow() { return lastFix && millis() - lastFix < 3000; }
static bool flipped() { return (way & 1) != (prefs.getInt("calway", 0) & 1); }

static void setBacklight() {
  static float elevation = -1; static bool known = false; static uint8_t last = 0;      // until we know: dusk level
  if (gps.fix.utcMin > 0) {
    int lat = prefs.getInt("lat", -30), lon = prefs.getInt("lon", 150);                  // whole degrees, near enough for sunset
    if (gpsNow()) {
      int a = lround(gps.fix.lat / 1e6), b = lround(gps.fix.lon / 1e6);
      if (a != lat || b != lon) { prefs.putInt("lat", lat = a); prefs.putInt("lon", lon = b); }
    }
    elevation = sunElevation(lat, lon, gps.fix.utcMin); known = true;
  }
  (void)known;
  uint8_t want = backlight(view.bright, elevation);
  if (want == last) return;
  if (last && page != menu::BRIGHT) want = last + (want > last ? (want - last + 7) / 8 : -((last - want + 7) / 8));   // ease towards it
  last = want; tft.setBrightness(want);
}
static void loadSettings() {
  view.bright = prefs.getInt("bright", 3); view.margin = prefs.getInt("margin", 2); view.advanced = prefs.getBool("adv", false);
  logging = prefs.getBool("log", false); view.test = updater::testReleases = prefs.getBool("test", false); strcpy(view.version, FW_VERSION);
  if (prefs.getBool("wifiset", false)) { updater::ssid = prefs.getString("ssid", ""); updater::pass = prefs.getString("wpass", ""); }
  calibrated = prefs.getBytes("calib", &calib, sizeof calib) == sizeof calib && prefs.getInt("calway", 0) / 2 == way / 2;
  uint64_t id = ESP.getEfuseMac(); snprintf(unit, sizeof unit, "%02X%02X", (unsigned)(id >> 32) & 255, (unsigned)(id >> 40) & 255);
}
static void dateText(char* out, size_t n, int32_t day) {
  static const char* const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int y, m, d; civilFromDays(day, y, m, d); snprintf(out, n, "%d %s %d", d, mon[m - 1], y);
}
static int32_t mapDay() { uint32_t v = mapf.h.version; return daysFromCivil(v / 10000, v / 100 % 100, v % 100); }
static int mapMonths() { return mapf.ok && gps.fix.utcMin > 0 ? (int)((gps.fix.utcMin / 1440 - mapDay()) / 30) : 0; }

static void fillView() {
  using namespace ui;
  snprintf(view.wifi, sizeof view.wifi, "%s", updater::ssid.c_str()); view.log = logging;
  view.nRows = 0; char t[40]; const uint32_t now = millis();
  snprintf(t, sizeof t, "%s, version %s", unit, FW_VERSION); view.row("Unit", t);
  const bool data = gps.lastOk && now - gps.lastOk < 3000;
  if (!data) view.row("GPS", "Not responding", HOT);
  else if (!gpsNow()) { snprintf(t, sizeof t, "Searching, %d satellites", gps.sats); view.row("GPS", t, AMBER); }
  else { snprintf(t, sizeof t, "Good, %d sats, %d m", gps.sats, gps.metres(now)); view.row("GPS", t, GREEN); }
  view.row("SD card", sdOk ? mapf.badReads ? "Some errors" : "Good" : "Not found", !sdOk ? HOT : mapf.badReads ? AMBER : GREEN);
  if (mapf.ok) {
    dateText(t, sizeof t, mapDay()); view.row("Map date", t, mapMonths() >= 6 ? AMBER : GREEN);
    int32_t end = mapf.calendarEnd(0);
    if (end) { dateText(t, sizeof t, end); view.row("School dates to", t, gps.fix.utcMin > 0 && gps.fix.utcMin / 1440 > end ? AMBER : WHITE); }
  } else view.row("Map", "Missing", HOT);
  view.row("Wi-Fi", updater::linked() ? "Connected" : updater::ssid.length() ? "Saved, not in use" : "Not set up", updater::linked() ? BLUE : WHITE);
  using namespace updater;
  view.row("Last map check", phase == DONE ? "Up to date" : phase == FAILED ? (*why ? why : "Skipped") : phase == IDLE ? "Not yet" : "Busy", phase == DONE ? GREEN : phase == FAILED ? AMBER : WHITE);
  snprintf(t, sizeof t, "%lu h %02lu min", (unsigned long)now / 3600000, (unsigned long)now / 60000 % 60); view.row("Running for", t);
  view.row("Last start", crash::why(), crash::abnormal() ? AMBER : WHITE);
}
static void open(menu::Page p) {
  if (page == menu::PHONE && p != menu::PHONE) { portal::end(); crash::net(0); }
  page = p; pageSince = millis();
  if (p == menu::CLOSED) { tft.fillScreen(0); redraw = true; return; }
  fillView(); menu::draw(tft, p, view);
}
static void turnTo(int w) { way = w; prefs.putInt("way", way); tft.setRotation(order[way]); calibrated = calibrated && prefs.getInt("calway", 0) / 2 == way / 2; }

// Three crosses, then a fourth to check. Gives up after 30 s without a touch.
static void calibrate() {
  static const float at[4][2] = {{30, 40}, {210, 60}, {110, 290}, {180, 220}};
  float raw[4][2]; Calib c;
  for (int i = 0; i < 4; i++) {
    tft.fillScreen(0);
    ui::label(tft, "Touch the centre", 140, ui::WHITE, ui::BLACK); ui::label(tft, "of the cross", 162, ui::WHITE, ui::BLACK);
    tft.drawFastHLine(at[i][0] - 14, at[i][1], 29, ui::AMBER); tft.drawFastVLine(at[i][0], at[i][1] - 14, 29, ui::AMBER);
    TapLogic t; float x = 0, y = 0; uint32_t start = millis();
    for (;;) {
      bool d = touch::raw(x, y); delay(10);
      if (t.update(d, x, y, millis()) == TAP_SHORT) break;
      if (millis() - start > 30000) { open(menu::CLOSED); return; }
    }
    raw[i][0] = t.x; raw[i][1] = t.y; delay(150);
  }
  int x = 0, y = 0; bool good = c.solve(raw, at);
  if (good) { c.apply(raw[3][0], raw[3][1], false, x, y); good = hypotf(x - at[3][0], y - at[3][1]) < 25; }
  Serial.printf("touch calibration %s, check point off by %d,%d\n", good ? "ok" : "REJECTED", (int)(x - at[3][0]), (int)(y - at[3][1]));
  if (good) { calib = c; calibrated = true; prefs.putBytes("calib", &calib, sizeof calib); prefs.putInt("calway", way); }
  ui::message(tft, good ? "Touch is set" : "Not quite", good ? "Tap the sign for the menu" : "Touch the screen to try again");
  delay(1800); open(menu::CLOSED);
}

// Installs /update.bin from the card into the spare slot. Losing power part way is harmless: the running program is
// untouched and the file is still there to try again.
static void installFromCard() {
  const String before = prefs.getString("fwold", "");
  if (before.length()) {
    prefs.remove("fwold");
    if (before == FW_VERSION) { ui::message(tft, "Update did not work", "The old version is back"); Serial.println("firmware: rolled back"); delay(5000); }
    else { ui::message(tft, "Updated", "version " FW_VERSION); delay(2500); }
  }
  if (!SD.exists("/update.bin")) return;
  struct FileReader : Reader {
    File f;
    bool readAt(uint32_t o, void* d, uint32_t n) override { return f && f.seek(o) && f.read((uint8_t*)d, n) == n; }
    uint32_t size() override { return f ? f.size() : 0; }
  } r;
  r.f = SD.open("/update.bin", FILE_READ);
  const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
  static char ver[24]; static const char* const bad[] = {"", "File cannot be read", "Use update.bin, not full", "Not a firmware file", "Not for this sign", "Too big"};
  ImageKind kind = slot ? checkImage(r, ver, sizeof ver, slot->size) : IMG_TOO_BIG;
  const char* err = kind == IMG_OK ? nullptr : bad[kind];
  if (!err && !strcmp(ver, FW_VERSION)) { r.f.close(); SD.remove("/update.done"); SD.rename("/update.bin", "/update.done"); return; }   // already on it
  Serial.printf("firmware: update.bin is %s\n", err ? err : ver);
  if (!err) {
    char t[40]; snprintf(t, sizeof t, "Installing %s", ver); ui::message(tft, t, "Please leave the power on");
    const uint32_t size = r.size(); static uint8_t buf[4096];
    if (!Update.begin(size)) err = "Cannot start";
    for (uint32_t at = 0; !err && at < size; at += sizeof buf) {
      uint32_t n = min((uint32_t)sizeof buf, size - at);
      if (!r.readAt(at, buf, n)) err = "Card error"; else if (Update.write(buf, n) != n) err = "Write failed";
      tft.fillRect(20, 220, (int)((uint64_t)(at + n) * 200 / size), 12, ui::BLUE);
    }
    if (err) Update.abort(); else if (!Update.end(true)) err = "File is damaged";
  }
  r.f.close();
  if (err) {
    SD.remove("/update.bad"); SD.rename("/update.bin", "/update.bad");
    ui::message(tft, "Update not installed", err); Serial.printf("firmware: not installed: %s\n", err); delay(5000); return;
  }
  SD.remove("/update.done"); SD.rename("/update.bin", "/update.done");     // so it is never installed twice
  prefs.putString("fwold", FW_VERSION);
  ui::message(tft, "Installed", "Restarting"); delay(1200); ESP.restart();
}
static void firmwarePage() {                                              // keeps the page's message up to date
  static updater::Fw was = updater::FW_IDLE; static int pct = -1; using namespace updater;
  if (page != menu::FIRMWARE) { was = FW_IDLE; return; }
  const int p = phase == DOWNLOADING ? percent / 5 * 5 : -1;
  if (fw == was && p == pct) return;
  was = fw; pct = p;
  if (fw == FW_BUSY && p >= 0) snprintf(view.note, sizeof view.note, "Downloading %d%%", p);
  else snprintf(view.note, sizeof view.note, "%s", fw == FW_BUSY ? "Checking" : fw == FW_READY ? "Downloaded. Restarting" : fw == FW_CURRENT ? "Already up to date" : fw == FW_FAILED ? fwWhy : "");
  open(menu::FIRMWARE);
  if (fw == FW_READY) { delay(1500); ESP.restart(); }
}

static void startPhoneSetup() {
  if (updater::busy()) { snprintf(view.note, sizeof view.note, "Busy. Try again in a minute."); open(menu::WIFI); view.note[0] = 0; return; }
  ui::message(tft, "One moment", "Looking for networks"); crash::net(5);
  portal::begin(unit);
  strcpy(view.apName, portal::name); strcpy(view.apPass, portal::pass);
  open(menu::PHONE);
}
static void act(menu::Action a) {
  using namespace menu;
  switch (a) {
    case CLOSE: open(CLOSED); break;
    case BACK: view.note[0] = 0; open(page == STATUS_PAGE ? CLOSED : page == FIRMWARE ? ADVANCED : page == PHONE ? WIFI : MAIN); break;
    case GO_BRIGHT: open(BRIGHT); break;
    case GO_WIFI: open(WIFI); break;
    case GO_STATUS: open(STATUS_PAGE); break;
    case GO_ADVANCED: open(ADVANCED); break;
    case FLIP: turnTo(way ^ 1); open(MAIN); break;
    case BRIGHTER: case DARKER: view.bright = constrain(view.bright + (a == BRIGHTER ? 1 : -1), 1, 5); prefs.putInt("bright", view.bright); setBacklight(); open(BRIGHT); break;
    case PHONE_SETUP: startPhoneSetup(); break;
    case CHECK_MAP:
      snprintf(view.note, sizeof view.note, !updater::ssid.length() ? "Set up Wi-Fi first" : !sdOk ? "No SD card" : updater::busy() ? "Already checking" : "Checking: watch the bottom bar");
      if (updater::ssid.length() && sdOk && !updater::busy()) checkForMap();
      open(WIFI); view.note[0] = 0; break;
    case FORGET:
      if (updater::busy()) { snprintf(view.note, sizeof view.note, "Busy. Try again in a minute."); open(WIFI); view.note[0] = 0; break; }
      updater::ssid = updater::pass = ""; prefs.putBool("wifiset", true); prefs.putString("ssid", ""); prefs.putString("wpass", ""); updater::wifiOff(); open(WIFI); break;
    case LOG: logging = !logging; prefs.putBool("log", logging); if (!logging && logFile) logFile.close(); open(ADVANCED); break;
    case MARGIN: view.margin = view.margin == 0 ? 2 : view.margin == 2 ? 5 : view.margin == 5 ? 10 : 0; prefs.putInt("margin", view.margin); open(ADVANCED); break;
    case CALIBRATE: calibrate(); break;
    case GO_FIRMWARE: view.note[0] = 0; if (!updater::busy()) updater::fw = updater::FW_IDLE; open(FIRMWARE); break;
    case CHANNEL: view.test = updater::testReleases = !view.test; prefs.putBool("test", view.test); open(FIRMWARE); break;
    case CHECK_FW:
      if (!updater::ssid.length() || !sdOk || updater::busy()) { snprintf(view.note, sizeof view.note, !sdOk ? "No SD card" : updater::busy() ? "Busy. Try again in a minute." : "Set up Wi-Fi first"); open(FIRMWARE); }
      else { crash::wifiStarting(prefs); updater::start(0, true); }
      break;
    default: break;
  }
}
static void touchScreen() {
  static uint32_t last = 0; const uint32_t now = millis();
  const bool driving = gpsNow() && gps.fix.kmh > 8;
  if (page != menu::CLOSED && (driving || now - pageSince > (page == menu::PHONE || (page == menu::FIRMWARE && updater::busy()) ? 300000u : page == menu::STATUS_PAGE ? 180000u : 45000u))) open(menu::CLOSED);
  portal::loop();
  if (portal::done()) {
    updater::ssid = portal::newSsid; updater::pass = portal::newPass;
    prefs.putBool("wifiset", true); prefs.putString("ssid", updater::ssid); prefs.putString("wpass", updater::pass); prefs.putInt("net", 0);
    open(menu::CLOSED); if (sdOk) checkForMap();
  }
  if (now - last < 15) return;
  last = now;
  float rx, ry; bool down = touch::raw(rx, ry);
  // fault finding: print whenever the panel's readings really change
  static touch::Seen was; static uint32_t told = 0; const touch::Seen& q = touch::seen;
  if (now - told > 150 && (!told || abs(q.x - was.x) > 60 || abs(q.y - was.y) > 60 || abs(q.z1 - was.z1) > 60 || q.irq != was.irq)) {
    told = now; was = q; Serial.printf("touch: %s x %d y %d z1 %d z2 %d irq %d\n", down ? "PRESSED" : "idle", q.x, q.y, q.z1, q.z2, q.irq);
  }
  TapEvent e = taps.update(down, rx, ry, now);
  if (e == TAP_NONE || driving) return;                                   // menus are locked while moving
  if (!calibrated) { if (e == TAP_SHORT) calibrate(); return; }
  int x, y; calib.apply(taps.x, taps.y, flipped(), x, y);
  if (page == menu::CLOSED) { if (e == TAP_SHORT) open(y > 285 ? menu::STATUS_PAGE : menu::MAIN); return; }
  menu::Action a = menu::hit(page, view, x, y);
  if (e == TAP_HOLD) {                                                    // hold the word "Menu" to show or hide Advanced
    if (page == menu::MAIN && a == menu::TITLE) { view.advanced = !view.advanced; prefs.putBool("adv", view.advanced); open(menu::MAIN); }
    return;
  }
  act(a);
}

static void button() {
  static uint32_t down = 0;
  bool b = digitalRead(BUTTON_PIN) == LOW;
  if (b && !down) down = millis();
  if (!b && down) {
    uint32_t held = millis() - down; down = 0;
    if (held > 1500) { if (!portal::running) checkForMap(); }                                       // long press: check for a new map
    else if (held > 40) {                                                 // short press: next orientation
      turnTo((way + 1) % 4); open(menu::CLOSED);
    }
  }
}

void setup() {
  Serial.begin(115200);
  crash::begin();
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  prefs.begin("sign"); way = prefs.getInt("way", 0) & 3;
  crash::at(crash::L_SCREEN);
  tft.init(); tft.setRotation(order[way]); loadSettings(); setBacklight(); tft.fillScreen(0);
  touch::begin();
  Serial.printf("\n%s unit %s\n", "SPEEDSIGN-FW:" FW_VERSION ":", unit);
  ui::message(tft, "Speed sign", "version " FW_VERSION); ui::label(tft, "A driver's aid only.", 230, ui::WHITE, ui::BLACK); ui::label(tft, "Obey the posted signs.", 252, ui::WHITE, ui::BLACK);
  const uint32_t splash = millis();
  Serial.printf("screen %dx%d\n", (int)tft.width(), (int)tft.height());
  crash::at(crash::L_SD);
  sdSpi.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  sdOk = SD.begin(SD_CS, sdSpi, 20000000, "/sd", 6);
  reportRestart();
  if (sdOk) installFromCard();
  crash::at(crash::L_MAP);
  if (sdOk) { readConfig(); openBestMap(); } else ui::message(tft, "NO SD CARD", "map and updates off");
  if (!sdOk) { delay(2500); tft.fillScreen(0); }
  crash::at(crash::L_GPS);
  setupGps();
  while (millis() - splash < 2500) delay(10);
  tft.fillScreen(0); redraw = true;
  if (!crash::wifiAllowed(prefs)) { Serial.println("Wi-Fi check skipped: it was running at the last restart. Hold BOOT to try it."); updater::phase = updater::FAILED; }
}

void loop() {
  static uint32_t lastUi = 0;
  const uint32_t now = millis();
  static bool checked = false;
  if (!checked && now > 10000) { checked = true; if (sdOk && crash::wifiAllowed(prefs) && updater::ssid.length() && !portal::running) checkForMap(); }   // let everything settle first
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
  if (updater::phase == updater::READY && !updater::busy() && !updater::doingFw) { crash::at(crash::L_SWAP); swapMap(); }
  button();
  touchScreen(); firmwarePage();
  static bool settled = false;
  if (!settled && now > 20000) { settled = true; if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) Serial.println("firmware: running well, keeping it"); }
  static uint32_t lastLight = 0; if (now - lastLight > 250) { lastLight = now; setBacklight(); }

  crash::at(crash::L_IDLE);
  if (page != menu::CLOSED) { delay(2); return; }
  if (now - lastUi < 100 && !redraw) { delay(2); return; }
  crash::at(crash::L_DRAW);
  lastUi = now;
  Sign s = matcher.sign();
  if (!have && !mapf.ok) s.state = S_NOMAP;
  if (redraw || !s.same(shown)) { ui::sign(tft, s); shown = s; }
  static int lastV = -2, lastOver = -1; int v = have ? (int)(gps.fix.kmh + .5f) : -1, lim = s.state == S_OK ? s.limit : 0;
  if (redraw || v != lastV || lim != lastOver) { ui::speed(tft, have, gps.fix.kmh, lim, view.margin); lastV = v; lastOver = lim; }
  static uint16_t lastCorner = 1; uint16_t c = s.school ? ((now / 500) & 1 ? ui::AMBER : ui::BLACK) : 0;
  if (s.school && (redraw || c != lastCorner)) { ui::corners(tft, c); lastCorner = c; }
  // off once we are really moving, or once the access point has gone
  static uint32_t fastSince = 0;
  if (have && gps.fix.kmh > 15) { if (!fastSince) fastSince = now; } else fastSince = 0;
  if (!updater::busy() && fastSince && now - fastSince > 5000) updater::wifiOff();

  static ui::Bar lastBar; ui::Bar b;
  b.data = gps.lastOk && now - gps.lastOk < 3000; b.fix = have; b.sats = gps.sats; b.metres = gps.metres(now);
  b.wifi = updater::linked() ? ui::WIFI_YES : updater::phase == updater::CONNECTING ? ui::WIFI_JOINING : ui::WIFI_NO;
  b.map = updater::phase == updater::DOWNLOADING && !updater::doingFw ? ui::MAP_LOADING : !mapf.ok ? ui::MAP_NONE : s.calUnknown || updater::phase == updater::FAILED ? ui::MAP_WARN
        : mapMonths() >= 6 ? ui::MAP_OLD : updater::phase == updater::DONE ? ui::MAP_CURRENT : ui::MAP_LOADED;
  b.percent = b.map == ui::MAP_LOADING ? updater::percent : b.map == ui::MAP_OLD ? mapMonths() : 0;
  if (redraw || !(b == lastBar)) { ui::bar(tft, b); lastBar = b; }
  static uint32_t lastBad = 0; if (mapf.badReads != lastBad) { lastBad = mapf.badReads; Serial.printf("card misread, %lu so far\n", (unsigned long)lastBad); }
  redraw = false;
}
