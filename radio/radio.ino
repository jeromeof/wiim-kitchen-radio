// Kitchen radio and WiiM remote for the Waveshare ESP32-S3-Touch-LCD-4B.
#include <esp_freertos_hooks.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <lvgl.h>
#include <mbedtls/platform.h>
#include "art.h"
#include "cast.h"
#include "config.h"
#include "hw.h"
#include "net.h"
#include "player.h"
#include "radiometa.h"
#include "plex.h"
#include "settings.h"
#include "stations.h"
#include "state.h"
#include "ui.h"
#include "voice.h"

// How busy each core is: an idle core is woken once a millisecond, so the number
// of milliseconds it was found idle in each second says how much time it had over
static volatile uint32_t idled[2];
static int busy[2];
static bool idle0() { idled[0]++; return true; }
static bool idle1() { idled[1]++; return true; }
static void measure() {
  static uint32_t at, before[2];
  uint32_t passed = millis() - at;
  if (passed < 1000) return;
  at += passed;
  for (int i = 0; i < 2; i++) {
    busy[i] = constrain(100 - (int)((idled[i] - before[i]) * 100 / passed), 0, 100);
    before[i] = idled[i];
  }
}

static int simulatedX, simulatedY;
static uint32_t simulatedUntil;
static int dragFrom, dragTo;  // a simulated finger moving down
static uint32_t dragAt;

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)pixels, lv_area_get_width(area), lv_area_get_height(area));
  lv_display_flush_ready(display);
}

static void touched(lv_indev_t *indev, lv_indev_data_t *data) {
  int x = 0, y = 0;
  bool down = touchRead(x, y);
  // the panel reports where the glass was touched; turn that the way the picture is turned
  int px = x, py = y;
  if (options.turn == 1) x = py, y = SCREEN_SIZE - 1 - px;
  else if (options.turn == 2) x = SCREEN_SIZE - 1 - px, y = SCREEN_SIZE - 1 - py;
  else if (options.turn == 3) x = SCREEN_SIZE - 1 - py, y = px;
  if ((int32_t)(simulatedUntil - millis()) > 0) x = simulatedX, y = simulatedY, down = true;
  if (dragAt && millis() - dragAt < 300) x = 240, y = dragFrom + (dragTo - dragFrom) * (int)(millis() - dragAt) / 300, down = true;
  // with the screen off a tap only wakes it, and presses nothing
  static bool waking;
  if (down && !screenOn()) screenPower(true), waking = true;
  if (!down) waking = false;
  if (waking) down = false;
  // a pull down from the top edge opens the settings
  static bool was, fromTop;
  static int startY, startX;
  if (down && !was) fromTop = y < 56, startY = y, startX = x;
  if (down && !was && (int32_t)(simulatedUntil - millis()) <= 0 && !dragAt)
    Serial.printf("TOUCH turn=%d glass=%d,%d screen=%d,%d\n", options.turn, px, py, x, y);
  // touching anything but Talk while it waits for a follow-up ends the wait; the touch still does its job
  if (down && !was && playerListenLeft() && !(options.talk && x >= 362 && y >= 414)) playerListenEnd();
  was = down;
  if (down && fromTop && y - startY > 70 && y - startY > abs(x - startX)) {
    fromTop = false;
    lv_indev_wait_release(indev);  // and the pull presses nothing
    settingsOpen();
  }
  data->point.x = x;
  data->point.y = y;
  data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// Serial commands, for setting up and testing over USB:
//   tap X Y | page N | shot | info | wifi<TAB>name<TAB>password
static void command(String line) {
  if (line.startsWith("wifi\t")) {
    int tab = line.indexOf('\t', 5);
    if (tab > 0) netSetWifi(line.substring(5, tab).c_str(), line.substring(tab + 1).c_str());
    return;
  }
  line.trim();
  if (line.startsWith("orkey ")) voiceSetKey(line.substring(6));
  else if (line.startsWith("ask ")) voiceText(line.substring(4));
  else if (line.startsWith("plextoken ")) plexSetAccount(line.substring(10));
  else if (line.startsWith("city ")) voiceSetCity(line.substring(5));
  else if (line == "follow") playerListen(false);
  else if (line == "settings") settingsOpen();
  else if (line.startsWith("drag ")) {
    if (sscanf(line.c_str() + 5, "%d %d", &dragFrom, &dragTo) == 2) dragAt = millis();
  }
  else if (line.startsWith("url ")) playerQueue({{"test", "", line.substring(4), ""}});
  else if (line == "sweep") playerSweep();
  else if (line.startsWith("eq ")) options.correct = line.substring(3).toInt();  // until restarted
  else if (line.startsWith("vol ")) playerVolume(line.substring(4).toInt() - playerState().volume);
  else if (line.startsWith("tone ")) {
    sscanf(line.c_str() + 5, "%d %d %d", &options.bass, &options.mid, &options.treble);
    Serial.printf("INFO tone %d %d %d\n", options.bass, options.mid, options.treble);
  }
  else if (line.startsWith("turn ")) {
    options.turn = line.substring(5).toInt() & 3;
    settingsApplyTurn();
    Serial.printf("INFO turn=%d\n", options.turn);
  }
  else if (line == "screen") screenPower(!screenOn());
  else if (line.startsWith("bright ")) screenBrightness(line.substring(7).toInt());  // until restarted
  else if (line == "power") Serial.printf("INFO power 22=%02x 27=%02x boot=%d screen=%d\n", powerRegister(0x22), powerRegister(0x27),
                                          digitalRead(PIN_BOOT), screenOn());
  else if (line.startsWith("tap ")) {
    if (sscanf(line.c_str() + 4, "%d %d", &simulatedX, &simulatedY) == 2) simulatedUntil = millis() + 150;
  } else if (line.startsWith("page ")) uiPage(line.substring(5).toInt());
  else if (line == "shot") {
    Serial.setTxTimeoutMs(1000);
    Serial.printf("SHOT %d\n", SCREEN_SIZE * SCREEN_SIZE * 2);
    const uint8_t *p = (const uint8_t *)gfx->getFramebuffer();
    for (int left = SCREEN_SIZE * SCREEN_SIZE * 2; left > 0; left -= 4096, p += 4096) Serial.write(p, min(left, 4096));
    Serial.println();
    Serial.setTxTimeoutMs(50);
  } else if (line == "talk" || line == "quiet") {
    playerTalk(line == "talk", false);
  } else if (line == "audio") {
    // expander: output and direction registers (amplifier is bit 3), then the codec's ID and volume
    auto reg = [](uint8_t address, uint8_t r) {
      Wire.beginTransmission(address);
      Wire.write(r);
      Wire.endTransmission(false);
      return Wire.requestFrom(address, (uint8_t)1) == 1 ? Wire.read() : -1;
    };
    Serial.printf("INFO expander out=%02x dir=%02x codec id=%02x%02x volume=%02x mute=%02x\n", reg(ADDR_EXPANDER, 1), reg(ADDR_EXPANDER, 3),
                  reg(0x18, 0xFD), reg(0x18, 0xFE), reg(0x18, 0x32), reg(0x18, 0x31));
  } else if (line == "info") {
    Playing own = playerState();
    std::lock_guard<std::mutex> g(state.lock);
    Serial.printf("INFO wifi=%d online=%d device='%s' speaker=%d title='%s' detail='%s' vol=%d heap=%u psram=%u up=%lu reset=%d busy=%d%%/%d%% lowest=%u at=%d/%d\n",
                  state.wifi, state.online, state.device.name.c_str(), own.active, own.title.c_str(), own.detail.c_str(),
                  own.volume, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram(), millis() / 1000, (int)esp_reset_reason(), busy[0], busy[1], (unsigned)ESP.getMinFreeHeap(), own.seconds, own.length);
  }
}

void setup() {
  Serial.setTxTimeoutMs(50);
  Serial.begin(115200);
  // Internal memory is scarce: secure connections and larger blocks go to the 8 MB of PSRAM
  heap_caps_malloc_extmem_enable(512);
  mbedtls_platform_set_calloc_free([](size_t n, size_t size) { return heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM); }, heap_caps_free);
  hwBegin();
  // Audio decoding shares core 0 and can fill it for a while, which is not a fault:
  // watch the screen's loop, not the idle tasks
  const esp_task_wdt_config_t watch = {5000, 0, true};
  esp_task_wdt_reconfigure(&watch);
  esp_register_freertos_idle_hook_for_cpu(idle0, 0);
  esp_register_freertos_idle_hook_for_cpu(idle1, 1);
  pinMode(PIN_BOOT, INPUT_PULLUP);

  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });
  lv_display_t *display = lv_display_create(SCREEN_SIZE, SCREEN_SIZE);
  const size_t bytes = SCREEN_SIZE * 80 * 2;
  lv_display_set_buffers(display, ps_malloc(bytes), nullptr, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  lv_display_set_theme(display, lv_theme_default_init(display, lv_color_hex(0xFFC629), lv_color_hex(0x2A303B), true, &lv_font_montserrat_20));
  lv_indev_t *touch = lv_indev_create();
  lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(touch, touched);

  stationsBegin();
  netBegin();
  artBegin();
  playerBegin();
  radioMetaBegin();
  plexBegin();
  castBegin();
  voiceBegin();
  settingsLoad();
  uiBegin();
  settingsApplyTurn();
  enableLoopWDT();
}

void loop() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') { command(line); line = ""; }
    else if (line.length() < 200) line += c;
  }
  // BOOT button: screen off and on
  static bool pressed;
  static uint32_t changed;
  bool now = digitalRead(PIN_BOOT) == LOW;
  if (now != pressed && millis() - changed > 40) {
    pressed = now;
    changed = millis();
    if (!pressed) screenPower(!screenOn());
  }
  measure();
  uiLoop();
  lv_timer_handler();
  delay(5);
}
