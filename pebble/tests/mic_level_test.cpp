// Host: c++ -std=c++17 -fsanitize=address,undefined -Ipebble/include
//       pebble/tests/mic_level_test.cpp -o /tmp/mic-level && /tmp/mic-level
#include "mic_level.h"
#include <cassert>
#include <cstdio>

using namespace pebble_mic;

int main() {
  // Table matches es7210_gain_value_t: 15 steps, last is 37.5 dB. Default 33 dB.
  assert(kGainTenthsDb[kGainDefault] == 330 && kGainTenthsDb[14] == 375 && kGainTenthsDb[0] == 0);
  for (uint8_t i = 1; i < kGainCount; ++i) assert(kGainTenthsDb[i] > kGainTenthsDb[i - 1]);
  // Nearest step, clamped, ties to the lower gain.
  assert(gainIndexForTenths(180) == 6);   // 18 dB, the other project's pick
  assert(gainIndexForTenths(375) == 14);
  assert(gainIndexForTenths(500) == 14);
  assert(gainIndexForTenths(-30) == 0);
  assert(gainIndexForTenths(165) == 5);   // 16.5: tie between 15 and 18 -> 15
  assert(gainIndexForTenths(350) == 12);  // 35 -> 34.5
  assert(gainIndexForTenths(355) == 13);  // 35.5 -> 36
  // Bad NVS bytes fall back to the default rather than an undefined gain.
  assert(clampGainIndex(15) == kGainDefault && clampGainIndex(-1) == kGainDefault);
  assert(clampGainIndex(6) == 6);

  Stats s;
  const int16_t quiet[4] = {0, 100, -200, 300};
  s.add(quiet, 4);
  assert(s.peak == 300 && s.clipped == 0 && s.samples == 4 && s.clipPermille() == 0);
  const int16_t loud[4] = {32767, -32768, 31999, -32000};
  s.add(loud, 4);
  assert(s.peak == 32768 && s.clipped == 3 && s.samples == 8);
  assert(s.clipPermille() == 375);  // 3 of 8
  Stats empty;
  assert(empty.clipPermille() == 0);
  std::puts("mic level: gain table, nearest step, clip counting passed");
}
