// The Plex page: a library browsed by albums, artists, genres, years or decades,
// with a screen for each album and artist, and what's playing along the bottom.
#include "ui_plex.h"
#include <map>
#include "config.h"
#include "fonts.h"
#include "plex.h"
#include "viewer.h"
#include "ui.h"
#include "widgets.h"
#include "media.h"

#define GRID 30  // tiles on a page; matches the page size in plex.cpp

static lv_obj_t *heading, *codeLabel, *list, *title, *detail, *pauseLabel;
static lv_obj_t *viewLabel, *sortLabel, *lettersButton, *libraryButton, *menu, *letters;
static lv_obj_t *coverViews[GRID], *picture, *speakerLabel;
static lv_image_dsc_t coverImages[GRID], pictureImage;
static PlexState plex;  // as last drawn
static uint32_t seen, drawn;
static std::map<uint32_t, int> places;  // how far down each screen was

// ---- menus ---------------------------------------------------------------

static void hideMenus() {
  show(menu, false);
  show(letters, false);
}

static lv_obj_t *menuRow(const String &name, bool current, lv_event_cb_t picked, int value) {
  lv_obj_t *b = lv_list_add_button(menu, nullptr, name.c_str());
  lv_obj_set_style_text_font(b, &font_26, 0);
  if (current) lv_obj_set_style_text_color(b, lv_color_hex(ACCENT), 0);
  lv_obj_add_event_cb(b, picked, LV_EVENT_CLICKED, (void *)(intptr_t)value);
  return b;
}

// True if the menu was already open, and is now shut
static bool openMenu(const char *name) {
  static const char *open;
  bool same = open == name && !lv_obj_has_flag(menu, LV_OBJ_FLAG_HIDDEN);
  hideMenus();
  if (same) return true;
  open = name;
  lv_obj_clean(menu);
  lv_obj_scroll_to_y(menu, 0, LV_ANIM_OFF);
  lv_list_add_text(menu, name);
  show(menu, true);
  return false;
}

static void viewPressed(lv_event_t *) {
  if (plex.canBack) {
    hideMenus();
    return plexBack();
  }
  if (openMenu("Browse by")) return;
  for (int i = 0; i < VIEWS; i++)
    menuRow(VIEW_NAMES[i], i == plex.view, [](lv_event_t *e) {
      hideMenus();
      places.clear();
      plexView(number(e));
    }, i);
}

static void sortPressed(lv_event_t *) {
  if (openMenu("Sort by")) return;
  for (int i = 0; i < plexSortCount(plex.view); i++)
    menuRow(plexSortName(plex.view, i), i == plex.sort, [](lv_event_t *e) {
      hideMenus();
      plexSort(number(e));
    }, i);
}

static void libraryPressed(lv_event_t *) {
  if (openMenu("Play from")) return;
  for (size_t i = 0; i < plex.sources.size(); i++)
    menuRow(plex.sources[i], (int)i == plex.source, [](lv_event_t *e) {
      hideMenus();
      places.clear();
      plexChoose(number(e));
    }, i);
}

static void lettersPressed(lv_event_t *) {
  bool open = !lv_obj_has_flag(letters, LV_OBJ_FLAG_HIDDEN);
  hideMenus();
  if (open) return;
  lv_obj_clean(letters);
  lv_obj_scroll_to_y(letters, 0, LV_ANIM_OFF);
  for (size_t i = 0; i < plex.letters.size(); i++)
    button(letters, 10 + (i % 6) * 71, 10 + (i / 6) * 62, 64, 56, plex.letters[i].letter.c_str(), &font_26, [](lv_event_t *e) {
      hideMenus();
      places.erase(plex.screen.id);
      plexJump(plex.screen.id, number(e));
    }, plex.letters[i].offset);
  show(letters, true);
}

// ---- what's listed -------------------------------------------------------

static lv_obj_t *words(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const String &value, int x, int y, int w, int lines) {
  lv_obj_t *l = label(parent, font, color, x, y, w);
  lv_obj_set_height(l, lv_font_get_line_height(font) * lines);
  lv_label_set_text(l, value.c_str());
  return l;
}

// A cover, or an artist's picture, with its names underneath
static void tile(lv_obj_t *parent, int i, int top) {
  const PlexItem &item = plex.screen.items[i];
  lv_obj_t *l = button(parent, 8 + (i % 3) * 156, top + (i / 3) * 184, 148, 178, "", &font_16,
                       [](lv_event_t *e) {
                         places[plex.screen.id] = lv_obj_get_scroll_y(list);
                         plexItem(plex.screen.id, number(e));
                       }, i);
  lv_obj_t *b = lv_obj_get_parent(l);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_delete(l);
  coverViews[i] = lv_image_create(b);
  lv_obj_set_size(coverViews[i], COVER, COVER);
  lv_obj_set_pos(coverViews[i], 10, 5);
  lv_obj_set_style_bg_color(coverViews[i], lv_color_hex(0x161A21), 0);  // until its picture arrives
  lv_obj_set_style_bg_opa(coverViews[i], LV_OPA_COVER, 0);
  bool alone = item.subtitle.isEmpty();  // an artist's name may run to two lines
  lv_obj_t *name = words(b, &font_16, 0xFFFFFF, item.title, 4, 136, 140, alone ? 2 : 1);
  lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
  if (!alone) lv_obj_set_style_text_align(words(b, &font_16, GREY, item.subtitle, 4, 155, 140, 1), LV_TEXT_ALIGN_CENTER, 0);
}

// Previous and next, under a list too long for one page
static void pager(lv_obj_t *parent, int y) {
  const PlexScreen &s = plex.screen;
  if (s.offset > 0)
    button(parent, 8, y, 226, 56, LV_SYMBOL_LEFT "  Previous", &lv_font_montserrat_20, [](lv_event_t *) {
      places.erase(plex.screen.id);
      plexMore(plex.screen.id, -1);
    });
  if (s.offset + (int)s.items.size() < s.total)
    button(parent, 246, y, 226, 56, "Next  " LV_SYMBOL_RIGHT, &lv_font_montserrat_20, [](lv_event_t *) {
      places.erase(plex.screen.id);
      plexMore(plex.screen.id, 1);
    });
}

static lv_obj_t *plain(lv_obj_t *parent) {
  lv_obj_t *o = box(parent, 0, 0, 480, 0);
  lv_obj_set_height(o, LV_SIZE_CONTENT);
  return o;
}

static void buildTiles(lv_obj_t *parent) {
  lv_obj_t *area = plain(parent);
  int count = min((int)plex.screen.items.size(), GRID);
  for (int i = 0; i < count; i++) tile(area, i, 2);
  pager(area, 2 + ((count + 2) / 3) * 184);
}

static void buildGroups(lv_obj_t *parent) {
  lv_obj_t *area = plain(parent);
  bool numbers = plex.view != VIEW_GENRES;
  int across = numbers ? 4 : 2, width = numbers ? 112 : 226;
  int count = min((int)plex.screen.items.size(), GRID);
  for (int i = 0; i < count; i++) {
    lv_obj_t *l = button(area, 8 + (i % across) * (width + (numbers ? 5 : 12)), 2 + (i / across) * 62, width, 56,
                         plex.screen.items[i].title.c_str(), &font_16, [](lv_event_t *e) {
                           places[plex.screen.id] = lv_obj_get_scroll_y(list);
                           plexItem(plex.screen.id, number(e));
                         }, i);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, width - 12, lv_font_get_line_height(&font_16));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
  }
  pager(area, 2 + ((count + across - 1) / across) * 62);
}

static lv_obj_t *aboutPicture(lv_obj_t *parent) {
  lv_obj_t *o = lv_image_create(parent);
  lv_obj_set_size(o, PICTURE, PICTURE);
  lv_obj_set_pos(o, 8, 4);
  lv_obj_set_style_bg_color(o, lv_color_hex(0x161A21), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  return o;
}

// A few lines of the review or biography; tap for the rest
static void story(lv_obj_t *parent, const String &value, int lines) {
  if (value.isEmpty()) return;
  lv_obj_t *holder = plain(parent);
  lv_obj_t *l = lv_label_create(holder);
  lv_obj_set_style_text_font(l, &font_16, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(0xD8DCE3), 0);
  lv_obj_set_pos(l, 12, 4);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_size(l, 456, lv_font_get_line_height(&font_16) * lines);
  lv_label_set_text(l, value.c_str());
  lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(l, [](lv_event_t *e) {
    lv_obj_t *o = (lv_obj_t *)lv_event_get_target(e);
    lv_label_set_long_mode(o, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(o, LV_SIZE_CONTENT);
    lv_label_set_text(o, plex.screen.summary.c_str());
  }, LV_EVENT_CLICKED, nullptr);
}

static void buildAlbum(lv_obj_t *parent) {
  const PlexScreen &s = plex.screen;
  lv_obj_t *head = box(parent, 0, 0, 480, 188);
  picture = aboutPicture(head);
  words(head, &font_26, 0xFFFFFF, s.about.title, 196, 2, 276, 2);
  lv_obj_t *artist = words(head, &font_16, ACCENT, s.about.subtitle + "  >", 196, 64, 276, 1);
  lv_obj_add_flag(artist, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(artist, 10);
  lv_obj_add_event_cb(artist, [](lv_event_t *) {
    places[plex.screen.id] = lv_obj_get_scroll_y(list);
    plexArtist(plex.screen.id);
  }, LV_EVENT_CLICKED, nullptr);
  words(head, &font_16, GREY, s.facts, 196, 88, 276, 2);
  lv_obj_t *play = lv_obj_get_parent(button(head, 196, 132, 150, 48, LV_SYMBOL_PLAY "  Play", &lv_font_montserrat_20,
                                            [](lv_event_t *) { viewerExpect(); plexPlay(plex.screen.id, 0); }));
  lv_obj_set_style_bg_color(play, lv_color_hex(0x1F7A45), 0);
  speakerLabel = button(head, 354, 132, 118, 48, "", &lv_font_montserrat_16, [](lv_event_t *) { uiSpeakers(); });
  lv_label_set_long_mode(speakerLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_size(speakerLabel, 108, lv_font_get_line_height(&lv_font_montserrat_16));
  lv_obj_set_style_text_align(speakerLabel, LV_TEXT_ALIGN_CENTER, 0);
  story(parent, s.summary, 3);
  lv_obj_t *tracks = plain(parent);
  for (size_t i = 0; i < s.tracks.size() && i < 150; i++) {
    const PlexTrack &t = s.tracks[i];
    lv_obj_t *l = button(tracks, 8, 8 + i * 46, 464, 42, "", &font_16,
                         [](lv_event_t *e) { viewerExpect(); plexPlay(plex.screen.id, number(e)); }, i);
    lv_obj_t *b = lv_obj_get_parent(l);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_delete(l);
    int y = (42 - lv_font_get_line_height(&font_16)) / 2;
    words(b, &font_16, 0xFFFFFF, String(i + 1) + "   " + t.title, 10, y, 380, 1);
    char length[12];
    snprintf(length, sizeof(length), "%d:%02d", t.seconds / 60, t.seconds % 60);
    lv_obj_set_style_text_align(words(b, &font_16, GREY, length, 394, y, 60, 1), LV_TEXT_ALIGN_RIGHT, 0);
  }
}

static void buildArtist(lv_obj_t *parent) {
  const PlexScreen &s = plex.screen;
  lv_obj_t *head = box(parent, 0, 0, 480, 188);
  picture = aboutPicture(head);
  words(head, &font_26, 0xFFFFFF, s.about.title, 196, 10, 276, 3);
  words(head, &font_16, GREY, s.facts, 196, 110, 276, 3);
  story(parent, s.summary, 4);
  lv_obj_t *over = plain(parent);
  words(over, &font_16, ACCENT, s.total == 1 ? String("1 album") : String(s.total) + " albums", 12, 10, 456, 1);
  buildTiles(parent);
}

static void draw() {
  lv_obj_clean(list);
  picture = speakerLabel = nullptr;
  for (auto &view : coverViews) view = nullptr;
  lv_obj_t *content = plain(list);
  lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
  switch (plex.screen.kind) {
    case SCREEN_GRID: buildTiles(content); break;
    case SCREEN_GROUPS: buildGroups(content); break;
    case SCREEN_ALBUM: buildAlbum(content); break;
    case SCREEN_ARTIST: buildArtist(content); break;
  }
  lv_obj_update_layout(list);
  lv_obj_scroll_to_y(list, places.count(plex.screen.id) ? places[plex.screen.id] : 0, LV_ANIM_OFF);
}

static void image(lv_obj_t *view, lv_image_dsc_t &d, const uint16_t *pixels, int side) {
  if (!view || !pixels || lv_image_get_src(view)) return;
  d.header.magic = LV_IMAGE_HEADER_MAGIC;
  d.header.cf = LV_COLOR_FORMAT_RGB565;
  d.header.w = d.header.h = side;
  d.header.stride = side * 2;
  d.data_size = side * side * 2;
  d.data = (const uint8_t *)pixels;
  lv_image_cache_drop(&d);
  lv_image_set_src(view, &d);
}

// ---- the page ------------------------------------------------------------

void plexPageBuild(lv_obj_t *p) {
  viewLabel = button(p, 8, 2, 122, 36, "", &lv_font_montserrat_16, viewPressed);
  sortLabel = button(p, 136, 2, 176, 36, "", &lv_font_montserrat_16, sortPressed);
  lettersButton = lv_obj_get_parent(button(p, 318, 2, 58, 36, "A-Z", &lv_font_montserrat_16, lettersPressed));
  libraryButton = lv_obj_get_parent(button(p, 382, 2, 90, 36, "Library", &lv_font_montserrat_16, libraryPressed));
  heading = label(p, &font_16, ACCENT, 12, 43, 456);
  codeLabel = label(p, &lv_font_montserrat_48, 0xFFFFFF, 0, 140, 480);
  lv_obj_set_style_text_align(codeLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_letter_space(codeLabel, 12, 0);
  list = box(p, 0, 64, SCREEN_SIZE, 278);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_style_bg_color(list, lv_color_hex(0x8A909C), LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_SCROLLBAR);
  lv_obj_set_style_width(list, 5, LV_PART_SCROLLBAR);
  title = label(p, &font_26, 0xFFFFFF, 12, 344, 226);
  detail = label(p, &lv_font_montserrat_16, GREY, 12, 380, 226);
  button(p, 244, 346, 52, 64, LV_SYMBOL_PREV, &lv_font_montserrat_22, [](lv_event_t *) { mediaSkip(-1); });
  pauseLabel = button(p, 300, 346, 56, 64, LV_SYMBOL_PAUSE, &lv_font_montserrat_22, [](lv_event_t *) { mediaToggle(); });
  button(p, 360, 346, 52, 64, LV_SYMBOL_NEXT, &lv_font_montserrat_22, [](lv_event_t *) { mediaSkip(1); });
  button(p, 416, 346, 28, 64, "-", &lv_font_montserrat_28, [](lv_event_t *) { mediaVolume(-2); });
  button(p, 448, 346, 28, 64, "+", &lv_font_montserrat_28, [](lv_event_t *) { mediaVolume(2); });
  lv_obj_t *now = box(p, 0, 342, 240, 76);  // tap what's playing to see it full screen
  lv_obj_add_flag(now, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(now, [](lv_event_t *) { viewerOpen(); }, LV_EVENT_CLICKED, nullptr);
  menu = lv_list_create(p);
  lv_obj_set_size(menu, 440, 370);
  lv_obj_set_pos(menu, 20, 42);
  letters = lv_obj_create(p);
  lv_obj_remove_style_all(letters);
  lv_obj_set_size(letters, 440, 370);
  lv_obj_set_pos(letters, 20, 42);
  lv_obj_set_style_bg_color(letters, lv_color_hex(0x161A21), 0);
  lv_obj_set_style_bg_opa(letters, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(letters, 12, 0);
  hideMenus();
}

void plexPageShown(bool shown) {
  hideMenus();
  if (shown) plexOpen();
}

void plexPageUpdate(const Playing &own) {
  if (plexVersion() != seen) {
    seen = plexVersion();
    plex = plexState();
    const PlexScreen &s = plex.screen;
    bool listed = s.id && plex.code.isEmpty();
    String line = plex.message;
    if (listed && !plex.busy) {
      line = s.title;
      if ((s.kind == SCREEN_GRID || s.kind == SCREEN_GROUPS) && s.total)
        line += "  \xE2\x80\xA2  " + String(s.offset + 1) + "-" + String(s.offset + (int)s.items.size()) + " of " + String(s.total);
    }
    text(heading, line);
    text(codeLabel, plex.code);
    text(viewLabel, plex.canBack ? String(LV_SYMBOL_LEFT "  Back") : String(VIEW_NAMES[plex.view]) + "  " LV_SYMBOL_DOWN);
    show(lv_obj_get_parent(viewLabel), listed);
    bool sortable = listed && s.sortable;
    show(lv_obj_get_parent(sortLabel), sortable);
    if (sortable) text(sortLabel, String(plexSortName(plex.view, plex.sort)) + "  " LV_SYMBOL_DOWN);
    show(lettersButton, listed && !plex.letters.empty() && s.lettered);
    show(libraryButton, plex.linked && !plex.sources.empty());
    show(list, listed);
    if (s.id != drawn) {
      drawn = s.id;
      if (s.id) draw();
      else lv_obj_clean(list);
    }
    if (s.id) {
      for (int i = 0; i < (int)s.items.size() && i < GRID; i++) image(coverViews[i], coverImages[i], s.items[i].cover, COVER);
      image(picture, pictureImage, s.about.cover, PICTURE);
    }
  }
  if (speakerLabel) {
    Speaker other = castChosen();
    String name = other.name.length() ? other.name : String("Speaker " LV_SYMBOL_DOWN);
    static String shown;
    static lv_obj_t *on;
    if (on != speakerLabel || shown != name) lv_label_set_text(speakerLabel, name.c_str()), shown = name, on = speakerLabel;
  }
  text(title, own.count ? own.title : String(""));
  text(detail, own.count ? own.detail : String(""));
  text(pauseLabel, own.paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
}
