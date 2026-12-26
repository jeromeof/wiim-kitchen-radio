#!/bin/sh
# Build the firmware; "tools/build.sh upload" also flashes it (PORT overrides the serial port).
# Needs arduino-cli with esp32 3.3.13, and in .arduino/libraries: lvgl 9.1.0, GFX 1.6.7,
# ArduinoJson, JPEGDEC, PNGdec and ESP32-audioI2S 3.4.7.
set -e
cd "$(dirname "$0")/.."
FQBN="esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom,USBMode=hwcdc,CDCOnBoot=cdc"
FLAGS="-DLV_CONF_PATH=$PWD/radio/lv_conf.h -DPNG_MAX_BUFFERED_PIXELS=12802 -ffile-prefix-map=$HOME=."
export ARDUINO_DIRECTORIES_USER="$PWD/.arduino"
arduino-cli compile --fqbn "$FQBN" --build-path "$PWD/.build" --build-property upload.maximum_size=6553600 \
  --build-property "compiler.c.extra_flags=$FLAGS" --build-property "compiler.cpp.extra_flags=$FLAGS" radio
if [ "$1" = upload ]; then
  arduino-cli upload --fqbn "$FQBN" --input-dir "$PWD/.build" -p "${PORT:-/dev/cu.usbmodem101}" radio
fi
