// Play controls for whatever is playing: this board's speaker, or a list on another one.
#pragma once
#include "cast.h"
#include "player.h"

inline Playing mediaState() {
  Playing now;
  return castQueueState(now) ? now : playerState();
}
inline void mediaSkip(int step) {
  Playing now;
  castQueueState(now) ? castQueueSkip(step) : playerSkip(step);
}
inline void mediaToggle() {
  Playing now;
  castQueueState(now) ? castQueueToggle() : playerToggle();
}
inline void mediaVolume(int step) {
  Playing now;
  castQueueState(now) ? castVolume(castChosen(), step) : playerVolume(step);
}
