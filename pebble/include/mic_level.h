#pragma once

// fw 60 / #143: is the 37.5 dB mic gain clipping close-up speech? Pure helpers
// (no Arduino), shared by the capture loop and pebble/tests/mic_level_test.cpp.
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace pebble_mic {

// ES7210 gain steps, in the order of es7210_gain_value_t (GAIN_0DB..GAIN_37_5DB),
// in tenths of a dB. The index is what NVS "micGain" stores.
constexpr uint8_t kGainCount = 15;
// 33 dB since fw 60: at 37.5 dB (fw 1-59) a loud question clipped 14% of its
// samples on James's puck; at 33 dB 2.4%, and whispers still peak far above noise.
constexpr uint8_t kGainDefault = 11;
constexpr int16_t kGainTenthsDb[kGainCount] = {0,   30,  60,  90,  120, 150, 180, 210,
                                                240, 270, 300, 330, 345, 360, 375};

inline uint8_t clampGainIndex(int i) {
  return i < 0 || i >= kGainCount ? kGainDefault : uint8_t(i);
}

// Nearest step to a requested gain (tenths of a dB); ties go to the lower gain.
// Out of range clamps to 0 or 37.5 dB.
inline uint8_t gainIndexForTenths(int tenths) {
  uint8_t best = 0;
  for (uint8_t i = 1; i < kGainCount; ++i) {
    if (std::abs(kGainTenthsDb[i] - tenths) < std::abs(kGainTenthsDb[best] - tenths)) best = i;
  }
  return best;
}

// A sample at or beyond this is treated as clipped: real ADC clipping pins
// at +-32767/-32768, and a few hundred counts of margin catch the soft
// limiting just before it.
constexpr int kClipLevel = 32000;

struct Stats {
  uint32_t samples = 0, clipped = 0;
  int peak = 0;
  void add(const int16_t *pcm, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      const int v = pcm[i] < 0 ? -int(pcm[i]) : int(pcm[i]);
      if (v > peak) peak = v;
      if (v >= kClipLevel) ++clipped;
    }
    samples += uint32_t(n);
  }
  // Clipped share in tenths of a percent (0..1000), for the Firmware pane.
  uint32_t clipPermille() const {
    return samples ? uint32_t((uint64_t(clipped) * 1000 + samples / 2) / samples) : 0;
  }
};

}  // namespace pebble_mic
