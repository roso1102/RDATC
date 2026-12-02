#include "mic_events.h"
#include <math.h>
#include <Arduino.h>

// Frame = 256 samples = 16 ms at 16 kHz.
static const size_t FRAME = 256;
static const float FULL_SCALE = 8388608.0f;  // 2^23

// PROVISIONAL detector settings.
static const float KNOCK_ABOVE_FLOOR_DB = 18;  // impulse peak above background
static const float KNOCK_JUMP_DB = 12;         // rise from the previous frame (sharp onset)
static const uint32_t KNOCK_DEBOUNCE_MS = 120;
static const float VOICE_ABOVE_FLOOR_DB = 10;  // speech-band energy above its background
static const int VOICE_FRAMES_NEEDED = 10;     // of the last 25 frames (~160 of 400 ms): one short word
static const float KNOCK_DECAY_DB = 15;        // a knock falls this far below its own peak ...
static const int KNOCK_DECAY_FRAMES = 10;      // ... within this many frames (~160 ms); speech stays loud
static const uint32_t VOICE_AFTER_KNOCK_MS = 500;  // a knock's ringing is not speech

// Biquad band-pass 300-3000 Hz (two cascaded sections: high-pass 300 Hz, low-pass 3000 Hz, Q 0.707).
struct Biquad {
  float b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
  float run(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};
static Biquad make(bool highpass, float fc) {
  const float fs = 16000, q = 0.7071f, w = 2 * PI * fc / fs, alpha = sinf(w) / (2 * q), c = cosf(w), a0 = 1 + alpha;
  Biquad f;
  if (highpass) { f.b0 = (1 + c) / 2 / a0; f.b1 = -(1 + c) / a0; f.b2 = (1 + c) / 2 / a0; }
  else          { f.b0 = (1 - c) / 2 / a0; f.b1 = (1 - c) / a0;  f.b2 = (1 - c) / 2 / a0; }
  f.a1 = -2 * c / a0; f.a2 = (1 - alpha) / a0;
  return f;
}
static Biquad hp = make(true, 300), lp = make(false, 3000);

static float dc_prev_x = 0, dc_prev_y = 0;
static double frame_sq = 0, band_sq = 0, level_sq = 0;
static size_t frame_n = 0;
static uint32_t level_n = 0;
static float floor_db = NAN, band_floor_db = NAN, prev_db = -120;
static uint32_t last_knock_ms = 0, voice_history = 0;  // bit per frame: speech-band frame above threshold
static int candidate_frames = -1;                      // frames since a loud onset; -1 = none pending
static float candidate_peak = -120;
static MicEvents latched = {};

static float toDb(double mean_sq) { return mean_sq > 0 ? 10 * log10f((float)(mean_sq / (FULL_SCALE * FULL_SCALE))) : -120; }

static void learnFloor(float &floor, float db) {
  if (isnan(floor)) { floor = db; return; }
  floor += (db < floor + 6 ? 0.02f : 0.001f) * (db - floor);  // adapts fast to quiet, slowly to loud
}

static void endFrame() {
  float db = toDb(frame_sq / frame_n), band = toDb(band_sq / frame_n);
  uint32_t now = millis();
  // Knock = loud sharp onset that dies away fast. A loud onset that stays loud is speech, not a knock.
  if (candidate_frames >= 0) {
    candidate_frames++;
    candidate_peak = fmaxf(candidate_peak, db);
    if (db < candidate_peak - KNOCK_DECAY_DB) {
      latched.knock = true;
      latched.knocks++;
      last_knock_ms = now;
      candidate_frames = -1;
    } else if (candidate_frames > KNOCK_DECAY_FRAMES) {
      candidate_frames = -1;
    }
  } else if (!isnan(floor_db) && db > floor_db + KNOCK_ABOVE_FLOOR_DB && db - prev_db > KNOCK_JUMP_DB &&
             now - last_knock_ms > KNOCK_DEBOUNCE_MS) {
    candidate_frames = 0;
    candidate_peak = db;
  }
  bool speech_frame = !isnan(band_floor_db) && band > band_floor_db + VOICE_ABOVE_FLOOR_DB;
  voice_history = ((voice_history << 1) | speech_frame) & ((1u << 25) - 1);
  if (__builtin_popcount(voice_history) >= VOICE_FRAMES_NEEDED && candidate_frames < 0 &&
      now - last_knock_ms > VOICE_AFTER_KNOCK_MS) latched.voice = true;
  learnFloor(floor_db, db);
  learnFloor(band_floor_db, band);
  prev_db = db;
  frame_sq = band_sq = 0;
  frame_n = 0;
}

void micEventsFeed(const int32_t *samples, size_t n) {
  for (size_t i = 0; i < n; i++) {
    float x = (float)(samples[i] >> 8);
    float y = x - dc_prev_x + 0.995f * dc_prev_y;  // remove the DC offset
    dc_prev_x = x; dc_prev_y = y;
    float b = lp.run(hp.run(y));
    frame_sq += (double)y * y;
    band_sq += (double)b * b;
    level_sq += (double)y * y;
    level_n++;
    if (++frame_n == FRAME) endFrame();
  }
}

bool micEventsPending() { return latched.voice || latched.knock; }

float micEventsLevelDb() { return level_n ? toDb(level_sq / level_n) : -120; }

MicEvents micEventsTake() {
  MicEvents out = latched;
  out.floor_db = floor_db;
  latched = {};
  level_sq = 0;
  level_n = 0;
  return out;
}
