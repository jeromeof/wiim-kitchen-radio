// Weather from Open-Meteo (no API key).
#pragma once
#include <Arduino.h>

String weatherReport(const String &place);  // a few facts for the model to put into words, or an error
