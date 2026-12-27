#!/bin/sh
# 1. The microphone needs the audio library's output channel to keep the I2S clocks running.
cd "$(dirname "$0")/.."
H=.arduino/libraries/ESP32-audioI2S-master/src/Audio.h
grep -q txChannel "$H" || sed -i '' 's/    bool             setPinout(uint8_t BCLK/    i2s_chan_handle_t txChannel() { return m_i2s_tx_handle; }\
&/' "$H"
grep -c txChannel "$H"

# 2. A file sent in chunks with no length (a Plex conversion) never reported its end: the library took it for a
# live stream and reconnected to it. Once the last chunk is in and played, that is the end of the file.
C=.arduino/libraries/ESP32-audioI2S-master/src/Audio.cpp
grep -q 'finished chunked file' "$C" || sed -i '' 's/if (m_f_tts \&\& !InBuff.bufferFilled()) {/if ((m_f_tts \&\& !InBuff.bufferFilled()) || (m_f_chunked \&\& !m_phreh.f_icy_data \&\& m_playlistFormat != FORMAT_M3U8 \&\& InBuff.bufferFilled() < 400)) {  \/\/ finished chunked file/' "$C"
grep -c 'finished chunked file' "$C"
