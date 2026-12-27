#include "hw.h"
#include <Wire.h>
#include "config.h"
#include "es8311.h"

static Arduino_XCA9554SWSPI *expander = new Arduino_XCA9554SWSPI(EXP_LCD_RST, EXP_LCD_CS, EXP_LCD_SCL, EXP_LCD_SDA, &Wire, ADDR_EXPANDER);
static Arduino_ESP32RGBPanel *panel = new Arduino_ESP32RGBPanel(
    17, 3, 46, 9,                  // DE, VSYNC, HSYNC, PCLK
    10, 11, 12, 13, 14,            // red
    21, 8, 18, 45, 38, 39,         // green
    40, 41, 42, 2, 1,              // blue
    1, 10, 8, 50, 1, 10, 8, 20,    // sync timings
    0, 12000000, false, 0, 0, SCREEN_SIZE * 10);
Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
    SCREEN_SIZE, SCREEN_SIZE, panel, 0, true, expander, GFX_NOT_DEFINED,
    st7701_type1_init_operations, sizeof(st7701_type1_init_operations));

void amplifier(bool on) { expander->digitalWrite(EXP_AMP, on); }

static bool lit = true;
static int brightness = 100;
static void backlight() { ledcWrite(PIN_BACKLIGHT, 255 - (lit ? brightness * 255 / 100 : 0)); }  // lit when low on this board
void screenPower(bool on) {
  lit = on;
  backlight();
}
void screenBrightness(int percent) {
  brightness = constrain(percent, 5, 100);
  backlight();
}
bool screenOn() { return lit; }

int powerRegister(uint8_t r) {
  Wire.beginTransmission(ADDR_POWER);
  Wire.write(r);
  Wire.endTransmission(false);
  return Wire.requestFrom((uint8_t)ADDR_POWER, (uint8_t)1) == 1 ? Wire.read() : -1;
}

static void powerSet(uint8_t r, uint8_t clear, uint8_t set) {
  int value = powerRegister(r);
  if (value < 0) return;
  Wire.beginTransmission(ADDR_POWER);
  Wire.write(r);
  Wire.write((value & ~clear) | set);
  Wire.endTransmission();
}

static void codecBegin() {
  es8311_handle_t codec = es8311_create(0, ES8311_ADDRESS_0);
  const es8311_clock_config_t clock = {false, false, true, AUDIO_RATE * 256, AUDIO_RATE};
  if (!codec || es8311_init(codec, &clock, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) {
    Serial.println("codec: not found");
    return;
  }
  es8311_voice_volume_set(codec, 75, nullptr);
  es8311_microphone_config(codec, false);
}

void hwBegin() {
  Wire.begin(PIN_SDA, PIN_SCL);
  // The screen driver resets every expander line to an input when it starts, so
  // it goes first; the amplifier and touch lines are set up afterwards.
  if (!gfx->begin()) Serial.println("screen: failed");
  gfx->fillScreen(0);
  ledcAttach(PIN_BACKLIGHT, 5000, 8);
  backlight();

  expander->pinMode(EXP_AMP, OUTPUT);
  amplifier(false);
  expander->pinMode(EXP_TOUCH_RST, OUTPUT);
  expander->pinMode(EXP_TOUCH_INT, OUTPUT);
  expander->digitalWrite(EXP_TOUCH_INT, LOW);  // selects the touch address
  expander->digitalWrite(EXP_TOUCH_RST, LOW);
  delay(100);
  expander->digitalWrite(EXP_TOUCH_RST, HIGH);
  delay(100);
  expander->pinMode(EXP_TOUCH_INT, INPUT);
  Wire.setClock(400000);
  // Holding PWR for 4 seconds restarts the board. The power chip does this by
  // itself, so it works even if this program has stopped responding.
  powerSet(0x27, 0x0C, 0x00);  // how long: 4 s
  powerSet(0x22, 0x00, 0x03);  // long press: on, and restart rather than stay off
  codecBegin();
}

// GT911: status at 0x814E (bit 7 = data ready), first point from 0x8150
bool touchRead(int &x, int &y) {
  static bool down = false;
  static int lastX, lastY;
  auto at = [](uint16_t reg) {
    Wire.beginTransmission(ADDR_TOUCH);
    Wire.write(reg >> 8);
    Wire.write(reg & 0xFF);
  };
  at(0x814E);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(ADDR_TOUCH, 1) != 1) return false;
  uint8_t status = Wire.read();
  if (status & 0x80) {
    down = false;
    if (status & 0x0F) {
      at(0x8150);
      if (Wire.endTransmission(false) == 0 && Wire.requestFrom(ADDR_TOUCH, 4) == 4) {
        uint8_t d[4];
        for (auto &b : d) b = Wire.read();
        lastX = constrain(d[0] | d[1] << 8, 0, SCREEN_SIZE - 1);
        lastY = constrain(d[2] | d[3] << 8, 0, SCREEN_SIZE - 1);
        down = true;
      }
    }
    at(0x814E);
    Wire.write(0);
    Wire.endTransmission();
  }
  x = lastX, y = lastY;
  return down;
}
