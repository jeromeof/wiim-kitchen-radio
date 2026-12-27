#include "settings.h"
#include <Preferences.h>
#include <WiFi.h>
#include <lvgl.h>
#include "config.h"
#include "fonts.h"
#include "hw.h"
#include "player.h"
#include "ui.h"
#include "widgets.h"

Options options;
static Preferences prefs;
static lv_obj_t *panel, *shows[4], *times[4], *network, *restartLabel, *share, *qr, *address;
static const char *const NAMES[4] = {"Radio", "WiiM", "Plex", "Talk"};
static const int QUIETS[4] = {0, 10, 30, 60};
static const int LIGHTS[4] = {10, 25, 55, 100};
static lv_obj_t *lights[4];
static lv_obj_t *sound, *qualities[2], *correction, *levels[3], *sweepLabel;
static const char *const TONES[3] = {"Bass", "Mid", "Treble"};
static const char *const TONE_KEYS[3] = {"bass", "mid", "treble"};
static int &tone_(int i) { return i == 0 ? options.bass : i == 1 ? options.mid : options.treble; }
static void mark(lv_obj_t *label, bool on);

static bool sweeping() {
  Playing p = playerState();
  return p.active && p.title == "Test sweep";
}

static void closeSound() {
  if (sweeping()) playerStop();
  show(sound, false);
}

static void soundPaint() {
  for (int i = 0; i < 2; i++) mark(qualities[i], options.high == (i == 1));
  mark(correction, options.correct);
  for (int i = 0; i < 3; i++) lv_label_set_text_fmt(levels[i], "%+d dB", tone_(i));
}

static void buildSound() {
  sound = box(panel, 0, 0, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_set_style_bg_color(sound, lv_color_hex(0x10131A), 0);
  lv_obj_set_style_bg_opa(sound, LV_OPA_COVER, 0);
  lv_obj_add_flag(sound, LV_OBJ_FLAG_CLICKABLE);
  lv_label_set_text(label(sound, &font_34, 0xFFFFFF, 16, 14, 300), "Sound");
  button(sound, 404, 10, 64, 52, LV_SYMBOL_CLOSE, &lv_font_montserrat_22, [](lv_event_t *) { closeSound(); });
  lv_label_set_text(label(sound, &font_16, ACCENT, 16, 82, 448), "Stream quality");
  const char *const names[2] = {"Standard", "High"};
  for (int i = 0; i < 2; i++)
    qualities[i] = button(sound, 12 + i * 154, 106, 148, 60, names[i], &lv_font_montserrat_22, [](lv_event_t *e) {
      options.high = number(e) == 1;
      prefs.putBool("high", options.high);
      soundPaint();
    }, i);
  lv_label_set_text(label(sound, &font_16, GREY, 16, 174, 448), "High: from the next play. EQ and tone: this speaker.");
  correction = button(sound, 320, 106, 148, 60, "Speaker EQ", &lv_font_montserrat_20, [](lv_event_t *) {
    options.correct = !options.correct;
    prefs.putBool("correct", options.correct);
    soundPaint();
  });
  for (int i = 0; i < 3; i++) {
    int y = 202 + i * 68;
    lv_label_set_text(label(sound, &font_26, ACCENT, 16, y + 16, 130), TONES[i]);
    for (int up = 0; up < 2; up++)
      button(sound, up ? 368 : 150, y, 100, 60, up ? "+" : "-", &lv_font_montserrat_22, [](lv_event_t *e) {
        int n = number(e);
        int &v = tone_(n / 2);
        v = constrain(v + (n % 2 ? 2 : -2), -12, 12);
        prefs.putInt(TONE_KEYS[n / 2], v);
        soundPaint();
      }, i * 2 + up);
    levels[i] = label(sound, &font_26, 0xFFFFFF, 254, y + 16, 110);
    lv_obj_set_style_text_align(levels[i], LV_TEXT_ALIGN_CENTER, 0);
  }
  sweepLabel = button(sound, 12, 410, 274, 60, "Play a test sweep", &lv_font_montserrat_20, [](lv_event_t *) {
    sweeping() ? playerStop() : playerSweep();
  });
  // what measured best with the board's own speaker
  button(sound, 294, 410, 174, 60, "Recommended", &lv_font_montserrat_20, [](lv_event_t *) {
    options.correct = true;
    options.bass = options.treble = 4;
    options.mid = 0;
    prefs.putBool("correct", true);
    for (int i = 0; i < 3; i++) prefs.putInt(TONE_KEYS[i], tone_(i));
    soundPaint();
  });
  lv_timer_create([](lv_timer_t *) {
    static bool was;
    bool on = sweeping();
    if (on) lv_label_set_text_fmt(sweepLabel, LV_SYMBOL_STOP "  %d Hz", (int)(60 * pow(16000.0 / 60, min(1.0, playerState().seconds / 16.0))));
    else if (was) lv_label_set_text(sweepLabel, "Play a test sweep");
    was = on;
  }, 250, nullptr);
  show(sound, false);
}

void settingsLoad() {
  prefs.begin("ui");
  for (int i = 0; i < 3; i++) options.page[i] = prefs.getBool(NAMES[i], true);
  options.talk = prefs.getBool("Talk", true);
  options.quiet = prefs.getInt("quiet", 10);
  options.turn = prefs.getInt("turn", 0) & 3;
  options.high = prefs.getBool("high", false);
  options.light = prefs.getInt("light", 55);
  screenBrightness(options.light);
  options.correct = prefs.getBool("correct", true);
  options.bass = prefs.getInt("bass", 4);  // a little warmth
  options.mid = prefs.getInt("mid", 0);
  options.treble = prefs.getInt("treble", 4);
}

static void mark(lv_obj_t *label, bool on) {
  lv_obj_set_style_bg_color(lv_obj_get_parent(label), lv_color_hex(on ? 0x1F7A45 : BUTTON), 0);
  lv_obj_set_style_text_color(label, lv_color_hex(on ? 0xFFFFFF : GREY), 0);
}

static void paint() {
  for (int i = 0; i < 4; i++) {
    mark(shows[i], i < 3 ? options.page[i] : options.talk);
    mark(times[i], options.quiet == QUIETS[i]);
    mark(lights[i], options.light == LIGHTS[i]);
  }
}

static void toggled(lv_event_t *e) {
  int i = number(e);
  bool &on = i < 3 ? options.page[i] : options.talk;
  if (i < 3 && on && options.page[0] + options.page[1] + options.page[2] == 1) return;  // one page has to stay
  on = !on;
  prefs.putBool(NAMES[i], on);
  paint();
  uiLayout();
}

void settingsApplyTurn() {
  gfx->setRotation(options.turn);
  lv_obj_invalidate(lv_screen_active());
  lv_obj_invalidate(lv_layer_top());
}

// The address of the web page, as a code a phone's camera can read
static void sharePressed(lv_event_t *) {
  if (WiFi.status() != WL_CONNECTED) {
    lv_label_set_text(network, "Join Wi-Fi first: the Radio tab shows how.");
    return;
  }
  String url = "http://" + WiFi.localIP().toString() + "/";
  lv_qrcode_update(qr, url.c_str(), url.length());
  lv_label_set_text(address, (url + "\nor http://kitchen-radio.local").c_str());
  show(share, true);
}

static void buildShare() {
  share = box(panel, 0, 0, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_set_style_bg_color(share, lv_color_hex(0x10131A), 0);
  lv_obj_set_style_bg_opa(share, LV_OPA_COVER, 0);
  lv_obj_add_flag(share, LV_OBJ_FLAG_CLICKABLE);
  lv_label_set_text(label(share, &font_26, 0xFFFFFF, 16, 20, 370), "Scan with your phone");
  button(share, 404, 10, 64, 52, LV_SYMBOL_CLOSE, &lv_font_montserrat_22, [](lv_event_t *) { show(share, false); });
  lv_obj_t *frame = box(share, 92, 80, 296, 296);  // the white edge scanners need
  lv_obj_set_style_bg_color(frame, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
  qr = lv_qrcode_create(frame);
  lv_qrcode_set_size(qr, 264);
  lv_qrcode_set_dark_color(qr, lv_color_black());
  lv_qrcode_set_light_color(qr, lv_color_white());
  lv_obj_center(qr);
  address = label(share, &lv_font_montserrat_18, 0xFFFFFF, 16, 392, 448);
  lv_obj_set_height(address, 48);
  lv_label_set_long_mode(address, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(address, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(label(share, &font_16, GREY, 16, 448, 448), "Your phone needs to be on the same Wi-Fi.");
  show(share, false);
}

// Nothing on screen takes settings' place: a small handle at the top, and words until they've been opened once
static lv_obj_t *hint;

static void buildHandle() {
  lv_obj_t *handle = box(lv_layer_top(), 216, 6, 48, 5);
  lv_obj_set_style_bg_color(handle, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(handle, LV_OPA_40, 0);
  lv_obj_set_style_radius(handle, 3, 0);
  lv_obj_remove_flag(handle, LV_OBJ_FLAG_CLICKABLE);
  if (prefs.getBool("found", false)) return;
  hint = label(lv_layer_top(), &font_16, 0xFFFFFF, 0, 0, 340);
  lv_label_set_text(hint, "Pull down from the top for settings");
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_bg_color(hint, lv_color_hex(0x1F7A45), 0);
  lv_obj_set_style_bg_opa(hint, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(hint, 10, 0);
  lv_obj_set_style_radius(hint, 10, 0);
  lv_obj_set_pos(hint, 70, 18);
  lv_obj_set_height(hint, LV_SIZE_CONTENT);
}

void settingsBuild() {
  panel = box(lv_layer_top(), 0, 0, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_set_style_bg_color(panel, lv_color_hex(0x10131A), 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);  // nothing underneath is pressed
  lv_label_set_text(label(panel, &font_34, 0xFFFFFF, 16, 14, 300), "Settings");
  button(panel, 404, 10, 64, 52, LV_SYMBOL_CLOSE, &lv_font_montserrat_22, [](lv_event_t *) { show(panel, false); });
  lv_label_set_text(label(panel, &font_16, ACCENT, 16, 76, 448), "Show on the home screen");
  for (int i = 0; i < 4; i++) shows[i] = button(panel, 12 + i * 115, 98, 110, 52, NAMES[i], &lv_font_montserrat_22, toggled, i);
  lv_label_set_text(label(panel, &font_16, ACCENT, 16, 160, 448), "Album art fills the screen after");
  const char *const names[4] = {"Never", "10 s", "30 s", "1 min"};
  for (int i = 0; i < 4; i++)
    times[i] = button(panel, 12 + i * 115, 182, 110, 52, names[i], &lv_font_montserrat_22, [](lv_event_t *e) {
      options.quiet = QUIETS[number(e)];
      prefs.putInt("quiet", options.quiet);
      paint();
    }, i);
  lv_label_set_text(label(panel, &font_16, ACCENT, 16, 244, 448), "Screen brightness");
  const char *const glows[4] = {"Low", "Medium", "High", "Full"};
  for (int i = 0; i < 4; i++)
    lights[i] = button(panel, 12 + i * 115, 266, 110, 52, glows[i], &lv_font_montserrat_22, [](lv_event_t *e) {
      options.light = LIGHTS[number(e)];
      prefs.putInt("light", options.light);
      screenBrightness(options.light);
      paint();
    }, i);
  button(panel, 12, 328, 108, 54, "Sound", &lv_font_montserrat_20, [](lv_event_t *) {
    soundPaint();
    show(sound, true);
  });
  button(panel, 128, 328, 108, 54, "Screen\noff", &lv_font_montserrat_18, [](lv_event_t *) {
    show(panel, false);
    screenPower(false);
  });
  button(panel, 244, 328, 108, 54, "Rotate", &lv_font_montserrat_20, [](lv_event_t *) {
    options.turn = (options.turn + 1) & 3;
    prefs.putInt("turn", options.turn);
    settingsApplyTurn();
  });
  restartLabel = button(panel, 360, 328, 108, 54, "Restart", &lv_font_montserrat_20, [](lv_event_t *) {
    if (String(lv_label_get_text(restartLabel)) == "Restart") return lv_label_set_text(restartLabel, "Tap again");
    ESP.restart();
  });
  button(panel, 12, 390, 456, 46, "Edit stations & Wi-Fi on your phone", &lv_font_montserrat_20, sharePressed);
  network = label(panel, &font_16, GREY, 16, 442, 448);
  lv_label_set_text(label(panel, &font_16, GREY, 16, 462, 448), "Hold the PWR button for 4 seconds to force a restart.");
  buildShare();
  buildSound();
  buildHandle();
  paint();
  show(panel, false);
}

void settingsOpen() {
  if (hint) {
    lv_obj_delete(hint);
    hint = nullptr;
    prefs.putBool("found", true);
  }
  lv_label_set_text(restartLabel, "Restart");
  String info = WiFi.status() == WL_CONNECTED ? "Wi-Fi: " + WiFi.SSID() + "   " + WiFi.localIP().toString() : String("Not on Wi-Fi");
  lv_label_set_text(network, info.c_str());
  show(share, false);
  show(sound, false);
  show(panel, true);
}
