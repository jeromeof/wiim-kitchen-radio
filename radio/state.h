// What the network tasks know and what the screen wants done.
#pragma once
#include <Arduino.h>
#include <mutex>
#include <vector>

struct Device { String name, ip, uuid, model; bool playing = false; };
struct Preset { int number; String name; };

struct State {
  std::mutex lock;
  // connection
  bool wifi = false, portal = false, online = false, searching = false;
  String portalName, portalPass, message = "Starting";
  // current WiiM
  Device device;
  std::vector<Device> devices;
  std::vector<Preset> presets;
  // its playback
  bool playing = false;
  String title, artist, album, source, input = "wifi", artUrl;
  String testArt;
  int volume = 0;
  uint32_t position = 0, length = 0, positionAt = 0;
  uint32_t volumeSetAt = 0;
  uint32_t version = 0;  // bumped on every change
  String viewArt;        // the picture the screen wants now
  String playUrl;        // a stream to hand to the WiiM
};
extern State state;

enum CommandType { CMD_TOGGLE, CMD_NEXT, CMD_PREV, CMD_VOLUME, CMD_PRESET, CMD_INPUT, CMD_SELECT, CMD_SCAN, CMD_PORTAL, CMD_PLAYURL };
struct Command { CommandType type; int value; char text[48]; };

void send(CommandType type, int value = 0, const char *text = "");
