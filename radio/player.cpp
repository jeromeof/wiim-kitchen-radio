#include "player.h"
#include <Audio.h>
#include <Preferences.h>
#include <mutex>
#include "config.h"
#include "hw.h"
#include "mic.h"
#include "stations.h"
#include "settings.h"
#include "speaker_eq.h"
#include <LittleFS.h>
#include "voice.h"

enum Kind { STATION, QUEUE, TOGGLE, SKIP, STOP, VOLUME, TALK, SAY, RESUME, LISTEN, LISTEN_END };
struct Request { Kind kind; int value; };

static QueueHandle_t requests;
static std::mutex lock;
static Playing now;
static std::vector<Song> songs, incoming;
static volatile bool ended = false;
static uint32_t songStartedAt = 0;  // wall clock the current song started, shifted while paused

static void ask(Kind kind, int value = 0) {
  Request r{kind, value};
  xQueueSend(requests, &r, 0);
}
void playerStation(int station) { ask(STATION, station); }
void playerSetSong(int station, const String &song, const String &art) {
  std::lock_guard<std::mutex> g(lock);
  if (now.station != station) return;
  now.detail = song;
  now.art = art;
}
void playerRemap(int station) {
  std::lock_guard<std::mutex> g(lock);
  if (now.station >= 0) now.station = station;
}
void playerToggle() { ask(TOGGLE); }
void playerSkip(int step) { ask(SKIP, step); }
void playerStop() { ask(STOP); }
void playerVolume(int step) { ask(VOLUME, step); }
static const int16_t *saying;
static size_t sayingCount;
void playerTalk(bool held, bool send) { ask(TALK, held ? 1 : send ? 0 : -1); }
void playerSay(const int16_t *samples, size_t count) {
  saying = samples;
  sayingCount = count;
  ask(SAY);
}
// A tone rising from 60 Hz to 16 kHz over 16 seconds, kept as a file so it passes through the tone controls
static bool makeSweep() {
  const int RATE = 48000, SECONDS = 16, BLOCK = 2048;
  const uint32_t bytes = RATE * SECONDS * 2;
  File f = LittleFS.open("/sweep.wav", "r");
  if (f && f.size() == bytes + 44) return true;
  f.close();
  f = LittleFS.open("/sweep.wav", "w");
  if (!f) return false;
  uint32_t header[11] = {0x46464952, bytes + 36, 0x45564157, 0x20746d66, 16, 0x00010001, RATE, RATE * 2, 0x00100002, 0x61746164, bytes};
  f.write((const uint8_t *)header, 44);
  static int16_t block[BLOCK];
  const double span = log(16000.0 / 60);
  for (uint32_t i = 0; i < RATE * SECONDS;) {
    int n = 0;
    for (; n < BLOCK && i < RATE * SECONDS; n++, i++) {
      double t = (double)i / RATE, phase = 2 * PI * 60 * SECONDS / span * (exp(t / SECONDS * span) - 1);
      double fade = min(1.0, min(t, SECONDS - t) / 0.05);
      block[n] = (int16_t)(11600 * fade * sin(phase));  // -9 dB, leaving room for boosts
    }
    if (f.write((const uint8_t *)block, n * 2) != (size_t)n * 2) return false;
    feedLoopWDT();  // writing it takes a few seconds, the first time only
  }
  return true;
}

void playerSweep() {
  if (makeSweep()) playerQueue({{"Test sweep", "", "/sweep.wav", ""}});
}

void playerResume() { ask(RESUME); }
void playerListen(bool again) { ask(LISTEN, again); }
void playerListenEnd() { ask(LISTEN_END); }
static volatile uint32_t openUntil;  // end of follow-up listening
static volatile bool listening, hearing;
static volatile int waiting = -1;    // station interrupted by talking
uint32_t playerListenLeft() {
  int32_t left = openUntil - millis();
  return listening && left > 0 ? left : 0;
}
bool playerHearing() { return hearing; }
String playerInterrupted() { return waiting >= 0 ? station(waiting).name : String(""); }
void playerQueue(const std::vector<Song> &list, int start) {
  { std::lock_guard<std::mutex> g(lock); incoming = list; }
  ask(QUEUE, start);
}
Playing playerState() {
  std::lock_guard<std::mutex> g(lock);
  Playing p = now;
  if (p.active && p.starting) p.detail = "Connecting...";
  return p;
}

static void heard(Audio::msg_t m) {
  if (m.e == Audio::evt_eof) {
    ended = true;
    Serial.println("player: end of file");  // not the message: it is the URL, with its token
  } else if (m.e == Audio::evt_info && m.msg && (strstr(m.msg, "slow stream") || strstr(m.msg, "Stream lost")))
    Serial.printf("audio: %s\n", m.msg);
  else if (m.e == Audio::evt_streamtitle && m.msg && *m.msg) {
    std::lock_guard<std::mutex> g(lock);
    if (now.station >= 0) now.detail = m.msg;
  } else if (m.e == Audio::evt_log && m.msg) Serial.printf("audio: %s\n", m.msg);
}

static void start(Audio &audio, const String &url) {
  audio.stopSong();
  ended = false;
  amplifier(true);
  {  // some streams take 10 seconds to open, so say so first
    std::lock_guard<std::mutex> g(lock);
    now.active = now.starting = true;
    now.failed = now.paused = false;
  }
  bool ok = url.startsWith("/") ? audio.connecttoFS(LittleFS, url.c_str()) : audio.connecttohost(url.c_str());
  std::lock_guard<std::mutex> g(lock);
  now.active = ok;
  now.failed = !ok;
  now.starting = ok;
  now.paused = false;
  Serial.printf("player: %s '%s'\n", ok ? "playing" : "failed to open", now.title.c_str());  // never the URL: it may hold a token
}

static void startSong(Audio &audio, int index) {
  if (index < 0 || index >= (int)songs.size()) return;
  {
    std::lock_guard<std::mutex> g(lock);
    now.index = index;
    now.count = songs.size();
    now.station = -1;
    now.title = songs[index].title;
    now.detail = songs[index].artist;
    now.art = songs[index].art;
    now.seconds = 0;
    now.length = songs[index].seconds;
  }
  songStartedAt = millis();
  start(audio, songs[index].url);
}

// everything the library plays passes through here on its way out
void audio_process_i2s(int32_t *samples, int16_t frames, bool *) { speakerCorrect(samples, frames); }

static void silence(Audio &audio) {
  audio.stopSong();
  amplifier(false);
  std::lock_guard<std::mutex> g(lock);
  now.active = now.paused = false;
  now.station = -1;
}

static void task(void *) {
  static Audio audio;
  Preferences prefs;
  prefs.begin("player");
  Audio::audio_info_callback = heard;
  audio.setPinout(PIN_I2S_BCLK, PIN_I2S_LRCK, PIN_I2S_DOUT, PIN_I2S_MCLK);
  audio.setOutputSampleRate(Audio::SR_48000);  // the codec is clocked for this
  audio.forceMono(true);                       // one speaker
  audio.setVolumeSteps(VOLUME_STEPS);
  int volume = prefs.getInt("volume", START_VOLUME);
  audio.setVolume(volume);
  { std::lock_guard<std::mutex> g(lock); now.volume = volume; }
  bool mic = micBegin(), talking = false;
  uint32_t talkStarted = 0;
  int paused = -1, song = -1;  // what talking interrupted
  int floorLevel = 0, loud = 0, hush = 0, blocks = 0;
  auto endSession = [&]() {
    if (listening) micStop();
    listening = hearing = false;
    voiceEndSession();
  };
  for (;;) {
    Request r;
    while (xQueueReceive(requests, &r, 0)) {
      Playing p = playerState();
      if (r.kind == STATION || r.kind == QUEUE || r.kind == STOP) {
        paused = song = waiting = -1;
        if (listening) endSession();
      }
      if (r.kind == STATION) {
        songs.clear();
        {
          std::lock_guard<std::mutex> g(lock);
          now.station = r.value;
          now.index = -1;
          now.count = 0;
          now.title = station(r.value).name;
          now.detail = now.art = "";
        }
        start(audio, streamUrl(station(r.value).url, false));
      } else if (r.kind == QUEUE) {
        { std::lock_guard<std::mutex> g(lock); songs = incoming; }
        startSong(audio, r.value);
      } else if (r.kind == TALK && mic) {
        if (r.value > 0 && !talking && !voiceBusy()) {
          bool following = listening;
          if (listening) micStop();
          listening = hearing = false;
          if (p.active && !p.paused) {
            paused = p.station;
            song = p.count ? p.index : -1;
            waiting = paused;
          }
          silence(audio);
          talking = micStart(audio.txChannel());
          talkStarted = millis();
          if (following) openUntil = millis();
        } else if (r.value <= 0 && talking) {
          talking = false;
          micStop();
          size_t count;
          const int16_t *samples = micSamples(count);
          if (r.value < 0) speakerWrite(audio.txChannel(), samples, count, 3);  // a local test: play it back
          else if (millis() - talkStarted < 500) {  // a tap ends the conversation
            endSession();
            ask(RESUME);
          } else voiceRecording(samples, count, false);
        }
      } else if (r.kind == SAY) {
        if (p.active && !p.paused) {  // a typed request: nothing was interrupted by talking
          paused = p.station;
          song = p.count ? p.index : -1;
          waiting = paused;
        }
        silence(audio);
        speakerWrite(audio.txChannel(), saying, sayingCount, 2);
      } else if (r.kind == LISTEN && mic && !talking && !listening) {
        if (!r.value) openUntil = millis() + 30000;
        if ((int32_t)(openUntil - millis()) > 0 && micStart(audio.txChannel())) {
          listening = true;
          hearing = false;
          floorLevel = loud = hush = blocks = 0;
        } else ask(RESUME);
      } else if (r.kind == LISTEN_END && listening) {
        endSession();
        ask(RESUME);
      } else if (r.kind == RESUME) {
        voiceEndSession();
        if (paused >= 0) ask(STATION, paused);
        else if (song >= 0) startSong(audio, song);
        paused = song = waiting = -1;
      } else if (r.kind == TOGGLE && p.active) {
        audio.pauseResume();
        amplifier(p.paused);
        std::lock_guard<std::mutex> g(lock);
        now.paused = !p.paused;
      } else if (r.kind == SKIP && p.count) startSong(audio, constrain(p.index + r.value, 0, p.count - 1));
      else if (r.kind == STOP) silence(audio);
      else if (r.kind == VOLUME) {
        volume = constrain(volume + r.value, 0, VOLUME_STEPS);
        audio.setVolume(volume);
        prefs.putInt("volume", volume);
        std::lock_guard<std::mutex> g(lock);
        now.volume = volume;
      }
    }
    if (talking) {
      micRead();
      if (millis() - talkStarted > MIC_SECONDS * 1000) ask(TALK, 0);
      continue;
    }
    if (listening) {
      int level = micRead();
      if (++blocks < 30) {  // let the end of our own reply die away
        micKeep(0);
        continue;
      }
      int threshold = max(floorLevel * 3, 150);
      if (!hearing) {
        floorLevel = !floorLevel || level < floorLevel ? level : (floorLevel * 199 + level) / 200;
        loud = level > threshold ? loud + 1 : 0;
        if (loud >= 15) {
          hearing = true;
          hush = 0;
        } else {
          micKeep(MIC_RATE / 2);
          if ((int32_t)(millis() - openUntil) > 0) {  // 30 seconds of silence
            endSession();
            ask(RESUME);
          }
        }
      } else {
        hush = level < threshold ? hush + 1 : 0;
        size_t count;
        const int16_t *samples = micSamples(count);
        if (hush > 90 || count >= MIC_RATE * MIC_SECONDS) {
          micStop();
          listening = hearing = false;
          Serial.printf("mic: follow-up, noise floor %d\n", floorLevel);
          voiceRecording(samples, count, true);
        }
      }
      continue;
    }
    static int mid, treble;
    if (mid != options.mid || treble != options.treble) audio.setTone(0, mid = options.mid, treble = options.treble);  // bass is ours, in speaker_eq
    audio.loop();
    {
      int at = audio.getAudioCurrentTime(), of = audio.getAudioFileDuration();
      std::lock_guard<std::mutex> g(lock);
      now.seconds = at;
      if (at > 0) now.starting = false;
      // a converted stream does not know its own length; Plex told us
      now.length = now.index >= 0 && now.index < (int)songs.size() && songs[now.index].seconds ? songs[now.index].seconds : of;
    }
    {
      // Plex transcodes can stop sending without the library's end-of-file event, which left the queue
      // stuck on the last few seconds. If a song with a known length makes no progress and has run past
      // its length (or sits at its end), move on.
      static int lastSeconds = -1;
      static uint32_t lastProgress = 0;
      Playing w = playerState();
      if (w.active && w.index >= 0 && w.count && w.paused) {
        songStartedAt = millis() - (uint32_t)w.seconds * 1000;  // pausing does not count as time played
        lastProgress = millis();
      } else if (w.active && !w.paused && !w.starting && w.index >= 0 && w.count && w.length > 0) {
        // still "running" at its end, so go by the clock and by whether any audio is left to play
        if (w.seconds != lastSeconds || audio.inBufferFilled() > 1600) lastProgress = millis();
        bool stalled = millis() - lastProgress > 4000;  // before the library reconnects
        bool atEnd = w.seconds + 5 >= w.length || millis() - songStartedAt > (uint32_t)(w.length + 10) * 1000;
        if (stalled && atEnd) {
          Serial.println("player: track stalled at its end, moving on");
          lastProgress = millis();
          ended = true;
        }
      } else {
        lastProgress = millis();
      }
      lastSeconds = w.seconds;
    }
    if (ended) {
      ended = false;
      Playing p = playerState();
      if (p.count && p.index + 1 < p.count) startSong(audio, p.index + 1);
      else if (p.count) silence(audio);
    }
    vTaskDelay(1);
  }
}

void playerBegin() {
  requests = xQueueCreate(12, sizeof(Request));
  xTaskCreatePinnedToCore(task, "player", 16384, nullptr, 3, nullptr, 1);
}
