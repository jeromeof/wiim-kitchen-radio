#include "speaker_eq.h"
#include "settings.h"

// b0, b1, b2, a1, a2: a 400 Hz high-pass (the speaker only distorts below that), then five cuts for its peaks
static const float FILTERS[][5] = {
  {0.963792919f, -1.927585839f, 0.963792919f, -1.926264088f, 0.928907589f},
  {0.969800000f, -1.867449603f, 0.917008543f, -1.867449603f, 0.886808544f},
  {0.926941874f, -1.779415029f, 0.874995939f, -1.779415029f, 0.801937814f},
  {0.671804121f, -0.983740277f, 0.447334503f, -0.983740277f, 0.119138624f},
  {0.615496294f, -0.751864154f, 0.357532888f, -0.751864154f, -0.026970818f},
  {0.752121374f, -0.618805355f, 0.585819687f, -0.618805355f, 0.337941061f}
};
#define COUNT (sizeof(FILTERS) / sizeof(FILTERS[0]))

// The bass control: a shelf at 800 Hz, high enough for this speaker to show it. Recomputed when it moves.
static void bassShelf(float *c, int dB) {
  float a = powf(10, dB / 40.0f), w = 2 * PI * 800 / 48000, cosw = cosf(w), r = 2 * sqrtf(a) * sinf(w) / 1.414f;
  float a0 = (a + 1) + (a - 1) * cosw + r;
  c[0] = a * ((a + 1) - (a - 1) * cosw + r) / a0;
  c[1] = 2 * a * ((a - 1) - (a + 1) * cosw) / a0;
  c[2] = a * ((a + 1) - (a - 1) * cosw - r) / a0;
  c[3] = -2 * ((a - 1) + (a + 1) * cosw) / a0;
  c[4] = ((a + 1) + (a - 1) * cosw - r) / a0;
}

static inline float biquad(const float *c, float x, float &z1, float &z2) {
  float y = c[0] * x + z1;
  z1 = c[1] * x - c[3] * y + z2;
  z2 = c[2] * x - c[4] * y;
  return y;
}

void speakerCorrect(int32_t *stereo, int frames) {
  static int bass;
  static float shelf[5], s1, s2;
  const bool correct = options.correct;
  if (bass != options.bass) bassShelf(shelf, bass = options.bass);
  if (!correct && !bass) return;
  static float z1[COUNT], z2[COUNT];
  static float limit = 1.0f;  // drops the moment a peak would clip, then recovers over about a quarter second
  const float MAKEUP = 2.0f, CEILING = 2000000000.0f;  // +6 dB: the cuts take a lot of loudness with them
  for (int i = 0; i < frames; i++) {
    float x = 0.5f * ((float)stereo[2 * i] + (float)stereo[2 * i + 1]);  // one speaker
    if (correct) {
      for (unsigned k = 0; k < COUNT; k++) x = biquad(FILTERS[k], x, z1[k], z2[k]);
      x *= MAKEUP;
    }
    if (bass) x = biquad(shelf, x, s1, s2);
    float peak = fabsf(x) * limit;
    if (peak > CEILING) limit *= CEILING / peak;
    else limit = min(1.0f, limit + 0.0001f);
    stereo[2 * i] = stereo[2 * i + 1] = (int32_t)(x * limit);
  }
}
