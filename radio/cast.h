// Other speakers a station can be sent to: WiiMs and DLNA renderers. They fetch the stream themselves.
#pragma once
#include <Arduino.h>
#include <vector>
#include "player.h"

struct Speaker {
  String name, ip, control, rendering;  // control/rendering: DLNA service addresses
  bool wiim = false;
};

// The speaker picked on screen; no name means this board's own
void castChoose(const Speaker &speaker);
Speaker castChosen();

// A list of tracks on another speaker, one after the other
void castQueue(const Speaker &speaker, const std::vector<Song> &songs, int start);
void castQueueSkip(int step);
void castQueueToggle();
void castQueueEnd();                // stop it, if there is one
bool castQueueState(Playing &now);  // false if nothing is queued

void castBegin();
void castSearch();                    // look for DLNA speakers again
std::vector<Speaker> castSpeakers();  // WiiMs first, then the others
void castPlay(const Speaker &speaker, const String &url, const String &title);
void castStop(const Speaker &speaker);
void castVolume(const Speaker &speaker, int step);
int castLevel();           // volume of the speaker last asked about, -1 if unknown
String castMessage();      // the last problem, empty if none
