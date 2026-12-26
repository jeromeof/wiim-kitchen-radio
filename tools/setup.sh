#!/bin/sh
# One-off: fetch the ESP32 core and the libraries at the versions this was built with.
set -e
cd "$(dirname "$0")/.."
export ARDUINO_DIRECTORIES_USER="$PWD/.arduino"
URL=https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index --additional-urls "$URL"
arduino-cli core install esp32:esp32@3.3.13 --additional-urls "$URL"
arduino-cli lib install "lvgl@9.1.0" "GFX Library for Arduino@1.6.7" "ArduinoJson@7.4.3" "JPEGDEC@1.8.5" "PNGdec@1.1.6"
[ -d .arduino/libraries/ESP32-audioI2S-master ] ||
  git clone -q --depth 1 -b 3.4.7 https://github.com/schreibfaul1/ESP32-audioI2S .arduino/libraries/ESP32-audioI2S-master
tools/patch-libs.sh
