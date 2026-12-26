// Three pages (Radio, WiiM, Plex) with a bar to move between them.
#include "ui.h"
#include <lvgl.h>
#include "art.h"
#include "voice.h"
#include "cast.h"
#include "media.h"
#include "config.h"
#include "fonts.h"
#include "player.h"
#include "settings.h"
#include "state.h"
#include "stations.h"
#include "ui_plex.h"
#include "viewer.h"
#include "widgets.h"

enum Page { RADIO, WIIM, PLEX, PAGES };

static lv_obj_t *pages[PAGES], *tabs[PAGES];
static std::vector<lv_obj_t *> stationButtons;
static lv_obj_t *stationGrid, *radioTitle, *radioDetail, *radioVolume, *targetLabel, *pauseLabel;
static lv_obj_t *wiimShade, *art, *wiimName, *wiimTitle, *wiimArtist, *wiimPlay, *devices;
static lv_image_dsc_t artImage;
static uint32_t artSeen, devicesSeen;
static int page = RADIO;
static Speaker target;        // where stations play; no name means this board's speaker
static bool remote() { return target.name.length(); }
static int casting = -1;      // the station sent to another speaker
static lv_obj_t *speakers;

void uiPage(int which) {
  page = which;
  for (int i = 0; i < PAGES; i++) {
    show(pages[i], i == page);
    lv_obj_set_style_bg_color(lv_obj_get_parent(tabs[i]), lv_color_hex(i == page ? ACCENT : BUTTON), 0);
    lv_obj_set_style_text_color(tabs[i], lv_color_hex(i == page ? 0x000000 : 0xFFFFFF), 0);
  }
  show(devices, false);
  show(speakers, false);
  viewerClose();
  plexPageShown(page == PLEX);
  artSeen = ~0u;
}

static void stationPressed(lv_event_t *e) {
  int i = number(e);
  if (!remote()) {
    viewerExpect();
    castQueueEnd();
    return playerStation(i);
  }
  casting = i;
  playerStop();
  castPlay(target, streamUrl(::station(i).url, true), ::station(i).name);
}

static std::vector<Speaker> listed;
static lv_obj_t *banner, *listenBar, *talkLabel, *progress;

// Talk answers the finger at once, but music is only stopped by a deliberate hold
#define HOLD 400
static uint32_t pressedAt, hintUntil;  // hintUntil: explaining the button after a brief touch
static bool talking;
static void talkStart() {
  talking = true;
  playerTalk(true);
  lv_label_set_text(banner, "Listening...");
  show(banner, true);
}
static void talkPressed(lv_event_t *) {
  pressedAt = millis() | 1;
  talking = false;
  lv_label_set_text(banner, playerListenLeft() ? "Keep holding to talk, or let go to finish" : "Keep holding to talk to the radio");
  show(banner, true);
}
static void talkReleased(lv_event_t *) {
  if (!pressedAt) return;
  bool brief = !talking;
  pressedAt = 0;
  if (talking) return playerTalk(false);
  if (brief && playerListenLeft()) {  // a tap ends a conversation
    show(banner, false);
    playerTalk(true), playerTalk(false);
  } else {
    lv_label_set_text(banner, "To talk: hold the button, speak, then let go");
    hintUntil = millis() + 2500;
  }
}

static void voiceApply() {
  VoiceAction a;
  while (voiceNext(a)) {
    if (a.kind == VoiceAction::PLAY) {
      if (a.speaker == "This speaker") target = Speaker{}, castChoose(target);
      else if (a.speaker.length())
        for (auto &s : castSpeakers())
          if (s.name == a.speaker) target = s, castChoose(target);
      casting = -1;
      if (!remote()) viewerExpect(), playerStation(a.station);
      else {
        casting = a.station;
        playerStop();
        castPlay(target, streamUrl(::station(a.station).url, true), ::station(a.station).name);
      }
    } else if (a.kind == VoiceAction::STOP) {
      casting = -1;
      if (remote()) castStop(target);
      playerStop();
    } else if (a.kind == VoiceAction::VOLUME) {
      if (remote()) castVolume(target, a.step);
      else playerVolume(a.step > 0 ? max(1, a.step / 2) : min(-1, a.step / 2));  // 0..30 here
    } else if (a.kind == VoiceAction::RESUME) playerResume();
    else playerListen(a.kind == VoiceAction::RELISTEN);
  }
}

static void fillSpeakers() {
  listed = castSpeakers();
  lv_obj_clean(speakers);
  lv_list_add_text(speakers, "Play on");
  auto row = [](const char *icon, const String &name, int index) {
    lv_obj_t *b = lv_list_add_button(speakers, icon, name.c_str());
    lv_obj_set_style_text_font(b, &font_26, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &lv_font_montserrat_22, 0);  // icons
    lv_obj_add_event_cb(b, [](lv_event_t *e) {
      int i = number(e);
      target = i >= 0 && i < (int)listed.size() ? listed[i] : Speaker{};
      castChoose(target);
      casting = -1;
      if (remote()) playerStop();
      show(speakers, false);
    }, LV_EVENT_CLICKED, (void *)(intptr_t)index);
  };
  row(LV_SYMBOL_AUDIO, "This speaker", -1);
  for (size_t i = 0; i < listed.size(); i++) row(listed[i].wiim ? LV_SYMBOL_WIFI : LV_SYMBOL_VOLUME_MAX, listed[i].name, i);
}

static void fillStations() {
  lv_obj_clean(stationGrid);
  lv_obj_scroll_to_y(stationGrid, 0, LV_ANIM_OFF);
  stationButtons.clear();
  for (int i = 0; i < stationCount(); i++) {
    Station st = ::station(i);
    const lv_image_dsc_t *logo = stationLogo(st.logo);
    lv_obj_t *l = button(stationGrid, 8 + (i % 3) * 156, 4 + (i / 3) * 134, 148, 128, "", &font_16, stationPressed, i);
    lv_obj_t *b = lv_obj_get_parent(l);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_width(l, 138);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, st.name.c_str());
    if (logo) {
      lv_obj_set_height(l, lv_font_get_line_height(&font_16));
      lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -4);
      lv_obj_t *picture = lv_image_create(b);
      lv_image_set_src(picture, logo);
      lv_obj_align(picture, LV_ALIGN_TOP_MID, 0, 5);
    } else {  // no picture: the name fills the tile
      lv_obj_set_style_text_font(l, &font_26, 0);
      lv_obj_set_height(l, lv_font_get_line_height(&font_26) * 3);
      lv_obj_center(l);
    }
    stationButtons.push_back(b);
  }
}

static void buildRadio(lv_obj_t *p) {
  // a grid of logos that scrolls up and down
  lv_obj_t *grid = stationGrid = box(p, 0, 0, SCREEN_SIZE, 272);
  lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(grid, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_style_bg_color(grid, lv_color_hex(0x8A909C), LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(grid, LV_OPA_COVER, LV_PART_SCROLLBAR);
  lv_obj_set_style_width(grid, 5, LV_PART_SCROLLBAR);
  fillStations();
  radioTitle = label(p, &font_26, 0xFFFFFF, 12, 278, 456);
  radioDetail = label(p, &lv_font_montserrat_18, GREY, 12, 312, 456);
  button(p, 8, 346, 84, 64, LV_SYMBOL_STOP, &lv_font_montserrat_28, [](lv_event_t *) {
    casting = -1;
    if (remote()) castStop(target);
    else playerStop();
  });
  button(p, 98, 346, 72, 64, LV_SYMBOL_MINUS, &lv_font_montserrat_28, [](lv_event_t *) {
    if (remote()) castVolume(target, -2);
    else playerVolume(-2);
  });
  radioVolume = label(p, &lv_font_montserrat_22, GREY, 172, 366, 54);
  lv_obj_set_style_text_align(radioVolume, LV_TEXT_ALIGN_CENTER, 0);
  button(p, 228, 346, 72, 64, LV_SYMBOL_PLUS, &lv_font_montserrat_28, [](lv_event_t *) {
    if (remote()) castVolume(target, 2);
    else playerVolume(2);
  });
  targetLabel = button(p, 306, 346, 166, 64, "This speaker", &lv_font_montserrat_18, [](lv_event_t *) {
    fillSpeakers();
    show(speakers, true);
    send(CMD_SCAN);
    castSearch();
  });
  lv_label_set_long_mode(targetLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_width(targetLabel, 150);
  lv_obj_set_style_text_align(targetLabel, LV_TEXT_ALIGN_CENTER, 0);
  speakers = lv_list_create(lv_screen_active());  // shared with the Plex page
  lv_obj_set_size(speakers, 440, 400);
  lv_obj_set_pos(speakers, 20, 8);
  show(speakers, false);
}

static void buildWiim(lv_obj_t *p) {
  art = lv_image_create(p);
  lv_obj_set_pos(art, 0, -30);
  wiimShade = box(p, 0, 0, SCREEN_SIZE, 418);
  lv_obj_remove_flag(wiimShade, LV_OBJ_FLAG_CLICKABLE);
  shade(wiimShade, 214, 418);
  wiimName = button(p, 90, 8, 300, 46, "WiiM", &lv_font_montserrat_20, [](lv_event_t *) {
    devicesSeen = ~0u;
    show(devices, true);
    send(CMD_SCAN);
  });
  wiimTitle = label(p, &font_34, 0xFFFFFF, 12, 242, 456);
  wiimArtist = label(p, &font_26, GREY, 12, 286, 456);
  lv_obj_set_style_text_align(wiimTitle, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_align(wiimArtist, LV_TEXT_ALIGN_CENTER, 0);
  button(p, 8, 340, 72, 72, LV_SYMBOL_MINUS, &lv_font_montserrat_28, [](lv_event_t *) {
    int v;
    { std::lock_guard<std::mutex> g(state.lock); v = state.volume = max(0, state.volume - 2); state.volumeSetAt = millis(); }
    send(CMD_VOLUME, v);
  });
  button(p, 92, 340, 90, 72, LV_SYMBOL_PREV, &lv_font_montserrat_28, [](lv_event_t *) { send(CMD_PREV); });
  wiimPlay = button(p, 188, 340, 104, 72, LV_SYMBOL_PLAY, &lv_font_montserrat_36, [](lv_event_t *) { send(CMD_TOGGLE); });
  button(p, 298, 340, 90, 72, LV_SYMBOL_NEXT, &lv_font_montserrat_28, [](lv_event_t *) { send(CMD_NEXT); });
  button(p, 400, 340, 72, 72, LV_SYMBOL_PLUS, &lv_font_montserrat_28, [](lv_event_t *) {
    int v;
    { std::lock_guard<std::mutex> g(state.lock); v = state.volume = min(100, state.volume + 2); state.volumeSetAt = millis(); }
    send(CMD_VOLUME, v);
  });
  devices = lv_list_create(p);
  lv_obj_set_size(devices, 440, 350);
  lv_obj_set_pos(devices, 20, 60);
  show(devices, false);
}

static void fillDevices() {
  std::vector<Device> found;
  bool searching;
  {
    std::lock_guard<std::mutex> g(state.lock);
    found = state.devices;
    searching = state.searching;
  }
  lv_obj_clean(devices);
  lv_list_add_text(devices, searching ? "Searching..." : "Choose a WiiM");
  for (size_t i = 0; i < found.size(); i++) {
    lv_obj_t *b = lv_list_add_button(devices, found[i].playing ? LV_SYMBOL_PLAY : nullptr, found[i].name.c_str());
    lv_obj_set_style_text_font(b, &font_26, 0);
    if (found[i].playing) lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &lv_font_montserrat_22, 0);
    lv_obj_add_event_cb(b, [](lv_event_t *e) {
      String uuid;
      { std::lock_guard<std::mutex> g(state.lock); if (number(e) < (int)state.devices.size()) uuid = state.devices[number(e)].uuid; }
      send(CMD_SELECT, 0, uuid.c_str());
      show(devices, false);
    }, LV_EVENT_CLICKED, (void *)i);
  }
  lv_obj_t *close = lv_list_add_button(devices, LV_SYMBOL_CLOSE, "Close");
  lv_obj_add_event_cb(close, [](lv_event_t *) { show(devices, false); }, LV_EVENT_CLICKED, nullptr);
}

// The page buttons share the bar, leaving out whatever is switched off
void uiSpeakers() {
  fillSpeakers();
  show(speakers, true);
  lv_obj_move_foreground(speakers);
  send(CMD_SCAN);
  castSearch();
}

void uiLayout() {
  int count = 0;
  for (int i = 0; i < PAGES; i++) count += options.page[i];
  int width = ((options.talk ? 346 : 464) - (count - 1) * 8) / count, x = 8;
  for (int i = 0; i < PAGES; i++) {
    lv_obj_t *tab = lv_obj_get_parent(tabs[i]);
    show(tab, options.page[i]);
    if (!options.page[i]) continue;
    lv_obj_set_pos(tab, x, 422);
    lv_obj_set_width(tab, width);
    x += width + 8;
  }
  show(lv_obj_get_parent(talkLabel), options.talk);
  if (!options.page[page])
    for (int i = PAGES - 1; i >= 0; i--)
      if (options.page[i]) page = i;
  uiPage(page);
}

void uiBegin() {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  for (int i = 0; i < PAGES; i++) pages[i] = box(screen, 0, 0, SCREEN_SIZE, 418);
  buildRadio(pages[RADIO]);
  buildWiim(pages[WIIM]);
  plexPageBuild(pages[PLEX]);
  const char *names[PAGES] = {"Radio", "WiiM", "Plex"};
  for (int i = 0; i < PAGES; i++)
    tabs[i] = button(screen, 8 + i * 118, 422, 110, 52, names[i], &lv_font_montserrat_22,
                     [](lv_event_t *e) { uiPage(number(e)); }, i);
  // hold to talk
  talkLabel = button(screen, 362, 422, 110, 52, "Hold to talk", &lv_font_montserrat_16, [](lv_event_t *) {});
  lv_obj_t *talk = lv_obj_get_parent(talkLabel);
  listenBar = box(screen, 0, 414, SCREEN_SIZE, 5);  // shrinks while a follow-up is welcome
  lv_obj_set_style_bg_color(listenBar, lv_color_hex(0x35C46A), 0);
  lv_obj_set_style_bg_opa(listenBar, LV_OPA_COVER, 0);
  show(listenBar, false);
  lv_obj_set_style_bg_color(talk, lv_color_hex(0x8A2B2B), 0);
  lv_obj_set_style_bg_color(talk, lv_color_hex(0xE53935), LV_STATE_PRESSED);
  lv_obj_add_event_cb(talk, talkPressed, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(talk, talkReleased, LV_EVENT_RELEASED, nullptr);
  lv_obj_add_event_cb(talk, talkReleased, LV_EVENT_PRESS_LOST, nullptr);
  viewerBuild();  // under the settings and the voice banner
  progress = box(lv_layer_top(), 0, 0, 0, 4);  // how far into the track
  lv_obj_set_style_bg_color(progress, lv_color_hex(0x35C46A), 0);
  lv_obj_set_style_bg_opa(progress, LV_OPA_COVER, 0);
  lv_obj_remove_flag(progress, LV_OBJ_FLAG_CLICKABLE);
  settingsBuild();
  banner = lv_label_create(lv_layer_top());
  lv_obj_set_width(banner, 440);
  lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, 120);
  lv_obj_set_style_text_font(banner, &font_26, 0);
  lv_obj_set_style_text_color(banner, lv_color_white(), 0);
  lv_obj_set_style_text_align(banner, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_bg_color(banner, lv_color_hex(0x8A2B2B), 0);
  lv_obj_set_style_bg_opa(banner, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(banner, 18, 0);
  lv_obj_set_style_radius(banner, 14, 0);
  show(banner, false);
  artImage.header.magic = LV_IMAGE_HEADER_MAGIC;
  artImage.header.cf = LV_COLOR_FORMAT_RGB565;
  artImage.header.w = artImage.header.h = SCREEN_SIZE;
  artImage.header.stride = SCREEN_SIZE * 2;
  artImage.data_size = SCREEN_SIZE * SCREEN_SIZE * 2;
  uiLayout();
}

void uiLoop() {
  if (pressedAt && !talking && millis() - pressedAt >= HOLD) talkStart();
  static uint32_t last;
  if (millis() - last < 200) return;
  last = millis();
  voiceApply();
  Playing own = mediaState();
  uint32_t left = playerListenLeft();
  String said = playerHearing() ? String("Listening...") : voiceStatus();
  show(listenBar, left > 0);
  if (left) lv_obj_set_width(listenBar, max(1, (int)(SCREEN_SIZE * (uint64_t)left / 30000)));
  text(talkLabel, left ? "Go on..." : "Hold to talk");
  lv_obj_set_style_bg_color(lv_obj_get_parent(talkLabel), lv_color_hex(left ? 0x1F7A45 : 0x8A2B2B), 0);
  bool hinting = (int32_t)(hintUntil - millis()) > 0 && said.isEmpty();
  if (!pressedAt && !hinting) text(banner, said);
  if (!pressedAt && !hinting) show(banner, said.length() > 0);
  voiceContext(remote() ? target.name : String("This speaker"),
               remote() ? (casting >= 0 ? ::station(casting).name : String("")) : (own.active ? own.title : playerInterrupted()));
  String device, title, artist, artUrl, message, portalName, portalPass, input;
  bool wifi, portal, online, playing;
  int volume;
  uint32_t version;
  {
    std::lock_guard<std::mutex> g(state.lock);
    device = state.device.name;
    title = state.title, artist = state.artist, artUrl = state.artUrl, message = state.message;
    portalName = state.portalName, portalPass = state.portalPass, input = state.source;
    wifi = state.wifi, portal = state.portal, online = state.online, playing = state.playing;
    volume = state.volume, version = state.version;
  }

  // full-screen art, and which picture to fetch
  bool fromWiim = page == WIIM;
  String picture = fromWiim ? (online ? artUrl : String("")) : (own.active ? own.art : String(""));
  { std::lock_guard<std::mutex> g(state.lock); state.viewArt = picture; }
  viewerUpdate(own, fromWiim, picture, fromWiim ? title + "\n" + artist : own.title + "\n" + own.detail,
               fromWiim ? playing : !own.paused);

  {
    uint32_t at = 0, of = 0;
    if (fromWiim && online) {
      std::lock_guard<std::mutex> g(state.lock);
      of = state.length;
      at = state.position + (playing ? millis() - state.positionAt : 0);
    } else if (!fromWiim && own.active && own.station < 0)
      at = own.seconds, of = own.length;
    int width = of ? (int)(SCREEN_SIZE * (uint64_t)min(at, of) / of) : 0;
    if (width != lv_obj_get_width(progress)) lv_obj_set_width(progress, width);
  }

  // radio
  static uint32_t stationsSeen = stationsVersion();
  if (stationsVersion() != stationsSeen) {
    stationsSeen = stationsVersion();
    casting = -1;
    fillStations();
  }
  for (int i = 0; i < (int)stationButtons.size(); i++)
    lv_obj_set_style_bg_color(stationButtons[i], lv_color_hex((remote() ? casting : own.station) == i ? 0x6A5200 : BUTTON), 0);
  if (portal) {
    text(radioTitle, "Join Wi-Fi: " + portalName);
    text(radioDetail, "Password " + portalPass);
  } else if (!wifi) {
    text(radioTitle, message);
    text(radioDetail, "");
  } else if (remote()) {
    String problem = castMessage();
    text(radioTitle, problem.length() ? problem : casting >= 0 ? ::station(casting).name : String("Choose a station"));
    text(radioDetail, casting >= 0 ? "on " + target.name : String(""));
  } else {
    text(radioTitle, own.failed ? "Couldn't play " + own.title : own.active ? own.title : String("Choose a station"));
    text(radioDetail, own.active ? own.detail : String(""));
  }
  text(radioVolume, !remote() ? String(own.volume) : castLevel() >= 0 ? String(castLevel()) : String(""));
  text(targetLabel, remote() ? target.name : String("This speaker"));
  // speakers found since the list opened
  static uint32_t checked;
  if (!lv_obj_has_flag(speakers, LV_OBJ_FLAG_HIDDEN) && millis() - checked > 1500) {
    checked = millis();
    if (castSpeakers().size() != listed.size()) fillSpeakers();
  }

  // WiiM
  text(wiimName, device.length() ? device : String("Find a WiiM"));
  text(wiimTitle, !online ? message : title.length() ? title : input.length() ? input : String("Nothing playing"));
  text(wiimArtist, artist);
  text(wiimPlay, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
  if (!lv_obj_has_flag(devices, LV_OBJ_FLAG_HIDDEN) && devicesSeen != version) {
    static uint32_t drawn;
    if (devicesSeen == ~0u || millis() - drawn > 1500) { fillDevices(); drawn = millis(); devicesSeen = version; }
  }
  uint32_t generation;
  const uint16_t *pixels = artPixels(generation);
  bool mine = fromWiim && pixels && artIsFor(picture);
  show(art, mine);
  show(wiimShade, mine);
  if (mine && generation != artSeen) {
    artSeen = generation;
    artImage.data = (const uint8_t *)pixels;
    lv_image_cache_drop(&artImage);
    lv_image_set_src(art, &artImage);
    lv_obj_invalidate(art);
  }

  plexPageUpdate(own);
}
