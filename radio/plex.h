// Plex: sign in with a code at plex.tv/link, then browse a music or audiobook library.
#pragma once
#include <Arduino.h>
#include <vector>
#include "player.h"

#define COVER 128    // pixels each way, in the grid
#define PICTURE 176  // on an album's or artist's own screen

enum PlexView { VIEW_ALBUMS, VIEW_ARTISTS, VIEW_GENRES, VIEW_YEARS, VIEW_DECADES, VIEWS };
enum ScreenKind { SCREEN_GRID, SCREEN_GROUPS, SCREEN_ALBUM, SCREEN_ARTIST };

struct PlexItem {
  String key, title, subtitle, thumb;
  const uint16_t *cover = nullptr;  // set once it has been fetched
  bool artist = false;
};
struct PlexTrack { String title, artist, codec, part, key, thumb; int seconds = 0, kbps = 0; };
struct PlexLetter { String letter; int offset; };

struct PlexScreen {
  uint32_t id = 0;  // changes whenever what is listed changes
  ScreenKind kind = SCREEN_GRID;
  String title;
  std::vector<PlexItem> items;  // one page of them
  int offset = 0, total = 0;
  PlexItem about;  // the album or artist whose screen this is
  String artistKey, facts, summary;
  std::vector<PlexTrack> tracks;
  bool sortable = false, lettered = false;
};

struct PlexState {
  bool linked = false, busy = false, canBack = false;
  String code, message = "Not signed in";
  std::vector<String> sources;  // "server - library", every music-type library found
  int source = -1, view = VIEW_ALBUMS, sort = 0;
  std::vector<PlexLetter> letters;
  PlexScreen screen;
};

extern const char *const VIEW_NAMES[VIEWS];
int plexSortCount(int view);
const char *plexSortName(int view, int sort);

void plexBegin();
uint32_t plexVersion();  // cheap; take plexState() only when this changes
PlexState plexState();
void plexOpen();  // call when the page is shown
void plexForget();
void plexChoose(int source);  // switch server or library
void plexView(int view);
void plexSort(int sort);
void plexItem(uint32_t screen, int item);  // open an album, artist or group
void plexArtist(uint32_t screen);          // from an album to its artist
void plexPlay(uint32_t screen, int track);
void plexMore(uint32_t screen, int step);  // next or previous page
void plexJump(uint32_t screen, int offset);
void plexBack();
void plexSetAccount(const String &token);  // use an existing plex.tv sign-in
