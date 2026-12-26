#include "radiometa.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <freertos/idf_additions.h>
#include "player.h"
#include "stations.h"

static bool fetch(const String &url, JsonDocument &doc) {
  NetworkClientSecure secure;
  secure.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  http.setConnectTimeout(6000);
  if (!http.begin(secure, url)) return false;
  bool ok = http.GET() == 200 && !deserializeJson(doc, http.getString());
  http.end();
  return ok;
}

// Covers are public pictures, and plain HTTP spares the memory that decrypting them needs
static String plain(String url) {
  url.replace("https://", "http://");
  return url;
}

static void look(int number) {
  String url = station(number).url;
  JsonDocument doc;
  if (url.indexOf("radioparadise.com/") >= 0) {
    int channel = url.indexOf("/mellow") >= 0 ? 1 : url.indexOf("/rock") >= 0 ? 2 : url.indexOf("/global") >= 0 ? 3 : 0;
    if (!fetch("https://api.radioparadise.com/api/now_playing?chan=" + String(channel), doc)) return;
    String artist = doc["artist"] | "", title = doc["title"] | "";
    if (title.length()) playerSetSong(number, artist + " - " + title, plain(doc["cover"] | ""));
  } else if (url.indexOf("/live/ww/") >= 0) {  // the BBC: its service's name is in the address
    int from = url.indexOf("/live/ww/") + 9;
    String service = url.substring(from, url.indexOf('/', from));
    if (!fetch("https://rms.api.bbc.co.uk/v2/services/" + service + "/segments/latest?experience=domestic&offset=0&limit=1", doc)) return;
    JsonObject song = doc["data"][0];
    String label = song["offset"]["label"] | "";
    label.toLowerCase();
    bool current = song["offset"]["now_playing"] | false;
    if (!current && !label.startsWith("less than") && !label.startsWith("1 minute") && !label.startsWith("2 minute")) return;
    String artist = song["titles"]["primary"] | "", title = song["titles"]["secondary"] | "", art = song["image_url"] | "";
    art.replace("{recipe}", "400x400");
    if (art.indexOf("p0bqcdzf") >= 0) art = "";  // their grey square for "no cover"
    if (title.length()) playerSetSong(number, artist + " - " + title, plain(art));
  }
}

static void task(void *) {
  int playing = -1;
  uint32_t asked = 0;
  for (;;) {
    delay(1000);
    Playing own = playerState();
    if (!own.active || own.station < 0 || WiFi.status() != WL_CONNECTED) { playing = -1; continue; }
    if (own.station != playing) playing = own.station, asked = 0;
    if (asked && millis() - asked < 20000) continue;
    asked = millis() | 1;
    look(playing);
  }
}

void radioMetaBegin() { xTaskCreatePinnedToCoreWithCaps(task, "radiometa", 10240, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM); }
