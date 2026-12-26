// The small building blocks every page uses.
#pragma once
#include <Arduino.h>
#include <lvgl.h>

static const uint32_t BUTTON = 0x2A303B, ACCENT = 0xFFC629, GREY = 0xB8BEC9;

inline lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

inline lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, int w) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_obj_set_pos(l, x, y);
  lv_obj_set_width(l, w);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_height(l, lv_font_get_line_height(font));
  lv_label_set_text(l, "");
  return l;
}

// A button; returns its label so the text can change
inline lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, const char *text, const lv_font_t *font,
                        lv_event_cb_t clicked, intptr_t value = 0) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, lv_color_hex(BUTTON), 0);
  lv_obj_set_style_radius(b, 10, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_add_event_cb(b, clicked, LV_EVENT_CLICKED, (void *)value);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return l;
}

inline void show(lv_obj_t *o, bool on) {
  if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

inline void text(lv_obj_t *l, const String &value) {
  if (value != lv_label_get_text(l)) lv_label_set_text(l, value.c_str());
}

// Darkens the lower part of a picture so that text and buttons over it can be read
inline void shade(lv_obj_t *parent, int y, int bottom) {
  const int tops[] = {y, y + 14, y + 28}, opacity[] = {60, 110, 170};
  for (int i = 0; i < 3; i++) {
    lv_obj_t *o = box(parent, 0, tops[i], 480, (i < 2 ? tops[i + 1] : bottom) - tops[i]);
    lv_obj_set_style_bg_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, opacity[i], 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  }
}
inline int number(lv_event_t *e) { return (int)(intptr_t)lv_event_get_user_data(e); }
