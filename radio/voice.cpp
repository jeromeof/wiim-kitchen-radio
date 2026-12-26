#include "voice.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <freertos/idf_additions.h>
#include <mbedtls/base64.h>
#include <deque>
#include <mutex>
#include "cast.h"
#include "player.h"
#include "config.h"
#include "stations.h"
#include "weather.h"
#include <vector>

#define BASE_URL "https://openrouter.ai/api/v1"
#define BRAIN "google/gemini-3.5-flash-lite"  // answers, and calls the tools
#define HEARING "moondream/parakeet-ultra"    // speech to text
#define SPEECH_BYTES (24000 * 2 * 45)         // at most 45 s of reply

struct Job { const int16_t *samples; size_t count; String *text; bool followUp; };
struct Turn { String asked, answered; };

static QueueHandle_t jobs;
static std::mutex lock;
static std::deque<VoiceAction> actions;
static String key, status, speakerNow, playingNow;
static String speaking = "resembleai/chatterbox-turbo|default";  // model|voice; every one gives 24 kHz mono
static uint32_t statusUntil;
static volatile bool busy;
static uint8_t *speech;
static String city;
static std::vector<Turn> turns;  // this conversation; used by the voice task only
static volatile bool forget;

static void say(const String &s, uint32_t ms = 30000) {
  std::lock_guard<std::mutex> g(lock);
  status = s;
  statusUntil = millis() + ms;
}
String voiceStatus() {
  std::lock_guard<std::mutex> g(lock);
  return (int32_t)(statusUntil - millis()) > 0 ? status : String("");
}
bool voiceNext(VoiceAction &a) {
  std::lock_guard<std::mutex> g(lock);
  if (actions.empty()) return false;
  a = actions.front();
  actions.pop_front();
  return true;
}
void voiceContext(const String &speaker, const String &playing) {
  std::lock_guard<std::mutex> g(lock);
  speakerNow = speaker;
  playingNow = playing;
}
bool voiceBusy() { return busy; }
void voiceEndSession() { forget = true; }
void voiceSetCity(const String &c) {
  Preferences prefs;
  prefs.begin("voice");
  prefs.putString("city", c);
  city = c;
}
void voiceSetKey(const String &k) {
  Preferences prefs;
  prefs.begin("voice");
  prefs.putString("key", k);
  key = k;
  Serial.println("voice: key saved");
}

void voiceSetSpeech(const String &choice) {
  if (choice.indexOf('|') < 1 || choice.length() > 80) return;
  Preferences prefs;
  prefs.begin("voice");
  prefs.putString("speech", choice);
  speaking = choice;
}
bool voiceHasKey() { return key.length() > 0; }
String voiceCity() { return city; }
String voiceSpeech() { return speaking; }

static void start(Job *job) {
  busy = true;
  if (xQueueSend(jobs, &job, 0) != pdTRUE) { delete job->text; delete job; }
}
void voiceRecording(const int16_t *samples, size_t count, bool followUp) { start(new Job{samples, count, nullptr, followUp}); }
void voiceText(const String &command) { start(new Job{nullptr, 0, new String(command), false}); }

// Collects a reply of unknown length into a fixed buffer
class Sink : public Stream {
public:
  size_t size = 0;
  Sink(uint8_t *buffer, size_t room) : buffer(buffer), room(room) {}
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t *data, size_t n) override {
    size_t take = min(n, room - size);
    memcpy(buffer + size, data, take);
    size += take;
    return n;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
private:
  uint8_t *buffer;
  size_t room;
};

// One connection is kept for the conversation: setting up a secure one takes seconds.
// The server's certificate is checked: the request carries the key.
static int post(const char *path, uint8_t *body, size_t length, String *reply, Sink *sink) {
  static NetworkClientSecure *client;
  static HTTPClient http;
  if (!client) {
    client = new NetworkClientSecure;
    client->useBuiltinCACertBundle();
    http.setReuse(true);
    http.setTimeout(30000);
  }
  int code = -1;
  for (int attempt = 0; attempt < 2 && code < 0; attempt++) {
    if (!http.begin(*client, String(BASE_URL) + path)) return -1;
    http.addHeader("Authorization", "Bearer " + key);
    http.addHeader("Content-Type", "application/json");
    code = http.POST(body, length);
    if (code < 0) client->stop();  // the server had closed it: try afresh
  }
  if (code == 200 && reply) *reply = http.getString();
  if (code == 200 && sink) http.writeToStream(sink);
  if (code != 200) client->stop();
  http.end();
  return code;
}

// {"data": "<the recording as a base64 WAV file>"}
static char *base64Wav(const int16_t *samples, size_t count) {
  size_t data = count * 2, total = data + 44;
  uint8_t *wav = (uint8_t *)ps_malloc(total);
  uint32_t header[11] = {0x46464952, (uint32_t)(total - 8), 0x45564157, 0x20746d66, 16, 0x00010001, 16000, 32000, 0x00100002, 0x61746164, (uint32_t)data};
  memcpy(wav, header, 44);
  memcpy(wav + 44, samples, data);
  size_t room = (total + 2) / 3 * 4 + 1, written = 0;
  char *out = (char *)ps_malloc(room);
  mbedtls_base64_encode((unsigned char *)out, room, &written, wav, total);
  out[written] = 0;
  free(wav);
  return out;
}

static String plain(String s) {
  s.replace("É", "E");
  return s;
}

static void addTool(JsonArray tools, const char *name, const char *description, JsonDocument &properties, const char *required) {
  JsonObject f = tools.add<JsonObject>();
  f["type"] = "function";
  f["function"]["name"] = name;
  f["function"]["description"] = description;
  JsonObject p = f["function"]["parameters"].to<JsonObject>();
  p["type"] = "object";
  p["properties"] = properties.as<JsonObject>();
  if (required) p["required"].add(required);
}

static void addTools(JsonArray tools) {
  JsonDocument play;
  play["station"]["type"] = "string";
  for (int i = 0; i < stationCount(); i++) play["station"]["enum"].add(plain(station(i).name));
  play["speaker"]["type"] = "string";
  play["speaker"]["description"] = "only if a speaker or room is named";
  play["speaker"]["enum"].add("This speaker");
  for (auto &s : castSpeakers()) play["speaker"]["enum"].add(s.name);
  addTool(tools, "play_station", "Play a radio station", play, "station");
  JsonDocument volume;
  volume["step"]["type"] = "integer";
  volume["step"]["description"] = "-20 to 20; positive is louder, 4 is a bit";
  addTool(tools, "change_volume", "Turn the volume up or down", volume, "step");
  JsonDocument none;
  none.to<JsonObject>();
  addTool(tools, "stop", "Stop playing", none, nullptr);
  JsonDocument weather;
  weather["place"]["type"] = "string";
  weather["place"]["description"] = "town or city; leave out for home";
  addTool(tools, "get_weather", "Current weather and the next three days", weather, nullptr);
}

static void conversation(JsonDocument &doc, const String &asked, bool followUp) {
  doc["model"] = BRAIN;
  doc["max_tokens"] = 600;
  doc["reasoning"]["effort"] = "minimal";
  String system = "You are the voice of a small kitchen radio in Ireland. Be very brief: a few words to confirm, one short sentence "
                  "to answer, with no preamble and no offer of more. Only give a longer reply when asked for something that needs it, "
                  "such as a poem, story or list. The user can ask follow-up questions. Plain spoken text, no symbols or markdown. "
                  "Use the tools to do what is asked, all of it. Station names may be said loosely.";
  if (followUp)
    system += " The microphone stayed open after your last reply, so it may pick up chatter or a broadcast. If the words are clearly "
              "not meant for you, reply with exactly IGNORE and use no tools.";
  {
    std::lock_guard<std::mutex> g(lock);
    system += " Speaker selected: " + speakerNow + ". Playing: " + (playingNow.length() ? playingNow : String("nothing")) + ".";
  }
  tm now;
  if (getLocalTime(&now, 0)) {
    char when[48];
    strftime(when, sizeof(when), " It is %H:%M on %A %e %B %Y.", &now);
    system += when;
  }
  JsonArray messages = doc["messages"].to<JsonArray>();
  auto add = [&](const char *role, const String &content) {
    JsonObject m = messages.add<JsonObject>();
    m["role"] = role;
    m["content"] = content;
  };
  add("system", system);
  for (auto &t : turns) {
    add("user", t.asked);
    add("assistant", t.answered);
  }
  add("user", asked);
  addTools(doc["tools"].to<JsonArray>());
}

static String transcribe(const Job &job) {
  char *audio = base64Wav(job.samples, job.count);
  String head = "{\"model\":\"" HEARING "\",\"input_audio\":{\"format\":\"wav\",\"data\":\"", tail = "\"}}";
  size_t n = strlen(audio), length = head.length() + n + tail.length();
  uint8_t *body = (uint8_t *)ps_malloc(length);
  memcpy(body, head.c_str(), head.length());
  memcpy(body + head.length(), audio, n);
  memcpy(body + head.length() + n, tail.c_str(), tail.length());
  free(audio);
  String reply;
  int code = post("/audio/transcriptions", body, length, &reply, nullptr);
  free(body);
  JsonDocument doc;
  if (code != 200 || deserializeJson(doc, reply)) {
    Serial.printf("voice: transcription failed %d\n", code);
    return "";
  }
  String words = doc["text"] | "";
  words.trim();
  return words;
}

// The reply, spoken through this board's speaker
static void speak(const String &words) {
  JsonDocument doc;
  doc["model"] = speaking.substring(0, speaking.indexOf('|'));
  doc["input"] = words;
  doc["voice"] = speaking.substring(speaking.indexOf('|') + 1);
  doc["response_format"] = "pcm";
  String body;
  serializeJson(doc, body);
  Sink sink(speech, SPEECH_BYTES);
  int code = post("/audio/speech", (uint8_t *)body.c_str(), body.length(), nullptr, &sink);
  if (code == 200 && sink.size > 1000) playerSay((const int16_t *)speech, sink.size / 2);
  else Serial.printf("voice: speech failed %d\n", code);
}

static void finish(std::deque<VoiceAction> wanted) {
  std::lock_guard<std::mutex> g(lock);
  actions = wanted;
}
// nothing to do with it: listen again, without restarting the 30 seconds
static void carryOn(const Job &job) {
  say("", 0);
  if (job.followUp) finish({VoiceAction{VoiceAction::RELISTEN}});
}
static void fail(const String &why) {
  say(why, 6000);
  finish({VoiceAction{VoiceAction::RESUME}});
}

static void handle(const Job &job) {
  uint32_t started = millis();
  if (forget) {
    turns.clear();
    forget = false;
  }
  if (!key.length()) return fail("No OpenRouter key yet");
  if (!job.text && job.count < 16000 / 2) return fail("Hold Talk while you speak");
  say("Thinking...");
  String asked = job.text ? *job.text : transcribe(job);
  if (!asked.length()) {
    if (job.followUp) return carryOn(job);
    return fail("Sorry, I didn't catch that");
  }
  Serial.printf("voice: heard '%s'\n", asked.c_str());
  say("\"" + asked + "\"");  // shown while it thinks
  JsonDocument chat;
  conversation(chat, asked, job.followUp);
  std::deque<VoiceAction> wanted;
  String words, done;
  float cost = 0;
  for (int round = 0; round < 2; round++) {  // a second round turns looked-up facts into an answer
    String body;
    serializeJson(chat, body);
    String reply;
    int code = post("/chat/completions", (uint8_t *)body.c_str(), body.length(), &reply, nullptr);
    if (code != 200) {
      Serial.printf("voice: request failed %d\n", code);
      return fail(code == 401 ? "The key was not accepted" : code == 402 ? "The key has no credit left" : "Couldn't reach the voice service");
    }
    JsonDocument doc;
    if (deserializeJson(doc, reply)) return fail("Didn't understand the reply");
    cost += doc["usage"]["cost"] | 0.0;
    JsonObject message = doc["choices"][0]["message"];
    words = message["content"] | "";
    words.trim();
    JsonArray calls = message["tool_calls"];
    bool lookedUp = false;
    std::vector<std::pair<String, String>> results;  // call id, result
    for (JsonObject c : calls) {
      String name = c["function"]["name"] | "";
      JsonDocument a;
      deserializeJson(a, c["function"]["arguments"] | "{}");
      Serial.printf("voice: %s %s\n", name.c_str(), c["function"]["arguments"] | "");
      VoiceAction action{VoiceAction::STOP};
      String part, result = "done";
      if (name == "get_weather") {
        const char *place = a["place"] | "";
        result = weatherReport(*place ? String(place) : city);
        lookedUp = true;
      } else if (name == "play_station") {
        action.kind = VoiceAction::PLAY;
        for (int i = 0; i < stationCount(); i++)
          if (plain(station(i).name) == (a["station"] | "")) action.station = i;
        if (action.station >= 0) {
          action.speaker = a["speaker"] | "";
          part = String(a["station"] | "");
          if (action.speaker.length() && action.speaker != "This speaker") part += " on " + action.speaker;
          wanted.push_back(action);
        }
      } else if (name == "change_volume") {
        action.kind = VoiceAction::VOLUME;
        action.step = constrain((int)(a["step"] | 0), -20, 20);
        part = action.step > 0 ? "Louder" : "Quieter";
        wanted.push_back(action);
      } else if (name == "stop") {
        part = "Stopped";
        wanted.push_back(action);
      }
      if (part.length()) done += (done.length() ? ". " : "") + part;
      results.push_back({c["id"] | "", result});
    }
    if (!lookedUp) break;
    JsonArray messages = chat["messages"];
    messages.add(message);
    for (auto &r : results) {
      JsonObject m = messages.add<JsonObject>();
      m["role"] = "tool";
      m["tool_call_id"] = r.first;
      m["content"] = r.second;
    }
  }
  if (job.followUp && words == "IGNORE") {
    Serial.println("voice: ignored (not meant for the radio)");
    return carryOn(job);
  }
  if (!words.length()) words = done.length() ? done : String("Sorry, I didn't catch that");
  Serial.printf("voice: '%s' after %lu ms, cost %.6f\n", words.c_str(), millis() - started, cost);
  turns.push_back({asked, words});
  if (turns.size() > 6) turns.erase(turns.begin());
  say(words, words.length() > 90 ? 25000 : 8000);
  speak(words);
  // If the radio is about to play through this speaker we can't listen over it; otherwise
  // the microphone stays open for a follow-up.
  String speaker, playing;
  {
    std::lock_guard<std::mutex> g(lock);
    speaker = speakerNow;
    playing = playingNow;
  }
  bool radioHere = false;
  for (auto &a : wanted) {
    if (a.kind == VoiceAction::PLAY) radioHere = (a.speaker.length() ? a.speaker : speaker) == "This speaker";
    if (a.kind == VoiceAction::VOLUME && speaker == "This speaker" && playing.length()) radioHere = true;
    if (a.kind == VoiceAction::STOP) radioHere = false;
  }
  bool listen = !radioHere && !job.text;
  wanted.push_back(VoiceAction{listen ? VoiceAction::LISTEN : VoiceAction::RESUME});
  finish(wanted);
}

static void task(void *) {
  for (;;) {
    Job *job;
    if (xQueueReceive(jobs, &job, portMAX_DELAY)) {
      handle(*job);
      delete job->text;
      delete job;
      busy = false;
    }
  }
}

void voiceBegin() {
  Preferences prefs;
  prefs.begin("voice", true);
  key = prefs.getString("key", "");
  city = prefs.getString("city", DEFAULT_CITY);
  speaking = prefs.getString("speech", speaking);
  speech = (uint8_t *)ps_malloc(SPEECH_BYTES);
  jobs = xQueueCreate(2, sizeof(Job *));
  // Core 1: checking the server's certificate takes seconds, which would trip the watchdog on core 0
  xTaskCreatePinnedToCoreWithCaps(task, "voice", 16384, nullptr, 1, nullptr, 1, MALLOC_CAP_SPIRAM);
}
