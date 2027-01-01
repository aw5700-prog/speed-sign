// Wi-Fi setup from a phone: the sign makes its own network and serves one page. No app needed.
#pragma once
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_system.h>

namespace portal {
static WebServer web(80);
static DNSServer dns;
static bool running = false, saved = false, routes = false;
static uint32_t savedAt = 0;
static String newSsid, newPass, options;
static char name[20], pass[12];

static String safe(const String& s) {                                     // network names are other people's text
  String o;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else if (c == '\'') o += "&#39;"; else o += c;
  }
  return o;
}
static const char HEAD[] = "<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Speed sign</title><style>"
  "body{font:20px sans-serif;max-width:480px;margin:auto;padding:20px;background:#111;color:#fff}label{display:block;margin:20px 0 6px}"
  "select,input,button{width:100%;box-sizing:border-box;font-size:20px;padding:14px;border-radius:8px;border:1px solid #888}button{margin-top:26px;background:#3d9bff;color:#000;font-weight:bold}</style></head><body>";
static void page(const char* error = "") {
  String h = HEAD;
  h += "<h2>Speed sign Wi-Fi</h2><p>Choose your home Wi-Fi so the sign can keep its map up to date.</p><p style='color:#fa0'>"; h += error;
  h += "</p><form method=post action=/save><label>Network</label><select name=s>"; h += options;
  h += "<option value=''>Other (type it below)</option></select><label>Other network name</label><input name=o maxlength=32 autocapitalize=off autocorrect=off>"
       "<label>Wi-Fi password</label><input name=p maxlength=63 autocapitalize=off autocorrect=off autocomplete=off><button>Save</button></form></body></html>";
  web.sendHeader("Cache-Control", "no-store"); web.send(200, "text/html", h);
}
static void begin(const char* unit) {
  snprintf(name, sizeof name, "SpeedSign-%s", unit);
  snprintf(pass, sizeof pass, "%08lu", (unsigned long)(esp_random() % 100000000));   // a fresh one each time
  saved = false; options = "";
  WiFi.disconnect(); WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n && i < 20; i++) {
    String s = WiFi.SSID(i); bool seen = !s.length();
    for (int k = 0; k < i && !seen; k++) seen = WiFi.SSID(k) == s;
    if (!seen) options += "<option value=\"" + safe(s) + "\">" + safe(s) + "</option>";
  }
  WiFi.scanDelete();
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.softAP(name, pass);
  delay(200);
  dns.start(53, "*", WiFi.softAPIP());
  if (!routes) {
    routes = true;
    web.on("/", HTTP_GET, [] { page(); });
    web.on("/save", HTTP_POST, [] {
      String s = web.arg("s").length() ? web.arg("s") : web.arg("o"), p = web.arg("p");
      if (!s.length() || s.length() > 32) { page("Please choose or type a network name."); return; }
      if (p.length() && (p.length() < 8 || p.length() > 63)) { page("Wi-Fi passwords have at least 8 characters. Please check it."); return; }
      newSsid = s; newPass = p;
      String h = HEAD; h += "<h2>Saved</h2><p>The sign is now joining <b>" + safe(s) + "</b>. Watch the bottom of its screen: the Wi-Fi symbol turns blue when it has connected.</p><p>You can close this page.</p></body></html>";
      web.send(200, "text/html", h); saved = true; savedAt = millis();
    });
    web.onNotFound([] { web.sendHeader("Location", "http://192.168.4.1/"); web.send(302, "text/plain", ""); });   // makes phones open the page by themselves
  }
  web.begin(); running = true;
}
static void end() { if (!running) return; web.stop(); dns.stop(); WiFi.softAPdisconnect(true); WiFi.mode(WIFI_OFF); running = false; }
static void loop() { if (running) { dns.processNextRequest(); web.handleClient(); } }
static bool done() { return running && saved && millis() - savedAt > 1500; }   // give the phone time to show "Saved"
}  // namespace portal
