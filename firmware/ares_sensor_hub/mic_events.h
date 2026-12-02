// Voice and knock detection on INMP441 frames (16 kHz). PROVISIONAL thresholds: validate in PLAN step 8.3
// (knock and "help" at 1 m) before trusting them. Positive-only evidence: silence means "no information".
#pragma once
#include <stddef.h>
#include <stdint.h>

struct MicEvents {
  float floor_db;      // learned background level (dBFS)
  bool voice, knock;   // latched since the last take()
  uint16_t knocks;     // count since the last take()
};

void micEventsFeed(const int32_t *samples, size_t n);  // raw I2S words, 24-bit left-aligned
MicEvents micEventsTake();                              // returns and clears the latched events
bool micEventsPending();                                // a voice or knock is latched (for instant sending)
float micEventsLevelDb();                               // RMS level since the last take (dBFS)
