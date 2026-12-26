#include "viewer.h"
#include "art.h"
#include "config.h"
#include "fonts.h"
#include "settings.h"
#include "widgets.h"
#include "media.h"

enum Mode { CLOSED, DETAILS, BARE };
static Mode mode = CLOSED;
static lv_obj_t *view, *image, *details, *title, *artist, *pauseLabel, *prev, *next;
static lv_image_dsc_t picture_;
static uint32_t since, drawn;
static String lastTrack;
static bool wiim, available;
static uint32_t expectedAt;  // when something was chosen to play

void viewerClose() { mode = CLOSED; if (view) show(view, false); }
void viewerExpect() { expectedAt = millis() | 1; }
void viewerOpen() {
  if (!available) return;
  mode = DETAILS;
  since = millis();
}

void viewerBuild() {
  view = box(lv_layer_top(), 0, 0, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_set_style_bg_color(view, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
  lv_obj_add_flag(view, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(view, [](lv_event_t *) {
    if (mode != BARE) return;
    mode = wiim ? CLOSED : DETAILS;
    since = millis();
  }, LV_EVENT_CLICKED, nullptr);
  image = lv_image_create(view);
  details = box(view, 0, 0, SCREEN_SIZE, 418);  // leaves the page buttons showing below
  lv_obj_remove_flag(details, LV_OBJ_FLAG_CLICKABLE);
  shade(details, 214, 418);
  title = label(details, &font_34, 0xFFFFFF, 12, 242, 456);
  artist = label(details, &font_26, GREY, 12, 286, 456);
  lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_align(artist, LV_TEXT_ALIGN_CENTER, 0);
  button(details, 8, 8, 130, 46, LV_SYMBOL_LEFT "  Browse", &lv_font_montserrat_18, [](lv_event_t *) { viewerClose(); });
  button(details, 8, 340, 72, 72, LV_SYMBOL_MINUS, &lv_font_montserrat_28, [](lv_event_t *) { mediaVolume(-2); });
  prev = button(details, 92, 340, 90, 72, LV_SYMBOL_PREV, &lv_font_montserrat_28, [](lv_event_t *) { mediaSkip(-1); });
  pauseLabel = button(details, 188, 340, 104, 72, LV_SYMBOL_PAUSE, &lv_font_montserrat_36, [](lv_event_t *) { mediaToggle(); });
  next = button(details, 298, 340, 90, 72, LV_SYMBOL_NEXT, &lv_font_montserrat_28, [](lv_event_t *) { mediaSkip(1); });
  button(details, 400, 340, 72, 72, LV_SYMBOL_PLUS, &lv_font_montserrat_28, [](lv_event_t *) { mediaVolume(2); });
  picture_.header.magic = LV_IMAGE_HEADER_MAGIC;
  picture_.header.cf = LV_COLOR_FORMAT_RGB565;
  picture_.header.w = picture_.header.h = SCREEN_SIZE;
  picture_.header.stride = SCREEN_SIZE * 2;
  picture_.data_size = SCREEN_SIZE * SCREEN_SIZE * 2;
  show(view, false);
}

void viewerUpdate(const Playing &own, bool fromWiim, const String &picture, const String &track, bool playing) {
  uint32_t idle = lv_display_get_inactive_time(nullptr);
  if (fromWiim != wiim || track != lastTrack) {
    // a new track shows its details again, unless someone is busy browsing
    bool first = lastTrack.length() <= 1;
    since = millis();
    lastTrack = track;
    wiim = fromWiim;
    if (wiim) mode = CLOSED;
    else if (mode != CLOSED || idle > 3000 || first) mode = DETAILS;
  }
  if (expectedAt && millis() - expectedAt > 15000) expectedAt = 0;
  if (expectedAt && !fromWiim && picture.length() && playing) {
    mode = DETAILS;
    since = millis();
    expectedAt = 0;
  }
  available = picture.length() > 0;
  if (!available) {
    lastTrack = "";
    return viewerClose();
  }
  uint32_t generation;
  const uint16_t *pixels = artPixels(generation);
  bool ready = pixels && artIsFor(picture);
  if (ready && playing && options.quiet && min(idle, millis() - since) > options.quiet * 1000u) mode = BARE;
  else if (mode == BARE && !playing) mode = wiim ? CLOSED : DETAILS;

  if (mode == CLOSED || (!ready && mode == BARE)) return show(view, false);
  show(image, ready);  // the details appear at once; the picture follows
  if (ready && generation != drawn) {
    drawn = generation;
    picture_.data = (const uint8_t *)pixels;
    lv_image_cache_drop(&picture_);
    lv_image_set_src(image, &picture_);
    lv_obj_invalidate(image);
  }
  static Mode laidOut = CLOSED;
  if (mode != laidOut) {  // only when it changes: setting a position redraws the whole picture
    laidOut = mode;
    lv_obj_set_pos(image, 0, mode == BARE ? 0 : -30);
    lv_obj_set_height(view, mode == BARE ? SCREEN_SIZE : 418);
  }
  show(details, mode == DETAILS);
  if (mode == DETAILS) {
    bool radio = own.station >= 0;
    int dash = own.detail.indexOf(" - ");
    // a station's title is its name; its detail is the song, as "Artist - Title"
    text(title, !radio ? own.title : dash > 0 ? own.detail.substring(dash + 3) : own.detail);
    text(artist, !radio ? own.detail : dash > 0 ? own.detail.substring(0, dash) + "  \xE2\x80\xA2  " + own.title : own.title);
    show(lv_obj_get_parent(prev), !radio);
    show(lv_obj_get_parent(next), !radio);
    text(pauseLabel, own.paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
  }
  show(view, true);
}
