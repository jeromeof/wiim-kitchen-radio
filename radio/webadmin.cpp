#include "webadmin.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <WebServer.h>
#include <mbedtls/base64.h>
#include "net.h"
#include "player.h"
#include "stations.h"
#include "voice.h"
#include "webpage.h"

static WebServer web(80);
static bool running;

// Changes must come from our own page: another web site can't add this header without being refused
static bool allowed() {
  if (web.header("X-Radio") == "1") return true;
  web.send(403, "text/plain", "no");
  return false;
}

static void saved(bool ok) { web.send(ok ? 200 : 400, "text/plain", ok ? "ok" : "not accepted"); }

// Keep the playing station highlighted wherever it has moved to; stop it if it was removed
template <typename F> static void change(F edit) {
  Playing own = playerState();
  String url = own.active && own.station >= 0 ? station(own.station).url : String("");
  edit();
  if (url.isEmpty()) return;
  int now = stationFind(url);
  if (now < 0) playerStop();
  else playerRemap(now);
}

static void routes() {
  static const char *headers[] = {"X-Radio"};
  web.collectHeaders(headers, 1);
  web.on("/", HTTP_GET, [] { web.send(200, "text/html; charset=utf-8", PAGE_HTML); });
  web.on("/stations", HTTP_GET, [] { web.send(200, "application/json", stationsJson()); });
  web.on("/stations", HTTP_POST, [] {
    if (!allowed()) return;
    bool ok = false;
    change([&] { ok = stationsSave(web.arg("plain")); });
    saved(ok);
  });
  web.on("/reset", HTTP_POST, [] {
    if (!allowed()) return;
    change([] { stationsReset(); });
    saved(true);
  });
  web.on("/logo", HTTP_GET, [] {  // raw pixels, which the page draws
    const lv_image_dsc_t *d = stationLogo(web.arg("l"));
    if (!d) return web.send(404, "text/plain", "none");
    web.send_P(200, "application/octet-stream", (const char *)d->data, d->data_size);
  });
  web.on("/logo", HTTP_POST, [] {
    if (!allowed()) return;
    String text = web.arg("plain");
    size_t length = 0, room = LOGO * LOGO * 2;
    uint8_t *pixels = (uint8_t *)ps_malloc(room);
    bool ok = pixels && !mbedtls_base64_decode(pixels, room, &length, (const unsigned char *)text.c_str(), text.length()) &&
              logoSave(web.arg("id"), pixels, length);
    free(pixels);
    saved(ok);
  });
  web.on("/wifi", HTTP_GET, [] {  // names only: passwords are never sent back
    JsonDocument doc;
    JsonArray a = doc.to<JsonArray>();
    for (auto &name : netWifiNames()) a.add(name);
    String out;
    serializeJson(doc, out);
    web.send(200, "application/json", out);
  });
  web.on("/wifi/add", HTTP_POST, [] {
    if (!allowed()) return;
    netAddWifi(web.arg("ssid"), web.arg("pass"));
    saved(web.arg("ssid").length() > 0);
  });
  web.on("/wifi/forget", HTTP_POST, [] {
    if (!allowed()) return;
    netForgetWifi(web.arg("ssid"));
    saved(true);
  });
  web.on("/voice", HTTP_GET, [] {  // says whether there is a key, never what it is
    JsonDocument doc;
    doc["key"] = voiceHasKey();
    doc["city"] = voiceCity();
    doc["speech"] = voiceSpeech();
    String out;
    serializeJson(doc, out);
    web.send(200, "application/json", out);
  });
  web.on("/voice", HTTP_POST, [] {
    if (!allowed()) return;
    String key = web.arg("key"), city = web.arg("city");
    key.trim();
    city.trim();
    if (key.length() && key.length() < 200) voiceSetKey(key);
    if (city.length() && city.length() < 60) voiceSetCity(city);
    voiceSetSpeech(web.arg("speech"));
    saved(true);
  });
  web.onNotFound([] { web.send(404, "text/plain", "not found"); });
}

void webadminBegin() {
  static bool once = (routes(), true);
  (void)once;
  web.begin();
  running = true;
}
void webadminHandle() {
  if (running) web.handleClient();
}
void webadminStop() {
  web.stop();
  running = false;
}
