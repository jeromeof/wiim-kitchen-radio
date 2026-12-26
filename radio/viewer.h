// Album art over the whole screen. Ten seconds after a track starts or the screen
// was last touched, only the picture is left; a tap brings the details back.
#pragma once
#include <Arduino.h>
#include "player.h"

void viewerBuild();
void viewerClose();
void viewerOpen();    // the now-playing screen for music from Plex
void viewerExpect();  // something was just chosen: open that screen when it starts
// fromWiim: the WiiM page already shows the details, so only the bare picture is added
void viewerUpdate(const Playing &own, bool fromWiim, const String &picture, const String &track, bool playing);
