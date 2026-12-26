#include "stations.h"
#include "settings.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <map>
#include <mutex>
#include <set>
#include <vector>
#include "stations_builtin.h"

static const size_t BYTES = LOGO * LOGO * 2;
static std::mutex lock;
static std::vector<Station> list;
static std::map<String, lv_image_dsc_t *> uploaded;  // never freed: the screen may be showing one
static volatile uint32_t version = 1;

static bool plainId(const String &id) {
  if (id.length() < 1 || id.length() > 12) return false;
  for (char c : id)
    if (!isalnum((unsigned char)c)) return false;
  return true;
}
static String path(const String &id) { return "/logo/" + id + ".bin"; }

static void loadLogo(const String &logo) {
  if (!logo.startsWith("f:") || !plainId(logo.substring(2)) || uploaded.count(logo)) return;
  File f = LittleFS.open(path(logo.substring(2)), "r");
  if (!f || f.size() != BYTES) return;
  uint8_t *pixels = (uint8_t *)ps_malloc(BYTES);
  lv_image_dsc_t *d = (lv_image_dsc_t *)ps_calloc(1, sizeof(lv_image_dsc_t));
  if (!pixels || !d || f.read(pixels, BYTES) != BYTES) { free(pixels); free(d); return; }
  d->header.magic = LV_IMAGE_HEADER_MAGIC;
  d->header.cf = LV_COLOR_FORMAT_RGB565;
  d->header.w = d->header.h = LOGO;
  d->header.stride = LOGO * 2;
  d->data_size = BYTES;
  d->data = pixels;
  uploaded[logo] = d;
}

const lv_image_dsc_t *stationLogo(const String &logo) {
  if (logo.startsWith("b:")) {
    for (auto &l : LOGOS)
      if (l.number == logo.substring(2).toInt()) return l.image;
    return nullptr;
  }
  std::lock_guard<std::mutex> g(lock);
  auto found = uploaded.find(logo);
  return found == uploaded.end() ? nullptr : found->second;
}

static bool parse(const String &json, std::vector<Station> &out) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonArray>()) return false;
  for (JsonObject o : doc.as<JsonArray>()) {
    Station s{o["n"] | "", o["u"] | "", o["l"] | ""};
    s.name.trim();
    s.url.trim();
    if (s.name.isEmpty() || !(s.url.startsWith("http://") || s.url.startsWith("https://"))) return false;
    if (s.name.length() > 40 || s.url.length() > 300 || out.size() >= MAX_STATIONS) return false;
    out.push_back(s);
  }
  return !out.empty();
}

static void builtins() {
  list.clear();
  for (auto &b : BUILTIN) list.push_back({b.name, b.url, "b:" + String(b.logo)});
}

void stationsBegin() {
  if (!LittleFS.begin(true)) Serial.println("stations: no storage, using the built-in list");
  LittleFS.mkdir("/logo");
  File f = LittleFS.open("/stations.json", "r");
  std::vector<Station> saved;
  std::lock_guard<std::mutex> g(lock);
  if (f && parse(f.readString(), saved)) list = saved;
  else builtins();
  for (auto &s : list) loadLogo(s.logo);
}

int stationCount() {
  std::lock_guard<std::mutex> g(lock);
  return list.size();
}
Station station(int i) {
  std::lock_guard<std::mutex> g(lock);
  return i >= 0 && i < (int)list.size() ? list[i] : Station{};
}
int stationFind(const String &url) {
  std::lock_guard<std::mutex> g(lock);
  for (size_t i = 0; i < list.size(); i++)
    if (list[i].url == url) return i;
  return -1;
}
uint32_t stationsVersion() { return version; }

String stationsJson() {
  JsonDocument doc;
  JsonArray a = doc.to<JsonArray>();
  std::lock_guard<std::mutex> g(lock);
  for (auto &s : list) {
    JsonObject o = a.add<JsonObject>();
    o["n"] = s.name;
    o["u"] = s.url;
    o["l"] = s.logo;
  }
  String out;
  serializeJson(doc, out);
  return out;
}

// Uploaded pictures that no station uses any more
static void tidy() {
  std::set<String> used;
  for (auto &s : list)
    if (s.logo.startsWith("f:")) used.insert(s.logo.substring(2) + ".bin");
  std::vector<String> spare;
  File folder = LittleFS.open("/logo");
  for (File f = folder.openNextFile(); f; f = folder.openNextFile())
    if (!used.count(f.name())) spare.push_back(f.name());
  for (auto &name : spare) LittleFS.remove("/logo/" + name);
}

bool stationsSave(const String &json) {
  std::vector<Station> next;
  if (!parse(json, next)) return false;
  File f = LittleFS.open("/stations.json", "w");
  if (!f || f.print(json) != json.length()) return false;
  f.close();
  std::lock_guard<std::mutex> g(lock);
  list = next;
  for (auto &s : list) loadLogo(s.logo);
  tidy();
  version++;
  return true;
}

void stationsReset() {
  LittleFS.remove("/stations.json");
  std::lock_guard<std::mutex> g(lock);
  builtins();
  tidy();
  version++;
}

bool logoSave(const String &id, const uint8_t *pixels, size_t length) {
  if (!plainId(id) || length != BYTES) return false;
  File f = LittleFS.open(path(id), "w");
  return f && f.write(pixels, length) == length;
}

String streamUrl(const String &url, bool otherSpeaker) {
  if (!options.high || url.indexOf("//stream.radioparadise.com/") < 0) return url;
  int slash = url.lastIndexOf('/'), dash = url.lastIndexOf('-');
  if (dash < slash) return url;
  String channel = url.substring(slash + 1, dash);  // mp3 is the main mix
  return url.substring(0, slash + 1) + channel + (otherSpeaker ? "-320" : "-192");
}
