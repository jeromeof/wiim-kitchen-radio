#!/bin/sh
# The microphone needs the audio library's output channel to keep the I2S clocks running.
cd "$(dirname "$0")/.."
H=.arduino/libraries/ESP32-audioI2S-master/src/Audio.h
grep -q txChannel "$H" || sed -i '' 's/    bool             setPinout(uint8_t BCLK/    i2s_chan_handle_t txChannel() { return m_i2s_tx_handle; }\
&/' "$H"
grep -c txChannel "$H"
