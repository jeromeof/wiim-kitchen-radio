#include <freertos/idf_additions.h>
#include "cast.h"
#include <HTTPClient.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <ArduinoJson.h>
#include <mutex>
#include <set>
#include "state.h"

enum Job { SEARCH, PLAY, STOP, VOLUME, QUEUE, SKIP, TOGGLE, END };
struct Request { Job job; Speaker speaker; String url, title; int step = 0; std::vector<Song> songs; };

static QueueHandle_t requests;  // of Request pointers
static std::mutex lock;
static std::vector<Speaker> dlna;
static String message;
static int level = -1;
static String levelOf;  // the speaker it belongs to
static Speaker chosen;
static Playing queued;  // guarded by lock; count 0 when nothing is queued
// used by the task only
static Speaker on;
static std::vector<Song> songs;
static uint32_t startedAt;
static bool heard;

static void ask(Request *r) {
  if (xQueueSend(requests, &r, 0) != pdTRUE) delete r;
}
void castChoose(const Speaker &s) {
  std::lock_guard<std::mutex> g(lock);
  chosen = s;
}
Speaker castChosen() {
  std::lock_guard<std::mutex> g(lock);
  return chosen;
}
void castQueue(const Speaker &s, const std::vector<Song> &list, int start) { ask(new Request{QUEUE, s, "", "", start, list}); }
void castQueueSkip(int step) { ask(new Request{SKIP, {}, "", "", step}); }
void castQueueToggle() { ask(new Request{TOGGLE}); }
void castQueueEnd() { ask(new Request{END}); }
bool castQueueState(Playing &now) {
  std::lock_guard<std::mutex> g(lock);
  if (!queued.count) return false;
  now = queued;
  now.volume = max(0, level);
  return true;
}
void castSearch() { ask(new Request{SEARCH}); }
void castPlay(const Speaker &s, const String &url, const String &title) { ask(new Request{PLAY, s, url, title}); }
void castStop(const Speaker &s) { ask(new Request{STOP, s}); }
void castVolume(const Speaker &s, int step) { ask(new Request{VOLUME, s, "", "", step}); }
int castLevel() { return level; }
String castMessage() {
  std::lock_guard<std::mutex> g(lock);
  return message;
}

std::vector<Speaker> castSpeakers() {
  std::vector<Speaker> out;
  std::set<String> wiims;
  {
    std::lock_guard<std::mutex> g(state.lock);
    for (auto &d : state.devices) {
      out.push_back({d.name, d.ip, "", "", true});
      wiims.insert(d.ip);
    }
  }
  std::lock_guard<std::mutex> g(lock);
  for (auto &s : dlna)
    if (!wiims.count(s.ip)) out.push_back(s);
  return out;
}

// The text between <tag> and </tag>, starting the search at `from`
static String element(const String &xml, const char *tag, int from = 0) {
  String open = String("<") + tag + ">";
  int a = xml.indexOf(open, from);
  if (a < 0) return "";
  a += open.length();
  int b = xml.indexOf("</", a);
  return b < 0 ? "" : xml.substring(a, b);
}

static bool describe(const String &location, Speaker &s) {
  NetworkClient client;
  HTTPClient http;
  http.setTimeout(3000);
  if (!http.begin(client, location) || http.GET() != 200) return false;
  String xml = http.getString();
  http.end();
  int slash = location.indexOf('/', 7);
  String base = location.substring(0, slash), ip = location.substring(7, slash);
  if (ip.indexOf(':') > 0) ip = ip.substring(0, ip.indexOf(':'));
  auto address = [&](const char *service) {
    int at = xml.indexOf(service);
    if (at < 0) return String("");
    String path = element(xml, "controlURL", at);
    if (path.startsWith("http")) return path;
    return String(base + (path.startsWith("/") ? "" : "/") + path);
  };
  s = {element(xml, "friendlyName"), ip, address("service:AVTransport:"), address("service:RenderingControl:"), false};
  return s.name.length() && s.control.length();
}

static void search() {
  WiFiUDP udp;
  udp.begin(0);
  const char *query = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\n"
                      "MX: 2\r\nST: urn:schemas-upnp-org:service:AVTransport:1\r\n\r\n";
  for (int i = 0; i < 2; i++) {
    udp.beginPacket(IPAddress(239, 255, 255, 250), 1900);
    udp.print(query);
    udp.endPacket();
    delay(100);
  }
  std::set<String> locations;
  for (uint32_t start = millis(); millis() - start < 3000; delay(10)) {
    if (udp.parsePacket() <= 0) continue;
    char reply[600];
    int n = udp.read(reply, sizeof(reply) - 1);
    reply[n > 0 ? n : 0] = 0;
    String text = reply, low = reply;
    low.toLowerCase();
    int at = low.indexOf("location:");
    if (at < 0) continue;
    int end = text.indexOf('\r', at);
    String location = text.substring(at + 9, end);
    location.trim();
    if (location.startsWith("http://")) locations.insert(location);
  }
  udp.stop();
  std::vector<Speaker> found;
  std::set<String> seen;
  for (const String &location : locations) {
    Speaker s;
    if (describe(location, s) && seen.insert(s.ip + s.name).second) found.push_back(s);
  }
  Serial.printf("cast: %u DLNA speakers\n", (unsigned)found.size());
  std::lock_guard<std::mutex> g(lock);
  dlna = found;
}

static bool wiim(const String &ip, const String &command, String *reply = nullptr) {
  NetworkClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(5000);
  if (!http.begin(client, "https://" + ip + "/httpapi.asp?command=" + command)) return false;
  int code = http.GET();
  if (code == 200 && reply) *reply = http.getString();
  http.end();
  return code == 200;
}

static String escaped(String s) {
  s.replace("&", "&amp;");
  s.replace("<", "&lt;");
  s.replace(">", "&gt;");
  return s;
}

static bool soap(const String &url, const char *service, const char *action, const String &arguments, String *reply = nullptr) {
  NetworkClient client;
  HTTPClient http;
  http.setTimeout(5000);
  if (!url.length() || !http.begin(client, url)) return false;
  String type = String("urn:schemas-upnp-org:service:") + service + ":1";
  http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
  http.addHeader("SOAPACTION", "\"" + type + "#" + action + "\"");
  String body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + String(action) + " xmlns:u=\"" + type +
                "\"><InstanceID>0</InstanceID>" + arguments + "</u:" + action + "></s:Body></s:Envelope>";
  int code = http.POST(body);
  if (code == 200 && reply) *reply = http.getString();
  http.end();
  if (code != 200) Serial.printf("cast: %s answered %d\n", action, code);
  return code == 200;
}

// What the speaker shows while it plays
static String details(const String &url, const String &title) {
  return "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
         "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\"><item id=\"0\" parentID=\"-1\" restricted=\"1\"><dc:title>" +
         escaped(title) + "</dc:title><upnp:class>object.item.audioItem.audioBroadcast</upnp:class><res protocolInfo=\"http-get:*:audio/mpeg:*\">" +
         escaped(url) + "</res></item></DIDL-Lite>";
}

static void readLevel(const Speaker &s) {
  String reply;
  level = -1;
  levelOf = s.ip + s.name;
  if (s.wiim) {
    if (wiim(s.ip, "getPlayerStatus", &reply)) {
      int at = reply.indexOf("\"vol\":\"");
      if (at >= 0) level = reply.substring(at + 7).toInt();
    }
  } else if (soap(s.rendering, "RenderingControl", "GetVolume", "<Channel>Master</Channel>", &reply))
    level = element(reply, "CurrentVolume").toInt();
}

static void forgetQueue() {
  songs.clear();
  std::lock_guard<std::mutex> g(lock);
  queued = Playing{};
}

static bool sendTrack(const Speaker &s, const String &url, const String &metadata) {
  if (s.wiim) return wiim(s.ip, "setPlayerCmd:play:" + url);
  soap(s.control, "AVTransport", "Stop", "");
  return soap(s.control, "AVTransport", "SetAVTransportURI",
              "<CurrentURI>" + escaped(url) + "</CurrentURI><CurrentURIMetaData>" + escaped(metadata) + "</CurrentURIMetaData>") &&
         soap(s.control, "AVTransport", "Play", "<Speed>1</Speed>");
}

static void startTrack(int index) {
  if (index < 0 || index >= (int)songs.size()) return;
  const Song &t = songs[index];
  String url = t.original.length() ? t.original : t.url;
  String metadata = "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
                    "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\"><item id=\"0\" parentID=\"-1\" restricted=\"1\"><dc:title>" +
                    escaped(t.title) + "</dc:title><upnp:artist>" + escaped(t.artist) + "</upnp:artist><upnp:albumArtURI>" + escaped(t.art) +
                    "</upnp:albumArtURI><upnp:class>object.item.audioItem.musicTrack</upnp:class><res protocolInfo=\"http-get:*:audio/mpeg:*\">" +
                    escaped(url) + "</res></item></DIDL-Lite>";
  bool ok = sendTrack(on, url, metadata);
  startedAt = millis();
  heard = false;
  Serial.printf("cast: '%s' to '%s' %s\n", t.title.c_str(), on.name.c_str(), ok ? "ok" : "failed");
  std::lock_guard<std::mutex> g(lock);
  queued = Playing{};
  queued.active = ok;
  queued.failed = !ok;
  queued.index = index;
  queued.count = songs.size();
  queued.title = t.title;
  queued.detail = t.artist;
  queued.art = t.art;
  queued.length = t.seconds;
  message = ok ? "" : on.name + " didn't accept that";
}

static int clock_(const String &t) {  // "0:01:23"
  int total = 0, part = 0;
  for (char c : t) {
    if (c == ':') total = (total + part) * 60, part = 0;
    else if (isdigit((unsigned char)c)) part = part * 10 + c - '0';
    else if (c == '.') break;
  }
  return total + part;
}

// Ask the speaker where it has got to, and move on when a track finishes
static void follow() {
  String state, reply;
  int at = -1;
  if (on.wiim) {
    JsonDocument doc;
    if (!wiim(on.ip, "getPlayerStatus", &reply) || deserializeJson(doc, reply)) return;
    String s = doc["status"] | "";
    state = s == "play" || s == "load" ? "PLAYING" : s == "pause" ? "PAUSED_PLAYBACK" : "STOPPED";
    at = String(doc["curpos"] | "0").toInt() / 1000;
  } else {
    if (!soap(on.control, "AVTransport", "GetTransportInfo", "", &reply)) return;
    state = element(reply, "CurrentTransportState");
    if (soap(on.control, "AVTransport", "GetPositionInfo", "", &reply)) at = clock_(element(reply, "RelTime"));
  }
  Playing p;
  if (!castQueueState(p)) return;
  if (state == "PLAYING" || state == "PAUSED_PLAYBACK") {
    heard = true;
    std::lock_guard<std::mutex> g(lock);
    queued.paused = state != "PLAYING";
    if (at >= 0) queued.seconds = at;
  } else if (state == "STOPPED" || state == "NO_MEDIA_PRESENT") {
    if (heard && (!p.length || p.seconds >= p.length - 10)) {
      if (p.index + 1 < (int)songs.size()) startTrack(p.index + 1);
      else forgetQueue();
    } else if (heard || millis() - startedAt > 20000)
      forgetQueue();  // stopped from somewhere else, or it never started
  }
}

static void run(const Request &r) {
  if (r.job == QUEUE) {
    on = r.speaker;
    songs = r.songs;
    startTrack(r.step);
    return readLevel(on);
  }
  if (r.job == SKIP) return startTrack(constrain(queued.index + r.step, 0, (int)songs.size() - 1));
  if (r.job == TOGGLE) {
    if (!queued.count) return;
    if (on.wiim) wiim(on.ip, "setPlayerCmd:onepause");
    else if (queued.paused) soap(on.control, "AVTransport", "Play", "<Speed>1</Speed>");
    else soap(on.control, "AVTransport", "Pause", "");
    std::lock_guard<std::mutex> g(lock);
    queued.paused = !queued.paused;
    return;
  }
  if (r.job == END) {
    if (!queued.count) return;
    if (on.wiim) wiim(on.ip, "setPlayerCmd:stop");
    else soap(on.control, "AVTransport", "Stop", "");
    return forgetQueue();
  }
  // a station or a stop takes over from any list
  if (r.job == PLAY || r.job == STOP) forgetQueue();
  const Speaker &s = r.speaker;
  bool ok = true;
  if (r.job == SEARCH) return search();
  if (r.job == PLAY) {
    if (s.wiim) ok = wiim(s.ip, "setPlayerCmd:play:" + r.url);
    else {
      soap(s.control, "AVTransport", "Stop", "");
      ok = soap(s.control, "AVTransport", "SetAVTransportURI",
                "<CurrentURI>" + escaped(r.url) + "</CurrentURI><CurrentURIMetaData>" + escaped(details(r.url, r.title)) + "</CurrentURIMetaData>") &&
           soap(s.control, "AVTransport", "Play", "<Speed>1</Speed>");
    }
    readLevel(s);
  } else if (r.job == STOP) {
    ok = s.wiim ? wiim(s.ip, "setPlayerCmd:stop") : soap(s.control, "AVTransport", "Stop", "");
  } else if (r.job == VOLUME) {
    if (level < 0 || levelOf != s.ip + s.name) readLevel(s);
    if (level < 0) ok = false;
    else {
      level = constrain(level + r.step, 0, 100);
      ok = s.wiim ? wiim(s.ip, "setPlayerCmd:vol:" + String(level))
                  : soap(s.rendering, "RenderingControl", "SetVolume",
                         "<Channel>Master</Channel><DesiredVolume>" + String(level) + "</DesiredVolume>");
    }
  }
  Serial.printf("cast: %s on '%s' %s\n", r.job == PLAY ? "play" : r.job == STOP ? "stop" : "volume", s.name.c_str(), ok ? "ok" : "failed");
  std::lock_guard<std::mutex> g(lock);
  message = ok ? "" : s.name + " didn't accept that";
}

static void task(void *) {
  while (WiFi.status() != WL_CONNECTED) delay(500);
  search();
  uint32_t asked = 0;
  for (;;) {
    Request *r;
    if (xQueueReceive(requests, &r, pdMS_TO_TICKS(500))) {
      run(*r);
      delete r;
    }
    if (songs.size() && millis() - asked > 2000) {
      asked = millis();
      follow();
    }
  }
}

void castBegin() {
  requests = xQueueCreate(8, sizeof(Request *));
  xTaskCreatePinnedToCoreWithCaps(task, "cast", 10240, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM);
}
