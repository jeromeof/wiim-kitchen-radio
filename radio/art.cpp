#include <freertos/idf_additions.h>
#include "art.h"
#include <mutex>
#include <HTTPClient.h>
#include <JPEGDEC.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <PNGdec.h>
#include "config.h"
#include "state.h"

static const size_t MAX_FILE = 3 * 1024 * 1024;
static uint16_t *shown, *spare;  // two full-screen buffers: one on display, one being drawn
static const uint16_t *volatile current;
static volatile uint32_t generation;
static String shownFor;  // whose picture that is; guarded by state.lock

static std::mutex decoding;  // the decoded picture below is shared
static uint16_t *source;  // the decoded picture
static int sourceWidth, sourceHeight;

bool artIsFor(const String &url) {
  std::lock_guard<std::mutex> g(state.lock);
  return url.length() && url == shownFor;
}

const uint16_t *artPixels(uint32_t &g) {
  g = generation;
  return current;
}

static size_t download(const String &url, uint8_t *&data) {
  NetworkClient plain;
  NetworkClientSecure secure;
  secure.setInsecure();
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(8000);
  if (!http.begin(url.startsWith("https") ? (NetworkClient &)secure : plain, url)) return 0;
  size_t got = 0;
  if (http.GET() == 200) {
    int size = http.getSize();  // -1 when unknown
    size_t limit = size > 0 ? size : MAX_FILE;
    data = limit <= MAX_FILE ? (uint8_t *)ps_malloc(limit) : nullptr;
    NetworkClient *in = http.getStreamPtr();
    uint32_t last = millis();
    while (data && got < limit && millis() - last < 5000 && (http.connected() || in->available())) {
      int n = in->read(data + got, limit - got);
      if (n > 0) { got += n; last = millis(); }
      else delay(5);
    }
    if (size > 0 && got != limit) got = 0;
    if (size < 0 && http.getString().length()) got = 0;
  }
  http.end();
  return got;
}

static int jpegDraw(JPEGDRAW *d) {
  for (int y = 0; y < d->iHeight && d->y + y < sourceHeight; y++) {
    int w = min(d->iWidthUsed, sourceWidth - d->x);
    if (w > 0) memcpy(source + (d->y + y) * sourceWidth + d->x, d->pPixels + y * d->iWidth, w * 2);
  }
  return 1;
}

static PNG *png;
static int pngDraw(PNGDRAW *d) {
  png->getLineAsRGB565(d, source + d->y * sourceWidth, PNG_RGB565_LITTLE_ENDIAN, 0x00000000);
  return 1;
}

static bool decode(uint8_t *data, size_t length) {
  if (length > 8 && data[0] == 0xFF && data[1] == 0xD8) {
    JPEGDEC *jpeg = new (ps_malloc(sizeof(JPEGDEC))) JPEGDEC();
    bool ok = false;
    if (jpeg->openRAM(data, length, jpegDraw)) {
      int side = min(jpeg->getWidth(), jpeg->getHeight()), scale = 1, options = 0;
      if (jpeg->getJPEGType() == JPEG_MODE_PROGRESSIVE) scale = 8, options = JPEG_SCALE_EIGHTH;
      else if (side >= SCREEN_SIZE * 8) scale = 8, options = JPEG_SCALE_EIGHTH;
      else if (side >= SCREEN_SIZE * 4) scale = 4, options = JPEG_SCALE_QUARTER;
      else if (side >= SCREEN_SIZE * 2) scale = 2, options = JPEG_SCALE_HALF;
      sourceWidth = jpeg->getWidth() / scale;
      sourceHeight = jpeg->getHeight() / scale;
      source = (uint16_t *)ps_calloc(sourceWidth * sourceHeight, 2);
      if (source) {
        jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
        ok = jpeg->decode(0, 0, options);
      }
      jpeg->close();
    }
    free(jpeg);
    return ok;
  }
  if (length > 8 && data[0] == 0x89 && data[1] == 'P') {
    png = new (ps_malloc(sizeof(PNG))) PNG();
    bool ok = false;
    if (png->openRAM(data, length, pngDraw) == PNG_SUCCESS) {
      sourceWidth = png->getWidth();
      sourceHeight = png->getHeight();
      if (sourceWidth <= 1600 && sourceHeight <= 1600) {
        source = (uint16_t *)ps_calloc(sourceWidth * sourceHeight, 2);
        ok = source && png->decode(nullptr, 0) == PNG_SUCCESS;
      }
      png->close();
    }
    free(png);
    return ok;
  }
  return false;
}

// Crop to a square and scale to the screen.
static void scaleToScreen(uint16_t *out) {
  int side = min(sourceWidth, sourceHeight), left = (sourceWidth - side) / 2, top = (sourceHeight - side) / 2;
  for (int y = 0; y < SCREEN_SIZE; y++) {
    const uint16_t *row = source + (top + y * side / SCREEN_SIZE) * sourceWidth + left;
    for (int x = 0; x < SCREEN_SIZE; x++) *out++ = row[x * side / SCREEN_SIZE];
  }
}

bool artThumbnail(const String &url, uint16_t *out, int side) {
  uint8_t *data = nullptr;
  size_t length = download(url, data);
  std::lock_guard<std::mutex> hold(decoding);
  bool ok = length && decode(data, length);
  free(data);
  if (ok) {
    int square = min(sourceWidth, sourceHeight), left = (sourceWidth - square) / 2, top = (sourceHeight - square) / 2;
    for (int y = 0; y < side; y++)
      for (int x = 0; x < side; x++) *out++ = source[(top + y * square / side) * sourceWidth + left + x * square / side];
  }
  free(source);
  source = nullptr;
  return ok;
}

static void task(void *) {
  String loaded;
  int tries = 0;
  for (;;) {
    delay(200);
    String url;
    { std::lock_guard<std::mutex> g(state.lock); url = state.viewArt; }
    if (url == loaded) continue;
    if (url.isEmpty()) {
      current = nullptr;
      generation++;
      loaded = url;
      continue;
    }
    uint8_t *data = nullptr;
    size_t length = download(url, data);
    std::unique_lock<std::mutex> hold(decoding);
    bool ok = length && decode(data, length);
    free(data);
    if (ok) {
      scaleToScreen(spare);
      std::swap(shown, spare);
      current = shown;
    } else current = nullptr;
    {
      std::lock_guard<std::mutex> g(state.lock);
      shownFor = ok ? url : String("");
    }
    free(source);
    source = nullptr;
    hold.unlock();
    generation++;
    Serial.printf("art: %s (%u bytes)\n", ok ? "shown" : "failed", (unsigned)length);
    if (ok || ++tries >= 3) loaded = url, tries = 0;
    else delay(2000);
  }
}

void artBegin() {
  shown = (uint16_t *)ps_malloc(SCREEN_SIZE * SCREEN_SIZE * 2);
  spare = (uint16_t *)ps_malloc(SCREEN_SIZE * SCREEN_SIZE * 2);
  xTaskCreatePinnedToCoreWithCaps(task, "art", 12288, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM);
}
