// Talk to the radio: speech is transcribed, a model on OpenRouter picks actions or answers, and the answer is spoken.
#pragma once
#include <Arduino.h>

struct VoiceAction {
  enum Kind { PLAY, STOP, VOLUME, RESUME, LISTEN, RELISTEN } kind;
  int station = -1, step = 0;
  String speaker;  // empty: keep the current one
};

void voiceBegin();
void voiceSetKey(const String &key);
void voiceSetCity(const String &city);
void voiceSetSpeech(const String &choice);  // "model|voice"
bool voiceHasKey();                         // the key itself is never given out
String voiceCity();
String voiceSpeech();
void voiceRecording(const int16_t *samples, size_t count, bool followUp);  // 16 kHz mono; unchanged until voiceBusy() is false
void voiceText(const String &command);                                     // the same, typed
void voiceEndSession();                                                    // forget the conversation
bool voiceBusy();
void voiceContext(const String &speaker, const String &playing);
String voiceStatus();  // what to show on screen, empty for nothing
bool voiceNext(VoiceAction &action);
