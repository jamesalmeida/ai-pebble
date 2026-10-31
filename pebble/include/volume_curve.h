#pragma once
#include <math.h>
#include <stdint.h>

// fw 53: user volume 0–100 → es8311_voice_volume_set() argument.
//
// The ES8311 DAC volume register is 0.5 dB per step with 0xBF = 0 dB and
// 0xFF = +32 dB. The library maps its 0–100 argument linearly onto 0–255,
// so the old direct mapping put 80% at +6 dB and 100% at +32 dB of digital
// gain — voice replies peak around −3…−5 dBFS, so anything above ~75 clipped
// (harsh / crackly at 100%). New mapping: 100% = 0 dB (loudest clean level),
// audio-taper curve below it (dB = 40·log10(v/100), floor −50 dB), 0 = mute.
namespace pebble_volume {

static constexpr int kRegZeroDb = 191;   // 0xBF
static constexpr float kFloorDb = -50.0f;

// dB of digital gain for a user volume (0 → -inf, reported as kFloorDb - 1).
inline float userVolumeDb(uint8_t vol) {
  if (vol == 0) return kFloorDb - 1.0f;
  if (vol > 100) vol = 100;
  float db = 40.0f * log10f((float)vol / 100.0f);
  return db < kFloorDb ? kFloorDb : db;
}

// Argument for es8311_voice_volume_set (which writes reg = arg*256/100 - 1).
inline int codecVolumeArg(uint8_t vol) {
  if (vol == 0) return 0;
  const float reg = kRegZeroDb + 2.0f * userVolumeDb(vol);
  int arg = (int)lroundf((reg + 1.0f) * 100.0f / 256.0f);
  const int maxArg = (kRegZeroDb + 1) * 100 / 256;  // 75 → reg 191 (0 dB)
  if (arg > maxArg) arg = maxArg;
  if (arg < 1) arg = 1;
  return arg;
}

}  // namespace pebble_volume
