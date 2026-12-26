// Correction for the board's small speaker, fitted to measurements made with tools/tune.py
#pragma once
#include <Arduino.h>

void speakerCorrect(int32_t *stereo, int frames);  // 48 kHz; does nothing when switched off
