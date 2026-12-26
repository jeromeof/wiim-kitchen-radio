// Waveshare ESP32-S3-Touch-LCD-4B (pins from Waveshare's examples).
#pragma once
#define SCREEN_SIZE 480
#define PIN_SDA 47
#define PIN_SCL 48
#define PIN_BACKLIGHT 4
// TCA9554 expander lines
#define EXP_LCD_CS 0
#define EXP_LCD_SDA 1
#define EXP_LCD_SCL 2
#define EXP_AMP 3
#define EXP_TOUCH_RST 5
#define EXP_TOUCH_INT 6
#define EXP_LCD_RST 7
#define ADDR_EXPANDER 0x20
#define ADDR_TOUCH 0x5D
#define ADDR_POWER 0x34  // AXP2101
#define PIN_BOOT 0       // side button, low when pressed
// audio codec
#define PIN_I2S_MCLK 5
#define PIN_I2S_BCLK 16
#define PIN_I2S_LRCK 7
#define PIN_I2S_DOUT 6
#define PIN_I2S_DIN 15
#define AUDIO_RATE 48000
#define VOLUME_STEPS 30
#define START_VOLUME 14
#define DEFAULT_TZ "GMT0IST,M3.5.0/1,M10.5.0"
#define DEFAULT_CITY "Dublin, IE"  // for the weather; change with the serial command: city NAME
