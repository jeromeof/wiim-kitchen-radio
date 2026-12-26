#pragma once
#include <Arduino.h>
#include <vector>

void netBegin();
void netSetWifi(const char *ssid, const char *password);  // remember it and restart
void netAddWifi(const String &ssid, const String &password);
void netForgetWifi(const String &ssid);
std::vector<String> netWifiNames();
