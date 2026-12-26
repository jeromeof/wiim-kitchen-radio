// The radio stations: kept in flash, edited from the web page. Safe from any task.
#pragma once
#include <Arduino.h>
#include <lvgl.h>

#define MAX_STATIONS 36
#define LOGO 96  // pixels each way

struct Station { String name, url, logo; };  // logo: "b:8" built in, "f:abc" uploaded, "" none

void stationsBegin();
int stationCount();
Station station(int i);  // an empty one if there is no such station
int stationFind(const String &url);
uint32_t stationsVersion();
const lv_image_dsc_t *stationLogo(const String &logo);  // nullptr if there is none
String stationsJson();
bool stationsSave(const String &json);  // replaces the list; false if it isn't one
void stationsReset();                   // back to the built-in list
bool logoSave(const String &id, const uint8_t *pixels, size_t length);  // RGB565, LOGO x LOGO

// The address to play: with high quality on, Radio Paradise has better streams (320k for other speakers)
String streamUrl(const String &url, bool otherSpeaker);
