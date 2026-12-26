// Album art: fetched and scaled to the full screen in its own task.
#pragma once
#include <Arduino.h>

void artBegin();
// A small cover, side x side, into out. Safe from any task.
bool artThumbnail(const String &url, uint16_t *out, int side);
// The picture for state.artUrl, or nullptr. generation changes when it does.
const uint16_t *artPixels(uint32_t &generation);
bool artIsFor(const String &url);  // whether that picture is this one's
