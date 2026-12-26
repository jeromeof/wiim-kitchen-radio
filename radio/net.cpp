#include "net.h"
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <set>
#include "config.h"
#include "state.h"
#include "webadmin.h"
#include "wiimlogic.h"

State state;
static QueueHandle_t commands;
static Preferences prefs;
static NetworkClientSecure tls;
static HTTPClient http;

void send(CommandType type, int value, const char *text) {
  Command c{type, value, {0}};
  strlcpy(c.text, text, sizeof(c.text));
  xQueueSend(commands, &c, 0);
}

static void say(const String &message) {
  std::lock_guard<std::mutex> g(state.lock);
  state.message = message;
  state.version++;
  Serial.println("net: " + message);
}

// One request to a WiiM. The connection is kept open between calls to the same address.
static bool request(const String &ip, const String &command, String &body, int timeout = 4000) {
  static String connectedTo;
  if (ip != connectedTo) { http.end(); tls.stop(); connectedTo = ip; }
  for (int attempt = 0; attempt < 2; attempt++) {  // the WiiM drops idle connections
    if (!http.begin(tls, "https://" + ip + "/httpapi.asp?command=" + command)) return false;
    http.setReuse(true);
    http.setConnectTimeout(timeout);
    http.setTimeout(timeout);
    int code = http.GET();
    if (code == 200) { body = http.getString(); http.end(); return true; }
    http.end();
    tls.stop();
  }
  return false;
}

static bool requestJson(const String &ip, const String &command, JsonDocument &doc, int timeout = 4000) {
  String body;
  return request(ip, command, body, timeout) && !deserializeJson(doc, body);
}

// getStatusEx -> device; false if it is not a WiiM or it is a grouped follower speaker
static bool identify(const String &ip, Device &d) {
  JsonDocument doc;
  if (!requestJson(ip, "getStatusEx", doc, 3000) || !doc["uuid"].is<const char *>()) return false;
  if (doc["group"].as<String>() == "1") return false;
  d = {doc["DeviceName"].as<String>(), ip, doc["uuid"].as<String>(), doc["project"].as<String>(), false};
  return true;
}

static void findAddresses(std::set<String> &ips) {
  // SSDP: some WiiMs answer only this
  WiFiUDP udp;
  udp.begin(0);
  const char *query = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\n"
                      "MX: 2\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
  for (int i = 0; i < 2; i++) {
    udp.beginPacket(IPAddress(239, 255, 255, 250), 1900);
    udp.print(query);
    udp.endPacket();
    delay(100);
  }
  for (uint32_t start = millis(); millis() - start < 2500; delay(10))
    while (udp.parsePacket() > 0) { ips.insert(udp.remoteIP().toString()); udp.clear(); }
  udp.stop();
  // mDNS: and some answer only this
  int n = MDNS.queryService("linkplay", "tcp");
  for (int i = 0; i < n; i++) ips.insert(MDNS.address(i).toString());
}

static void selectDevice(const Device &d) {
  prefs.putString("ip", d.ip);
  prefs.putString("uuid", d.uuid);
  prefs.putString("name", d.name);
  prefs.putString("model", d.model);
  std::lock_guard<std::mutex> g(state.lock);
  state.device = d;
  state.online = false;
  state.playing = false;
  state.title = state.artist = state.album = state.artUrl = state.source = "";
  state.presets.clear();
  state.length = 0;
  state.version++;
}

static void scan() {
  { std::lock_guard<std::mutex> g(state.lock); state.searching = true; state.version++; }
  say("Looking for WiiMs");
  std::set<String> ips;
  findAddresses(ips);
  std::vector<Device> found;
  for (const String &ip : ips) {
    Device d;
    if (!identify(ip, d)) continue;
    JsonDocument doc;
    if (requestJson(ip, "getPlayerStatus", doc)) d.playing = doc["status"] == "play";
    found.push_back(d);
  }
  std::sort(found.begin(), found.end(), [](const Device &a, const Device &b) { return a.name < b.name; });
  Device current;
  {
    std::lock_guard<std::mutex> g(state.lock);
    state.devices = found;
    state.searching = false;
    state.version++;
    current = state.device;
  }
  say("Found " + String(found.size()) + " WiiMs");
  if (found.empty()) return;
  for (const Device &d : found)
    if (d.uuid == current.uuid) {  // same WiiM, maybe at a new address
      if (d.ip != current.ip) selectDevice(d);
      return;
    }
  if (current.uuid.isEmpty()) {  // first run: prefer one that is playing
    for (const Device &d : found)
      if (d.playing) return selectDevice(d);
    selectDevice(found[0]);
  }
}

static void readPresets(const String &ip) {
  JsonDocument doc;
  if (!requestJson(ip, "getPresetInfo", doc)) return;
  std::vector<Preset> out;
  for (JsonObject item : doc["preset_list"].as<JsonArray>()) {
    int number = item["number"].as<String>().toInt();
    String name = cleanField(item["name"] | "").c_str();
    if (number > 0) out.push_back({number, name.length() ? name : "Preset " + String(number)});
  }
  std::lock_guard<std::mutex> g(state.lock);
  state.presets = out;
  state.version++;
}

static bool poll() {
  static String lastTitle, meta_title, meta_artist, meta_art, meta_album;
  String ip;
  { std::lock_guard<std::mutex> g(state.lock); ip = state.device.ip; }
  if (ip.isEmpty()) return false;
  JsonDocument status;
  if (!requestJson(ip, "getPlayerStatus", status)) return false;
  String key = ip + (status["Title"] | "");
  if (key != lastTitle) {
    lastTitle = key;
    meta_title = meta_artist = meta_art = meta_album = "";
    JsonDocument meta;
    if (requestJson(ip, "getMetaInfo", meta)) {
      meta_title = cleanField(meta["metaData"]["title"] | "").c_str();
      meta_artist = cleanField(meta["metaData"]["artist"] | "").c_str();
      meta_album = cleanField(meta["metaData"]["album"] | "").c_str();
      meta_art = cleanField(meta["metaData"]["albumArtURI"] | "").c_str();
    }
  }
  int mode = status["mode"].as<String>().toInt();
  std::lock_guard<std::mutex> g(state.lock);
  state.playing = status["status"] == "play";
  state.title = meta_title.length() && meta_title.indexOf("://") < 0 ? meta_title : String(unhexField(status["Title"] | "").c_str());
  if (state.title.indexOf("://") >= 0) state.title = "";
  state.artist = meta_artist.length() ? meta_artist : String(unhexField(status["Artist"] | "").c_str());
  state.album = meta_album;
  state.artUrl = state.testArt.length() ? state.testArt : meta_art.startsWith("http") ? meta_art : "";
  state.input = mode == 40 ? "line-in" : mode == 41 ? "bluetooth" : mode == 43 ? "optical" : mode == 49 ? "HDMI"
              : mode == 51 ? "udisk" : mode == 54 ? "phono" : "wifi";
  state.source = mode == 1 ? "AirPlay" : mode == 2 ? "DLNA" : mode == 31 ? "Spotify" : mode == 32 ? "TIDAL"
               : mode == 40 ? "Line In" : mode == 41 ? "Bluetooth" : mode == 43 ? "Optical" : mode == 49 ? "HDMI"
               : mode == 51 ? "USB" : mode == 54 ? "Phono" : "";
  if (millis() - state.volumeSetAt > 2500) state.volume = status["vol"].as<String>().toInt();
  state.position = status["curpos"].as<String>().toInt();
  state.length = status["totlen"].as<String>().toInt();
  state.positionAt = millis();
  if (state.testArt.length()) {  // a stand-in track on this screen only, for checking the layout
    state.playing = true;
    state.input = "wifi";
    state.title = "A Fairly Long Example Track Title";
    state.artist = "Example Artist";
    state.album = "Example Album";
    state.length = 240000;
    state.position = 90000;
  }
  state.online = true;
  state.version++;
  return true;
}

// ---- phone setup: an access point with a one-page form

static WebServer web(80);
static DNSServer dns;

static String escaped(String s) {
  s.replace("&", "&amp;");
  s.replace("\"", "&quot;");
  s.replace("<", "&lt;");
  return s;
}

// Up to six networks are remembered, the most recently added first
struct Saved { String ssid, pass; };

static std::vector<Saved> networks() {
  std::vector<Saved> out;
  JsonDocument doc;
  if (!deserializeJson(doc, prefs.getString("nets")))
    for (JsonObject o : doc.as<JsonArray>()) out.push_back({o["s"] | "", o["p"] | ""});
  // one saved before there was a list
  if (out.empty() && prefs.getString("ssid").length()) out.push_back({prefs.getString("ssid"), prefs.getString("pass")});
  return out;
}

static void keep(const std::vector<Saved> &list) {
  JsonDocument doc;
  JsonArray a = doc.to<JsonArray>();
  for (auto &w : list) {
    JsonObject o = a.add<JsonObject>();
    o["s"] = w.ssid;
    o["p"] = w.pass;
  }
  String text;
  serializeJson(doc, text);
  prefs.putString("nets", text);
  prefs.remove("ssid");
  prefs.remove("pass");
}

void netForgetWifi(const String &ssid) {
  auto list = networks();
  for (size_t i = 0; i < list.size(); i++)
    if (list[i].ssid == ssid) { list.erase(list.begin() + i); break; }
  keep(list);
}

void netAddWifi(const String &ssid, const String &password) {
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) return;
  netForgetWifi(ssid);
  auto list = networks();
  list.insert(list.begin(), {ssid, password});
  if (list.size() > 6) list.resize(6);
  keep(list);
}

std::vector<String> netWifiNames() {
  std::vector<String> out;
  for (auto &w : networks()) out.push_back(w.ssid);
  return out;
}

void netSetWifi(const char *ssid, const char *password) {
  netAddWifi(ssid, password);
  Serial.println("net: Wi-Fi saved, restarting");
  delay(300);
  ESP.restart();
}

static void portal() {
  WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks();
  String options;
  for (int i = 0; i < n; i++) options += "<option value=\"" + escaped(WiFi.SSID(i)) + "\">";
  String pass = String(10000000 + esp_random() % 90000000);
  WiFi.softAP("Radio-Setup", pass.c_str());
  dns.start(53, "*", WiFi.softAPIP());
  String page = "<!doctype html><meta name=viewport content='width=device-width'><title>Radio setup</title>"
                "<style>body{font:18px sans-serif;margin:24px}input,button{font:inherit;width:100%;padding:8px;margin:6px 0 16px;box-sizing:border-box}</style>"
                "<h2>Kitchen radio setup</h2><form method=post action=/save>Wi-Fi network<input name=ssid list=n required>"
                "<datalist id=n>" + options + "</datalist>Password<input name=pass type=password>"
                "Time zone<input name=tz value=\"" + escaped(prefs.getString("tz", DEFAULT_TZ)) + "\"><button>Save</button></form>";
  web.on("/save", HTTP_POST, [] {
    prefs.putString("tz", web.arg("tz"));
    web.send(200, "text/html", "<p>Saved. The radio is restarting.</p>");
    delay(500);
    netSetWifi(web.arg("ssid").c_str(), web.arg("pass").c_str());
  });
  web.onNotFound([page] { web.send(200, "text/html", page); });
  web.begin();
  {
    std::lock_guard<std::mutex> g(state.lock);
    state.portal = true;
    state.portalName = "Radio-Setup";
    state.portalPass = pass;
    state.version++;
  }
  uint32_t started = millis();
  for (;;) {
    dns.processNextRequest();
    web.handleClient();
    Command c;
    if (xQueueReceive(commands, &c, 0) && c.type == CMD_PORTAL) ESP.restart();  // cancel
    // if Wi-Fi was only down for a while, try it again
    if (!networks().empty() && millis() - started > 180000 && !WiFi.softAPgetStationNum()) ESP.restart();
    delay(5);
  }
}

static void task(void *) {
  std::vector<Saved> known = networks();
  if (known.empty()) portal();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("kitchen-radio");
  if (known.size() > 1) {  // the strongest of those in range first, then any that hide their names
    say("Looking for Wi-Fi");
    int n = WiFi.scanNetworks();
    std::vector<std::pair<int, size_t>> order;
    for (size_t k = 0; k < known.size(); k++) {
      int best = -1000;
      for (int i = 0; i < n; i++)
        if (WiFi.SSID(i) == known[k].ssid) best = max(best, (int)WiFi.RSSI(i));
      order.push_back({-best, k});
    }
    std::sort(order.begin(), order.end());
    std::vector<Saved> sorted;
    for (auto &o : order) sorted.push_back(known[o.second]);
    known = sorted;
    WiFi.scanDelete();
  }
  uint32_t each = known.size() > 1 ? 15000 : 45000;
  for (auto &w : known) {
    say("Joining " + w.ssid);
    if (known.size() > 1) WiFi.disconnect();
    WiFi.begin(w.ssid.c_str(), w.pass.c_str());
    for (uint32_t start = millis(); WiFi.status() != WL_CONNECTED && millis() - start < each; delay(200)) {
      Command c;
      if (xQueueReceive(commands, &c, 0) && c.type == CMD_PORTAL) portal();
    }
    if (WiFi.status() == WL_CONNECTED) break;
  }
  if (WiFi.status() != WL_CONNECTED) { say("No known Wi-Fi here"); portal(); }
  WiFi.setAutoReconnect(true);
  { std::lock_guard<std::mutex> g(state.lock); state.wifi = true; }
  configTzTime(prefs.getString("tz", DEFAULT_TZ).c_str(), "pool.ntp.org", "time.google.com");
  MDNS.begin("kitchen-radio");
  tls.setInsecure();  // the WiiM uses a self-signed certificate
  webadminBegin();
  scan();

  uint32_t lastPoll = 0, lastPresets = 0, lastScan = millis();
  String presetsFor;
  int failures = 0;
  for (;;) {
    webadminHandle();
    Command c;
    String body, ip;
    if (xQueueReceive(commands, &c, pdMS_TO_TICKS(50))) {
      // only the newest of a run of volume changes matters
      Command next;
      while (c.type == CMD_VOLUME && xQueuePeek(commands, &next, 0) && next.type == CMD_VOLUME) xQueueReceive(commands, &c, 0);
      { std::lock_guard<std::mutex> g(state.lock); ip = state.device.ip; }
      String command;
      switch (c.type) {
        case CMD_TOGGLE: command = "setPlayerCmd:onepause"; break;
        case CMD_NEXT: command = "setPlayerCmd:next"; break;
        case CMD_PREV: command = "setPlayerCmd:prev"; break;
        case CMD_VOLUME: command = "setPlayerCmd:vol:" + String(c.value); break;
        case CMD_PLAYURL: {
          std::lock_guard<std::mutex> g(state.lock);
          command = "setPlayerCmd:play:" + state.playUrl;
          break;
        }
        case CMD_PRESET: command = "MCUKeyShortClick:" + String(c.value); break;
        case CMD_INPUT: command = "setPlayerCmd:switchmode:" + String(c.text); break;
        case CMD_SELECT: {
          Device d;
          bool known = false;
          {
            std::lock_guard<std::mutex> g(state.lock);
            for (auto &x : state.devices)
              if (x.uuid == c.text) { d = x; known = true; }
          }
          if (known) { selectDevice(d); failures = 0; lastPoll = 0; }
          break;
        }
        case CMD_SCAN: scan(); lastScan = millis(); break;
        case CMD_PORTAL: webadminStop(); http.end(); tls.stop(); MDNS.end(); WiFi.disconnect(); portal(); break;
      }
      if (command.length()) {
        if (!request(ip, command, body)) say("Command failed");
        if (c.type != CMD_VOLUME) lastPoll = millis() - 700;  // refresh soon
        continue;
      }
    }
    if (WiFi.status() != WL_CONNECTED) continue;
    if (millis() - lastPoll < 1000) continue;
    lastPoll = millis();
    if (poll()) {
      failures = 0;
      Device d;
      { std::lock_guard<std::mutex> g(state.lock); d = state.device; }
      if (presetsFor != d.uuid || millis() - lastPresets > 300000) {
        presetsFor = d.uuid;
        lastPresets = millis();
        readPresets(d.ip);
      }
    } else {
      failures++;
      if (failures >= 3) { std::lock_guard<std::mutex> g(state.lock); state.online = false; state.version++; }
      if (failures >= 3 && millis() - lastScan > 30000) { scan(); lastScan = millis(); failures = 0; }
    }
  }
}

void netBegin() {
  commands = xQueueCreate(16, sizeof(Command));
  prefs.begin("radio");
  state.device = {prefs.getString("name"), prefs.getString("ip"), prefs.getString("uuid"), prefs.getString("model"), false};
  xTaskCreatePinnedToCore(task, "net", 12288, nullptr, 1, nullptr, 0);
}
