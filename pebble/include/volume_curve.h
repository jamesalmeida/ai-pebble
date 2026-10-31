#pragma once
#include <math.h>
#include <stdint.h>

// fw 53: user volume 0–100 → es8311_voice_volume_set() argument.
//
// The ES8311 DAC volume register is 0.5 dB per step with 0xBF = 0 dB and
// 0xFF = +32 dB. The library maps its 0–100 argument linearly onto 0–255,
// so the old direct mapping put 80% at +6 dB and 100% at +32 dB of digital
// gain — voice replies peak around −3…−5 dBFS, so anything above ~75 clipped
// (harsh / crackly at 100%). fw 53 capped 100% at 0 dB, which James found
// too quiet ("old 80% was louder and good"). fw 54: 100% = +6 dB — exactly the
// old 80% level he liked — with an audio taper below it
// (dB = 6 + 40·log10(v/100), floor −50 dB), 0 = mute. Never above +6 dB.
namespace pebble_volume {

static constexpr int kRegZeroDb = 191;   // 0xBF
static constexpr float kTopDb = 6.0f;    // 100% (= old 80%, reg 203)
static constexpr float kFloorDb = -50.0f;

// dB of digital gain for a user volume (0 → -inf, reported as kFloorDb - 1).
inline float userVolumeDb(uint8_t vol) {
  if (vol == 0) return kFloorDb - 1.0f;
  if (vol > 100) vol = 100;
  float db = kTopDb + 40.0f * log10f((float)vol / 100.0f);
  return db < kFloorDb ? kFloorDb : db;
}

// Argument for es8311_voice_volume_set (which writes reg = arg*256/100 - 1).
inline int codecVolumeArg(uint8_t vol) {
  if (vol == 0) return 0;
  const float reg = kRegZeroDb + 2.0f * userVolumeDb(vol);
  int arg = (int)lroundf((reg + 1.0f) * 100.0f / 256.0f);
  const int maxArg = 80;  // es8311 reg = 80*256/100-1 = 203 (+6 dB)
  if (arg > maxArg) arg = maxArg;
  if (arg < 1) arg = 1;
  return arg;
}

}  // namespace pebble_volume
