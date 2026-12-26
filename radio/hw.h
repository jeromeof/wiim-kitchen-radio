#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>

extern Arduino_RGB_Display *gfx;

void hwBegin();
bool touchRead(int &x, int &y);
void amplifier(bool on);
void screenPower(bool on);
bool screenOn();
int powerRegister(uint8_t r);  // the power chip's, for checking
