// Settings, pulled down from the top of the screen.
#pragma once

struct Options {
  bool page[3] = {true, true, true};  // Radio, WiiM, Plex
  bool talk = true;
  int quiet = 10;
  int light = 55;             // backlight, percent
  bool correct = true;        // flatten the board speaker's peaks
  bool high = false;          // higher bitrate streams, for a better speaker
  int bass = 4, mid = 0, treble = 4;   // dB, this board's speaker only
  int turn = 0;    // quarter turns of the screen, so the buttons can be on any side  // seconds before album art fills the screen; 0 = never
};
extern Options options;

void settingsLoad();
void settingsBuild();
void settingsOpen();
void settingsApplyTurn();
