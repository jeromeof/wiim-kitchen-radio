#include "mic.h"
#include "speaker_eq.h"
#include <Wire.h>
#include "config.h"
#include "es7210.h"
#include "hw.h"

#define FRAMES (480 * 2 * 4)
static i2s_chan_handle_t input, clocks;
static bool startedClocks;
static int16_t *recording;
static size_t recorded;

bool micBegin() {
  recording = (int16_t *)ps_malloc(MIC_RATE * MIC_SECONDS * 2);
  audio_hal_codec_config_t codec = {};
  codec.adc_input = AUDIO_HAL_ADC_INPUT_ALL;
  codec.codec_mode = AUDIO_HAL_CODEC_MODE_ENCODE;
  codec.i2s_iface.mode = AUDIO_HAL_MODE_SLAVE;
  codec.i2s_iface.fmt = AUDIO_HAL_I2S_NORMAL;
  codec.i2s_iface.samples = AUDIO_HAL_48K_SAMPLES;
  codec.i2s_iface.bits = AUDIO_HAL_BIT_LENGTH_32BITS;
  uint32_t error = es7210_adc_init(&Wire, &codec);
  error |= es7210_adc_config_i2s(codec.codec_mode, &codec.i2s_iface);
  error |= es7210_adc_set_gain((es7210_input_mics_t)(ES7210_INPUT_MIC1 | ES7210_INPUT_MIC2), GAIN_33DB);
  error |= es7210_adc_ctrl_state(codec.codec_mode, AUDIO_HAL_CTRL_START);

  Serial.printf("mic: %s\n", error ? "failed to start" : "ready");
  return !error;
}

// A second I2S port listens on the clocks the speaker output generates
static bool openInput() {
  i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_SLAVE);
  channel.dma_desc_num = 4;
  if (i2s_new_channel(&channel, nullptr, &input) != ESP_OK) return false;
  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std.gpio_cfg.bclk = (gpio_num_t)PIN_I2S_BCLK;
  std.gpio_cfg.ws = (gpio_num_t)PIN_I2S_LRCK;
  std.gpio_cfg.din = (gpio_num_t)PIN_I2S_DIN;
  std.gpio_cfg.dout = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(input, &std) == ESP_OK && i2s_channel_enable(input) == ESP_OK) return true;
  i2s_del_channel(input);
  input = nullptr;
  return false;
}

bool micStart(i2s_chan_handle_t output) {
  clocks = output;
  recorded = 0;
  if (!openInput()) return false;
  startedClocks = i2s_channel_enable(clocks) == ESP_OK;
  return true;
}

int micRead() {
  static int32_t *frames = (int32_t *)ps_malloc(FRAMES);  // 10 ms of stereo at 48 kHz
  size_t got = 0;
  if (i2s_channel_read(input, frames, FRAMES / 4, &got, 40) != ESP_OK) return 0;
  double sum = 0;
  size_t n = 0;
  // both microphones together, three samples into one for 16 kHz
  for (size_t i = 0; i + 5 < got / 4 && recorded < MIC_RATE * MIC_SECONDS; i += 6, n++) {
    int64_t total = 0;
    for (int k = 0; k < 6; k++) total += frames[i + k];
    int16_t sample = constrain((int32_t)((total / 6) >> 16), -32768, 32767);
    recording[recorded++] = sample;
    sum += (double)sample * sample;
  }
  return n ? (int)sqrt(sum / n) : 0;
}

void micKeep(size_t samples) {
  if (recorded <= samples) return;
  memmove(recording, recording + recorded - samples, samples * 2);
  recorded = samples;
}

void micStop() {
  i2s_channel_disable(input);
  i2s_del_channel(input);
  input = nullptr;
  if (startedClocks) i2s_channel_disable(clocks);
  long peak = 0;
  double sum = 0;
  for (size_t i = 0; i < recorded; i++) {
    peak = max(peak, (long)abs(recording[i]));
    sum += (double)recording[i] * recording[i];
  }
  Serial.printf("mic: %.1f s, peak %ld, level %.0f\n", recorded / (float)MIC_RATE, peak, recorded ? sqrt(sum / recorded) : 0);
}

const int16_t *micSamples(size_t &count) {
  count = recorded;
  return recording;
}

void speakerWrite(i2s_chan_handle_t output, const int16_t *samples, size_t count, int repeat) {
  bool started = i2s_channel_enable(output) == ESP_OK;
  amplifier(true);
  static int32_t *frames = (int32_t *)ps_malloc(FRAMES);
  size_t n = 0;
  for (size_t i = 0; i < count; i++) {
    for (int k = 0; k < repeat; k++) {
      frames[n] = frames[n + 1] = (int32_t)samples[i] << 16;
      n += 2;
    }
    if (n + repeat * 2 > FRAMES / 4 || i + 1 == count) {
      size_t written;
      speakerCorrect(frames, n / 2);  // spoken replies too
      i2s_channel_write(output, frames, n * 4, &written, 200);
      n = 0;
    }
  }
  delay(120);
  amplifier(false);
  if (started) i2s_channel_disable(output);
}
