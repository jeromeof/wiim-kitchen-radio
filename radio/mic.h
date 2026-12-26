// The two microphones, and speech through the speaker. Used only by the player task.
#pragma once
#include <Arduino.h>
#include <driver/i2s_std.h>

#define MIC_RATE 16000
#define MIC_SECONDS 10

bool micBegin();
bool micStart(i2s_chan_handle_t output);  // the output channel provides the clocks
int micRead();                            // call often while recording; returns the loudness
void micKeep(size_t samples);             // drop all but the latest
void micStop();
const int16_t *micSamples(size_t &count);  // 16 kHz mono
// 16-bit mono to the 48 kHz output; repeat is 48000 divided by the sample rate
void speakerWrite(i2s_chan_handle_t output, const int16_t *samples, size_t count, int repeat);
