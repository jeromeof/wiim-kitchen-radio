#include "plex.h"
#include "art.h"
#include "cast.h"
#include "settings.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>
#include <mutex>

enum Job { J_OPEN, J_FORGET, J_ACCOUNT, J_SOURCE, J_VIEW, J_SORT, J_ITEM, J_ARTIST, J_PLAY, J_MORE, J_JUMP, J_BACK };
struct Request { Job job; int value; uint32_t screen; };

#define PAGE 30
// asked of the server: MP3 is light to decode, AAC and FLAC are not
#define KBPS (options.high ? 192 : 96)
#define CACHED 72  // covers kept, so going back is instant

const char *const VIEW_NAMES[VIEWS] = {"Albums", "Artists", "Genres", "Years", "Decades"};
struct Sort { const char *name, *query; };
static const Sort ALBUM_SORTS[] = {{"Recently added", "addedAt:desc"}, {"Title A-Z", "titleSort:asc"},
                                   {"Artist A-Z", "artist.titleSort:asc,album.titleSort:asc"},
                                   {"Newest release", "originallyAvailableAt:desc"}, {"Oldest release", "originallyAvailableAt:asc"},
                                   {"Recently played", "lastViewedAt:desc"}, {"Most played", "viewCount:desc"}, {"Shuffled", "random"}};
static const Sort ARTIST_SORTS[] = {{"Name A-Z", "titleSort:asc"}, {"Recently added", "addedAt:desc"},
                                    {"Recently played", "lastViewedAt:desc"}, {"Most played", "viewCount:desc"}, {"Shuffled", "random"}};
int plexSortCount(int view) { return view == VIEW_ARTISTS ? 5 : 8; }
const char *plexSortName(int view, int sort) { return (view == VIEW_ARTISTS ? ARTIST_SORTS : ALBUM_SORTS)[sort].name; }

// A screen and how to fetch it again
struct Frame {
  PlexScreen screen;
  String path, key;           // the list it pages through; the album or artist
  std::vector<PlexItem> all;  // a list of genres or years is fetched whole
};

static QueueHandle_t requests;
static std::mutex lock;
static PlexState plex;
static Preferences prefs;
static String clientId, account, token, server, section;  // account token signs in; token is for the server
static std::vector<Frame> stack;
static volatile uint32_t version = 1;
static uint32_t screens, listedAt;

uint32_t plexVersion() { return version; }
PlexState plexState() {
  std::lock_guard<std::mutex> g(lock);
  return plex;
}
static void ask(Job job, int value = 0, uint32_t screen = 0) {
  Request r{job, value, screen};
  xQueueSend(requests, &r, 0);
}
void plexOpen() { ask(J_OPEN); }
void plexForget() { ask(J_FORGET); }
void plexChoose(int source) { ask(J_SOURCE, source); }
void plexView(int view) { ask(J_VIEW, view); }
void plexSort(int sort) { ask(J_SORT, sort); }
void plexItem(uint32_t screen, int item) { ask(J_ITEM, item, screen); }
void plexArtist(uint32_t screen) { ask(J_ARTIST, 0, screen); }
void plexPlay(uint32_t screen, int track) { ask(J_PLAY, track, screen); }
void plexMore(uint32_t screen, int step) { ask(J_MORE, step, screen); }
void plexJump(uint32_t screen, int offset) { ask(J_JUMP, offset, screen); }
void plexBack() { ask(J_BACK); }

static String handedOver;  // a sign-in copied from another device
void plexSetAccount(const String &t) {
  { std::lock_guard<std::mutex> g(lock); handedOver = t; }
  ask(J_ACCOUNT);
}

static void say(const String &message, bool busy = false) {
  std::lock_guard<std::mutex> g(lock);
  plex.message = message;
  plex.busy = busy;
  version++;
  Serial.println("plex: " + message);
}

// JSON request; the reply is filtered so large libraries fit in memory
static bool call(const String &url, const String &auth, JsonDocument &doc, const JsonDocument *filter = nullptr, bool post = false) {
  NetworkClient plain;
  NetworkClientSecure secure;
  secure.setInsecure();
  HTTPClient http;
  http.setTimeout(12000);
  http.setConnectTimeout(6000);
  if (!http.begin(url.startsWith("https") ? (NetworkClient &)secure : plain, url)) return false;
  http.addHeader("Accept", "application/json");
  http.addHeader("X-Plex-Product", "Kitchen Radio");
  http.addHeader("X-Plex-Client-Identifier", clientId);
  if (auth.length()) http.addHeader("X-Plex-Token", auth);
  if (post) http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = post ? http.POST("strong=false") : http.GET();  // a body, so the length is sent
  bool ok = code >= 200 && code < 300;
  if (ok) {
    String reply = http.getString();  // large ones land in PSRAM
    DeserializationError error = filter ? deserializeJson(doc, reply, DeserializationOption::Filter(*filter)) : deserializeJson(doc, reply);
    ok = !error;
  }
  if (!ok) Serial.printf("plex: request failed (%d)\n", code);
  http.end();
  return ok;
}

static bool signIn() {
  JsonDocument pin;
  if (!call("https://plex.tv/api/v2/pins", "", pin, nullptr, true)) return say("Can't reach plex.tv"), false;
  String id = pin["id"].as<String>(), code = pin["code"].as<String>();
  { std::lock_guard<std::mutex> g(lock); plex.code = code; }
  say("Go to plex.tv/link and enter this code", true);
  for (int i = 0; i < 200; i++) {  // about ten minutes
    delay(3000);
    JsonDocument check;
    if (call("https://plex.tv/api/v2/pins/" + id, "", check) && check["authToken"].is<const char *>()) {
      account = check["authToken"].as<String>();
      prefs.putString("account", account);
      { std::lock_guard<std::mutex> g(lock); plex.code = ""; plex.linked = true; }
      return true;
    }
    Request r;
    if (xQueuePeek(requests, &r, 0) && r.job == J_FORGET) break;
  }
  { std::lock_guard<std::mutex> g(lock); plex.code = ""; }
  say("The code expired. Open this page again.");
  return false;
}

// Every library of the music kind (audiobooks are one too) on every server that answers from here
struct Source { String name, server, token, section; };
static std::vector<Source> sources;

static bool findSources() {
  JsonDocument filter, doc;
  filter[0]["provides"] = filter[0]["accessToken"] = filter[0]["name"] = true;
  filter[0]["connections"][0]["uri"] = filter[0]["connections"][0]["local"] = true;
  filter[0]["connections"][0]["address"] = filter[0]["connections"][0]["port"] = true;
  if (!call("https://plex.tv/api/v2/resources?includeHttps=1&includeRelay=1", account, doc, &filter)) return false;
  sources.clear();
  for (JsonObject r : doc.as<JsonArray>()) {
    if (String(r["provides"] | "").indexOf("server") < 0) continue;
    String name = r["name"] | "Server", access = r["accessToken"] | "";
    // At home, plain HTTP first: the board hasn't the memory to decrypt covers and music as
    // well. Servers that insist on secure connections refuse it, and are tried that way next.
    std::vector<String> addresses;
    for (JsonObject c : r["connections"].as<JsonArray>())
      if (c["local"] | false) addresses.push_back("http://" + String(c["address"] | "") + ":" + String(c["port"] | 32400));
    for (int local = 1; local >= 0; local--)
      for (JsonObject c : r["connections"].as<JsonArray>())
        if ((c["local"] | false) == (local == 1)) addresses.push_back(c["uri"] | "");
    for (const String &uri : addresses) {
      JsonDocument only, sections;
      only["MediaContainer"]["Directory"][0]["key"] = only["MediaContainer"]["Directory"][0]["type"] =
          only["MediaContainer"]["Directory"][0]["title"] = true;
      if (!call(uri + "/library/sections", access, sections, &only)) continue;
      for (JsonObject d : sections["MediaContainer"]["Directory"].as<JsonArray>())
        if (d["type"] == "artist") sources.push_back({name + " - " + (d["title"] | ""), uri, access, d["key"].as<String>()});
      Serial.printf("plex: %s answers over %s\n", name.c_str(), uri.startsWith("https") ? "https" : "http");
      break;
    }
  }
  std::lock_guard<std::mutex> g(lock);
  plex.sources.clear();
  for (auto &s : sources) plex.sources.push_back(s.name);
  version++;
  return !sources.empty();
}

// ---- covers -------------------------------------------------------------

struct Cached { String key; uint16_t *pixels = nullptr; bool ready = false; uint32_t used = 0; };
static Cached cache[CACHED];
static uint32_t uses;
static uint16_t *picture;

static String imageUrl(const String &thumb, int side) {
  String path = thumb;
  path.replace("/", "%2F");
  return server + "/photo/:/transcode?width=" + side + "&height=" + side + "&minSize=1&url=" + path + "&X-Plex-Token=" + token;
}

static Cached *cached(const String &key) {
  for (auto &c : cache)
    if (c.key == key) return &c;
  return nullptr;
}

// Show the top screen, with whatever covers are already to hand
static void publish() {
  if (stack.empty()) return;
  std::lock_guard<std::mutex> g(lock);
  plex.screen = stack.back().screen;
  plex.canBack = stack.size() > 1;
  plex.busy = false;
  for (auto &item : plex.screen.items) {
    Cached *c = item.thumb.length() ? cached(server + item.thumb) : nullptr;
    if (c) c->used = ++uses;
    item.cover = c && c->ready ? c->pixels : nullptr;
  }
  plex.screen.about.cover = nullptr;
  version++;
}

// One at a time, giving way to anything else that is asked for
static void loadCovers() {
  if (stack.empty()) return;
  const PlexScreen &screen = stack.back().screen;
  if (screen.about.thumb.length() && !uxQueueMessagesWaiting(requests)) {
    if (!picture) picture = (uint16_t *)ps_malloc(PICTURE * PICTURE * 2);
    if (picture && artThumbnail(imageUrl(screen.about.thumb, PICTURE), picture, PICTURE)) {
      std::lock_guard<std::mutex> g(lock);
      plex.screen.about.cover = picture;
      version++;
    }
  }
  for (size_t i = 0; i < screen.items.size() && !uxQueueMessagesWaiting(requests); i++) {
    String thumb = screen.items[i].thumb;
    if (thumb.isEmpty()) continue;
    Cached *c = cached(server + thumb);
    if (c && c->ready) continue;
    if (!c) {  // take the one unused for longest
      c = cache;
      for (auto &other : cache)
        if (other.used < c->used) c = &other;
      c->key = server + thumb;
      c->ready = false;
    }
    c->used = ++uses;
    if (!c->pixels) c->pixels = (uint16_t *)ps_malloc(COVER * COVER * 2);
    if (!c->pixels || !artThumbnail(imageUrl(thumb, COVER), c->pixels, COVER)) continue;
    c->ready = true;
    std::lock_guard<std::mutex> g(lock);
    if (i < plex.screen.items.size()) {
      plex.screen.items[i].cover = c->pixels;
      version++;
    }
  }
}

// ---- lists --------------------------------------------------------------

static String tags(JsonVariantConst list, int most) {
  String out;
  for (JsonObjectConst t : list.as<JsonArrayConst>()) {
    if (most-- <= 0) break;
    if (out.length()) out += ", ";
    out += t["tag"] | "";
  }
  return out;
}

static void addFact(String &facts, const String &more) {
  if (more.isEmpty()) return;
  if (facts.length()) facts += "  \xE2\x80\xA2  ";
  facts += more;
}

// The page of a frame's list that starts at screen.offset
static bool fill(Frame &f) {
  PlexScreen &s = f.screen;
  if (s.kind == SCREEN_GROUPS) {
    s.total = f.all.size();
    s.offset = constrain(s.offset, 0, max(0, s.total - 1));
    s.items.assign(f.all.begin() + s.offset, f.all.begin() + min(s.total, s.offset + PAGE));
  } else {
    String url = server + f.path;
    if (s.sortable) url += String("&sort=") + (s.kind == SCREEN_GRID && f.path.indexOf("type=8") >= 0
                                                  ? ARTIST_SORTS[plex.sort].query : ALBUM_SORTS[plex.sort].query);
    url += String(url.indexOf('?') < 0 ? "?" : "&") + "X-Plex-Container-Start=" + s.offset + "&X-Plex-Container-Size=" + PAGE;
    JsonDocument filter, doc;
    filter["MediaContainer"]["totalSize"] = filter["MediaContainer"]["size"] = true;
    JsonObject item = filter["MediaContainer"]["Metadata"].add<JsonObject>();
    item["ratingKey"] = item["title"] = item["parentTitle"] = item["thumb"] = item["type"] = item["year"] = true;
    if (!call(url, token, doc, &filter)) return false;
    s.items.clear();
    for (JsonObject a : doc["MediaContainer"]["Metadata"].as<JsonArray>()) {
      PlexItem it;
      it.key = a["ratingKey"] | "";
      it.title = a["title"] | "";
      it.artist = a["type"] == "artist";
      int year = a["year"] | 0;
      it.subtitle = s.kind == SCREEN_ARTIST ? (year ? String(year) : String("")) : String(a["parentTitle"] | "");
      it.thumb = a["thumb"] | "";
      s.items.push_back(it);
    }
    s.total = doc["MediaContainer"]["totalSize"] | (int)(doc["MediaContainer"]["size"] | 0);
  }
  s.id = ++screens;
  return true;
}

// Where each letter starts, for lists that are in alphabetical order
static void findLetters(Frame &f) {
  std::vector<PlexLetter> letters;
  if (f.screen.kind == SCREEN_GROUPS && f.screen.lettered) {
    String last;
    for (size_t i = 0; i < f.all.size(); i++) {
      String first = f.all[i].title.substring(0, 1);
      first.toUpperCase();
      if (first != last) letters.push_back({first, (int)i}), last = first;
    }
  } else if (f.screen.lettered) {
    JsonDocument doc;
    int offset = 0;
    String type = f.path.indexOf("type=8") >= 0 ? "8" : "9";
    if (call(server + "/library/sections/" + section + "/firstCharacter?type=" + type, token, doc))
      for (JsonObject d : doc["MediaContainer"]["Directory"].as<JsonArray>()) {
        letters.push_back({d["title"] | "", offset});
        offset += d["size"] | 0;
      }
  }
  std::lock_guard<std::mutex> g(lock);
  plex.letters = letters;
}

// Whether the list is in alphabetical order, so letters mean something
static bool alphabetical(const Frame &f) {
  if (f.screen.kind == SCREEN_GROUPS) return plex.view == VIEW_GENRES;
  if (f.path.indexOf("type=8") >= 0) return plex.sort == 0;
  return f.screen.sortable && plex.sort == 1 && stack.empty();
}

static bool push(Frame &f) {
  f.screen.lettered = alphabetical(f);
  if (f.screen.kind != SCREEN_ALBUM && !fill(f)) return say("Couldn't read the library"), false;
  if (f.screen.kind == SCREEN_ALBUM) f.screen.id = ++screens;
  findLetters(f);
  stack.push_back(f);
  publish();
  return true;
}

// The first screen of the chosen view
static void showRoot() {
  stack.clear();
  say("Loading...", true);
  Frame f;
  PlexScreen &s = f.screen;
  String base = "/library/sections/" + section;
  s.title = plex.source >= 0 && plex.source < (int)plex.sources.size() ? plex.sources[plex.source] : String("");
  plex.sort = constrain(prefs.getInt(plex.view == VIEW_ARTISTS ? "sortArtist" : "sortAlbum", 0), 0, plexSortCount(plex.view) - 1);
  if (plex.view == VIEW_ALBUMS || plex.view == VIEW_ARTISTS) {
    s.kind = SCREEN_GRID;
    s.sortable = true;
    f.path = base + "/all?type=" + (plex.view == VIEW_ARTISTS ? "8" : "9");
  } else {
    s.kind = SCREEN_GROUPS;
    const char *by = plex.view == VIEW_GENRES ? "genre" : plex.view == VIEW_YEARS ? "year" : "decade";
    JsonDocument filter, doc;
    filter["MediaContainer"]["Directory"][0]["key"] = filter["MediaContainer"]["Directory"][0]["title"] = true;
    if (!call(server + base + "/" + by + "?type=9", token, doc, &filter)) return say("Couldn't read the library");
    for (JsonObject d : doc["MediaContainer"]["Directory"].as<JsonArray>()) {
      PlexItem it;
      it.key = base + "/all?type=9&" + by + "=" + (d["key"] | "");
      it.title = d["title"] | "";
      f.all.push_back(it);
    }
  }
  if (push(f)) listedAt = millis();
}

static void openAlbum(const String &key) {
  say("Loading...", true);
  Frame f;
  PlexScreen &s = f.screen;
  s.kind = SCREEN_ALBUM;
  f.key = key;
  JsonDocument filter, doc;
  JsonObject item = filter["MediaContainer"]["Metadata"].add<JsonObject>();
  item["title"] = item["parentTitle"] = item["parentRatingKey"] = item["thumb"] = item["summary"] = true;
  item["year"] = item["studio"] = item["Genre"][0]["tag"] = true;
  if (!call(server + "/library/metadata/" + key, token, doc, &filter)) return say("Couldn't open that album");
  JsonObject a = doc["MediaContainer"]["Metadata"][0];
  s.about.key = key;
  s.about.title = s.title = a["title"] | "";
  s.about.subtitle = a["parentTitle"] | "";
  s.about.thumb = a["thumb"] | "";
  s.artistKey = a["parentRatingKey"] | "";
  s.summary = a["summary"] | "";
  int year = a["year"] | 0;
  addFact(s.facts, year ? String(year) : String(""));
  addFact(s.facts, tags(a["Genre"], 3));
  addFact(s.facts, a["studio"] | "");

  JsonDocument only, list;
  JsonObject t = only["MediaContainer"]["Metadata"].add<JsonObject>();
  t["title"] = t["ratingKey"] = t["thumb"] = t["originalTitle"] = t["duration"] = true;
  t["Media"][0]["audioCodec"] = t["Media"][0]["bitrate"] = t["Media"][0]["Part"][0]["key"] = true;
  if (!call(server + "/library/metadata/" + key + "/children", token, list, &only)) return say("Couldn't open that album");
  int total = 0;
  for (JsonObject j : list["MediaContainer"]["Metadata"].as<JsonArray>()) {
    PlexTrack track;
    track.part = j["Media"][0]["Part"][0]["key"] | "";
    if (track.part.isEmpty()) continue;
    track.title = j["title"] | "";
    track.artist = j["originalTitle"] | "";
    track.codec = j["Media"][0]["audioCodec"] | "";
    track.key = j["ratingKey"] | "";
    track.kbps = j["Media"][0]["bitrate"] | 0;
    track.thumb = j["thumb"] | "";
    track.seconds = (j["duration"] | 0) / 1000;
    total += track.seconds;
    s.tracks.push_back(track);
  }
  addFact(s.facts, String(s.tracks.size()) + (s.tracks.size() == 1 ? " track" : " tracks"));
  if (total >= 3600) addFact(s.facts, String(total / 3600) + " h " + (total / 60 % 60) + " min");
  else if (total >= 60) addFact(s.facts, String(total / 60) + " min");
  push(f);
}

static void openArtist(const String &key) {
  say("Loading...", true);
  Frame f;
  PlexScreen &s = f.screen;
  s.kind = SCREEN_ARTIST;
  f.key = key;
  f.path = "/library/metadata/" + key + "/children";
  JsonDocument filter, doc;
  JsonObject item = filter["MediaContainer"]["Metadata"].add<JsonObject>();
  item["title"] = item["thumb"] = item["summary"] = item["Genre"][0]["tag"] = item["Country"][0]["tag"] = true;
  if (!call(server + "/library/metadata/" + key, token, doc, &filter)) return say("Couldn't open that artist");
  JsonObject a = doc["MediaContainer"]["Metadata"][0];
  s.about.key = key;
  s.about.title = s.title = a["title"] | "";
  s.about.thumb = a["thumb"] | "";
  s.about.artist = true;
  s.summary = a["summary"] | "";
  addFact(s.facts, tags(a["Country"], 2));
  addFact(s.facts, tags(a["Genre"], 4));
  push(f);
}

static void open(const String &message) {
  say(message, true);
  if (sources.empty() && !findSources()) return say("No Plex music library found");
  String chosen = prefs.getString("source");
  int index = 0;
  for (size_t i = 0; i < sources.size(); i++)
    if (sources[i].name == chosen) index = i;
  server = sources[index].server;
  token = sources[index].token;
  section = sources[index].section;
  { std::lock_guard<std::mutex> g(lock); plex.source = index; }
  showRoot();
}

static void playAlbum(int start) {
  const PlexScreen &s = stack.back().screen;
  std::vector<Song> songs;
  for (const PlexTrack &t : s.tracks) {
    String url;
    if (t.codec == "mp3" && t.kbps && t.kbps <= (options.high ? 320 : 128))
      url = server + t.part + "?X-Plex-Token=" + token;
    else  // the server converts it; it only will when told the player takes MP3 this way
      url = server + "/music/:/transcode/universal/start.mp3?path=%2Flibrary%2Fmetadata%2F" + t.key +
            "&protocol=http&directPlay=0&directStream=0&musicBitrate=" + KBPS + "&X-Plex-Client-Identifier=" + clientId +
            "&X-Plex-Product=Kitchen%20Radio&X-Plex-Platform=Generic&X-Plex-Client-Profile-Extra="
            "add-transcode-target%28type%3DmusicProfile%26context%3Dstreaming%26protocol%3Dhttp%26container%3Dmp3%26audioCodec%3Dmp3%29"
            "&X-Plex-Token=" + token;
    songs.push_back({t.title, t.artist.length() ? t.artist : s.about.subtitle, url,
                     t.thumb.length() ? imageUrl(t.thumb, 480) : String(""), t.seconds,
                     server + t.part + "?X-Plex-Token=" + token});
  }
  if (songs.empty()) return say("Nothing playable on that album");
  int first = constrain(start, 0, (int)songs.size() - 1);
  Speaker other = castChosen();
  if (other.name.length()) {
    playerStop();
    castQueue(other, songs, first);
  } else {
    castQueueEnd();
    playerQueue(songs, first);
  }
}

static void forgetLists() {
  stack.clear();
  std::lock_guard<std::mutex> g(lock);
  plex.screen = PlexScreen{};
  plex.letters.clear();
  plex.canBack = false;
  version++;
}

static void handle(const Request &r) {
  if (r.job == J_FORGET) {
    prefs.remove("account");
    account = token = server = "";
    sources.clear();
    forgetLists();
    { std::lock_guard<std::mutex> g(lock); plex.linked = false; }
    return say("Signed out");
  }
  if (r.job == J_ACCOUNT) {
    {
      std::lock_guard<std::mutex> g(lock);
      account = handedOver;
      plex.linked = true;
      plex.code = "";
    }
    prefs.putString("account", account);
    sources.clear();
    forgetLists();
    return open("Looking for your music");
  }
  if (r.job == J_OPEN) {
    if (account.isEmpty() && !signIn()) return;
    // keep your place; a first screen older than ten minutes is read again
    if (stack.empty() || (stack.size() == 1 && millis() - listedAt > 600000)) open("Looking for your music");
    return;
  }
  if (r.job == J_SOURCE) {
    if (r.value < 0 || r.value >= (int)sources.size()) return;
    prefs.putString("source", sources[r.value].name);
    forgetLists();
    return open("Loading...");
  }
  if (server.isEmpty()) return;
  if (r.job == J_VIEW) {
    if (r.value < 0 || r.value >= VIEWS) return;
    { std::lock_guard<std::mutex> g(lock); plex.view = r.value; }
    prefs.putInt("view", r.value);
    return showRoot();
  }
  if (r.job == J_BACK) {
    if (stack.size() < 2) return;
    stack.pop_back();
    findLetters(stack.back());
    return publish();  // the same id as before, so the screen can return to where it was
  }
  if (stack.empty()) return;
  Frame &top = stack.back();
  if (r.job == J_SORT) {
    if (!top.screen.sortable) return;
    int view = top.path.indexOf("type=8") >= 0 ? VIEW_ARTISTS : VIEW_ALBUMS;
    if (r.value < 0 || r.value >= plexSortCount(view)) return;
    { std::lock_guard<std::mutex> g(lock); plex.sort = r.value; }
    prefs.putInt(view == VIEW_ARTISTS ? "sortArtist" : "sortAlbum", r.value);
    Frame again = top;
    stack.pop_back();
    again.screen.offset = 0;
    say("Loading...", true);
    push(again);
    return;
  }
  if (r.screen != top.screen.id) return;  // a tap on a list that has since changed
  if (r.job == J_PLAY) playAlbum(r.value);
  else if (r.job == J_ARTIST) {
    if (top.screen.artistKey.length()) openArtist(top.screen.artistKey);
  } else if (r.job == J_MORE || r.job == J_JUMP) {
    int offset = r.job == J_JUMP ? r.value : top.screen.offset + r.value * PAGE;
    int before = top.screen.offset;
    top.screen.offset = constrain(offset, 0, max(0, top.screen.total - 1));
    say("Loading...", true);
    if (fill(top)) publish();
    else top.screen.offset = before, say("Couldn't read the library");
  } else if (r.job == J_ITEM) {
    if (r.value < 0 || r.value >= (int)top.screen.items.size()) return;
    PlexItem item = top.screen.items[r.value];
    if (top.screen.kind == SCREEN_GROUPS) {
      Frame f;
      f.screen.kind = SCREEN_GRID;
      f.screen.sortable = true;
      f.screen.title = item.title;
      f.path = item.key;
      plex.sort = constrain(prefs.getInt("sortAlbum", 0), 0, plexSortCount(VIEW_ALBUMS) - 1);
      say("Loading...", true);
      push(f);
    } else if (item.artist) openArtist(item.key);
    else openAlbum(item.key);
  }
}

static void task(void *) {
  for (;;) {
    Request r;
    if (!xQueueReceive(requests, &r, portMAX_DELAY)) continue;
    if (WiFi.status() != WL_CONNECTED) { say("No Wi-Fi yet"); continue; }
    handle(r);
    if (server.length()) loadCovers();
  }
}

void plexBegin() {
  requests = xQueueCreate(6, sizeof(Request));
  prefs.begin("plex");
  clientId = prefs.getString("client");
  if (clientId.isEmpty()) {
    clientId = "kitchen-radio-" + String(esp_random(), HEX) + String(esp_random(), HEX);
    prefs.putString("client", clientId);
  }
  account = prefs.getString("account");
  plex.view = constrain(prefs.getInt("view", VIEW_ALBUMS), 0, VIEWS - 1);
  plex.linked = account.length();
  xTaskCreatePinnedToCore(task, "plex", 16384, nullptr, 1, nullptr, 0);
}
