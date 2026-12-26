// Pure helpers for the WiiM / LinkPlay HTTP API. No Arduino code.
#pragma once
#include <ctype.h>
#include <string>
#include <vector>

// The WiiM sends "unknow" for empty fields.
inline std::string cleanField(const std::string &v) {
  size_t a = v.find_first_not_of(" \t\r\n"), b = v.find_last_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  std::string t = v.substr(a, b - a + 1), low = t;
  for (char &c : low) c = (char)tolower((unsigned char)c);
  for (const char *e : {"unknow", "unknown", "un_known", "none", "null"})
    if (low == e) return "";
  return t;
}

// Titles in getPlayerStatus are hex encoded UTF-8. Anything else is returned as it is.
inline std::string unhexField(const std::string &v) {
  if (v.empty() || v.size() % 2) return cleanField(v);
  std::string out;
  for (size_t i = 0; i < v.size(); i += 2) {
    if (!isxdigit((unsigned char)v[i]) || !isxdigit((unsigned char)v[i + 1])) return cleanField(v);
    out += (char)std::stoi(v.substr(i, 2), nullptr, 16);
  }
  return cleanField(out);
}

struct Input { const char *id, *name; };

// Inputs by model (getStatusEx "project"); the devices don't report them reliably.
inline std::vector<Input> inputsFor(const std::string &project) {
  std::string p = project;
  for (char &c : p) c = c == ' ' ? '_' : (char)tolower((unsigned char)c);
  const Input wifi{"wifi", "Wi-Fi"}, bt{"bluetooth", "Bluetooth"}, line{"line-in", "Line In"},
      opt{"optical", "Optical"}, hdmi{"HDMI", "HDMI"}, phono{"phono", "Phono"}, usb{"udisk", "USB"};
  auto has = [&](const char *s) { return p.find(s) != std::string::npos; };
  if (has("amp_ultra")) return {wifi, bt, line, opt, hdmi, usb};
  if (has("ultra")) return {wifi, bt, line, opt, hdmi, phono, usb};
  if (has("amp")) return {wifi, bt, line, opt, hdmi, usb};
  if (has("bar")) return {wifi, bt, line, opt, hdmi};
  if (has("sound")) return {wifi, bt, line};
  if (has("light")) return {wifi, bt};
  if (has("pro")) return {wifi, bt, line, opt};
  if (has("mini")) return {wifi, bt, line};
  return {wifi, bt, line, opt};
}
