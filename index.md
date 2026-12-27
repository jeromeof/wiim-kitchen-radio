# A kitchen radio on a Waveshare 4" touch screen

Internet radio with album art, your Plex music, control of WiiM streamers and push-to-talk
voice, on a square ESP32 touch screen with its own small speaker.

| <img src="docs/screens/radio.png" width="240" alt="Radio stations"> | <img src="docs/screens/playing.png" width="240" alt="Radio Paradise with album art"> | <img src="docs/screens/plex.png" width="240" alt="Plex albums"> |
| --- | --- | --- |
| <img src="docs/screens/wiim.png" width="240" alt="Controlling a WiiM"> | <img src="docs/screens/settings.png" width="240" alt="Settings"> | <img src="docs/screens/sound.png" width="240" alt="Sound settings"> |

- [What to buy](#what-to-buy)
- [Load the firmware](#load-the-firmware)
- [First start](#first-start)
- [Using it](#using-it)
- [Voice](#voice)
- [The speaker: measuring and correcting it](#the-speaker-measuring-and-correcting-it)
- [Known limits](#known-limits)

## What to buy

- [Waveshare ESP32-S3-Touch-LCD-4B](https://www.waveshare.com/esp32-s3-touch-lcd-4b.htm):
  4" 480x480 touch screen, ESP32-S3 with 16 MB flash and 8 MB PSRAM, speaker amplifier and two microphones.
- A speaker for its 2-pin socket (8 ohm, about 2 W), if yours doesn't come with one.
- A USB-C data cable, a USB charger, and 2.4 GHz Wi-Fi.
- Optional: a Plex server, a WiiM streamer, and an [OpenRouter](https://openrouter.ai) key for voice.

## Load the firmware

This replaces the software the board came with. To keep a copy of that first
(with [esptool](https://docs.espressif.com/projects/esptool/): `pip install esptool`):

```sh
esptool --port PORT read-flash 0 0x1000000 factory-16MB.bin
```

Use the board's **native USB** port. `PORT` is something like `/dev/cu.usbmodem101` on a Mac,
`/dev/ttyACM0` on Linux or `COM5` on Windows.

**Ready-made firmware.** Download `kitchen-radio.bin` from
[Releases](https://github.com/jeromeof/wiim-kitchen-radio/releases), then:

```sh
esptool --port PORT write-flash 0 kitchen-radio.bin
```

This also clears any saved settings. If the upload doesn't start, unplug the board and plug it in again.

**Or build it yourself** (Mac or Linux, with [arduino-cli](https://arduino.github.io/arduino-cli/) and git):

```sh
git clone https://github.com/jeromeof/wiim-kitchen-radio
cd wiim-kitchen-radio
tools/setup.sh
PORT=/dev/cu.usbmodem101 tools/build.sh upload
```

## First start

With no Wi-Fi saved, the radio starts a hotspot called **Radio-Setup** and shows its password.
Join it with your phone and enter your network. It remembers up to six networks.

Once it is on your network, pull down from the top of the screen and tap
**Edit stations & Wi-Fi on your phone**, then scan the code. From that web page you can:

- add, edit, reorder and remove stations, or download and upload them as a CSV file
- add pictures for stations
- add or forget Wi-Fi networks
- enter your OpenRouter key, your town and the speaking voice

The page has no password, so anyone on your home network can change these. It never shows the
saved key or Wi-Fi passwords.

## Using it

- **Radio:** tap a station. Stations show their names; you can add your own pictures.
- **WiiM:** what your WiiM is playing, with play, skip and volume. Tap its name to choose another.
- **Plex:** sign in once with the code at plex.tv/link. Browse albums, artists, genres and years.
  Tap the library name to change server or library.
- **This speaker:** play on the radio itself, or send it to a WiiM or a network (DLNA) speaker.
- **Album art** fills the screen after 10 seconds. Tap to get the controls back.
- **Settings:** pull down from the top. Hide pages, set the album art timing and screen brightness, rotate the screen.
- **Buttons:** BOOT turns the screen off and on. Hold PWR for 4 seconds to force a restart.

The stations it starts with are mostly Irish, plus BBC, Radio Paradise and FIP.

## Voice

Hold **Talk**, speak, and let go. You can ask it to play a station, change the volume, stop,
tell you the weather, or just ask a question. After a reply it listens for 30 seconds for a
follow-up; touch the screen to end that.

Voice needs your own OpenRouter key, entered on the web page. **Your speech is sent to
OpenRouter** and the models it passes it to, and it costs money per use, so give the key a
spending limit. The key is stored on the radio only.

## The speaker: measuring and correcting it

The board's small speaker is bright and uneven as it comes. **Settings, Sound** has a correction
for it (**Speaker EQ**), plus bass, mid and treble.

### How it was measured

1. A calibrated USB measurement microphone (a miniDSP UMIK-1) pointing up, near the speaker, in a quiet room.
2. A computer serves a test signal: a sweep from 80 Hz to 16 kHz, then steady tones.
3. The radio plays it, the computer records it, and the recording is compared with the original.
   Only the sound that arrives first is kept, which leaves out most of the room noise.
4. Correction filters are fitted to the result, loaded onto the radio, and measured again.

`tools/tune.py` does the serving, recording and comparing. It needs Python with `numpy`,
`pyserial` and `sounddevice`:

```sh
python3 tools/tune.py takes serve                                     # leave running
MIC=Umik-1 CAL=my-mic.txt python3 tools/tune.py takes record board flat 22 0 0 0
MIC=Umik-1 CAL=my-mic.txt python3 tools/tune.py takes compare flat flat
```

The numbers after the take's name are volume, bass, mid and treble. The graphs below were drawn
from the same recordings.

### Before and after

![Frequency response before and after correction](docs/speaker-eq.png)

The correction cuts the peaks around 1.2, 4 to 5 and 8 kHz and removes everything below 400 Hz,
which this speaker barely plays and tends to distort. Between 550 Hz and 9.5 kHz the unevenness
fell from 6.5 dB to 1.7 dB. The "after" curve has bass at +4; the default also has treble at +4.

The cost is loudness: with the cuts and 6 dB of make-up gain (behind a limiter), it was still
about 10 dB quieter in the middle than before, so turn it up. Switch **Speaker EQ** off if you
connect a better speaker.

### What the tone controls do

![What bass, mid and treble change](docs/tone-controls.png)

- **Bass** is a shelf at 800 Hz, high enough to be heard on this speaker.
- **Mid** and **treble** come from the audio library. Boosting one of them lowers everything
  else by the same amount, so it sounds quieter rather than louder.

Below about 350 Hz these recordings were mostly room noise, so nothing is claimed there.

## Known limits

- Radio and Plex are played at low bitrates by default, which the board handles comfortably.
  **High** quality uses more of the processor.
- Casting Plex albums to other speakers, and some of the library views, have had little testing.
- The board restarted once during testing while drawing text; it has not been reproduced.
- Station logos are not included. `tools/stations.py` builds them from your own image files.

## Licence

MIT. See [THIRD_PARTY.md](THIRD_PARTY.md) for the parts that have their own terms.
