// This board's own speaker. All calls are safe from any task.
#pragma once
#include <Arduino.h>
#include <vector>

struct Song { String title, artist, url, art; int seconds = 0; String original; };  // original: the untouched file, for other speakers

struct Playing {
  bool active = false, paused = false, failed = false;
  String title, detail, art;
  int index = -1, count = 0, volume = 0;
  int seconds = 0, length = 0;  // how far into the track
  int station = -1;  // which station button, if it is one
  bool starting = false;  // asked for, but no sound yet
};

void playerBegin();
void playerStation(int station);
void playerQueue(const std::vector<Song> &songs, int start = 0);
// what a station says it is playing: "Artist - Title" and a cover
void playerSetSong(int station, const String &song, const String &art);
void playerRemap(int station);  // the list was edited: where the playing one is now
void playerToggle();
void playerSkip(int step);
void playerStop();
void playerSweep();  // a 16 second test tone; call from the screen's task
void playerVolume(int step);
void playerTalk(bool held, bool send = true);  // record while held, then pass it to the voice service
void playerSay(const int16_t *samples, size_t count);  // 24 kHz mono speech; must stay unchanged while playing
void playerResume();                                    // carry on with what talking interrupted
void playerListenEnd();                                 // stop waiting for a follow-up and carry on
void playerListen(bool again);                          // open the microphone for a follow-up
uint32_t playerListenLeft();                            // ms of follow-up listening left, 0 if closed
bool playerHearing();                                   // a follow-up is being spoken
String playerInterrupted();                             // the station waiting to carry on
Playing playerState();
