#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// fw 56: IMA ADPCM (WAVE_FORMAT_IMA_ADPCM = 0x11) mono encoder for the
// /v1/utter upload. 4:1 smaller than PCM16, so a weak link (James's puck at
// -88 dBm took 5.4 s to upload ~170 KB and failed mid-upload) spends a
// quarter of the time on the air. Standard Microsoft/IMA block layout so
// any decoder works: 256-byte blocks = 4-byte header (int16 predictor LE,
// uint8 step index, 0) + 252 bytes of nibbles (low nibble first) = 505
// samples per block. Convex decodes back to PCM16 before STT. Pure, no I/O.
namespace pebble_adpcm {

static constexpr uint16_t kBlockAlign = 256;
static constexpr uint16_t kSamplesPerBlock = (kBlockAlign - 4) * 2 + 1;  // 505
static constexpr size_t kHeaderBytes = 60;  // RIFF + fmt(20) + fact + data hdr

static const int16_t kStepTable[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,
    25,    28,    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,
    88,    97,    107,   118,   130,   143,   157,   173,   190,   209,   230,   253,   279,
    307,   337,   371,   408,   449,   494,   544,   598,   658,   724,   796,   876,   963,
    1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,  3327,
    3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,  9493,  10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t kIndexTable[16] = {-1, -1, -1, -1, 2, 4, 6, 8,
                                       -1, -1, -1, -1, 2, 4, 6, 8};

inline size_t blocksFor(size_t samples) {
  return (samples + kSamplesPerBlock - 1) / kSamplesPerBlock;
}

// Total bytes of the encoded WAV file for `samples` PCM16 samples.
inline size_t encodedWavBytes(size_t samples) {
  return kHeaderBytes + blocksFor(samples) * kBlockAlign;
}

inline uint8_t encodeNibble(int16_t sample, int32_t &pred, int &index) {
  const int step = kStepTable[index];
  int diff = sample - pred;
  uint8_t code = 0;
  if (diff < 0) {
    code = 8;
    diff = -diff;
  }
  int delta = step >> 3;
  if (diff >= step) {
    code |= 4;
    diff -= step;
    delta += step;
  }
  if (diff >= (step >> 1)) {
    code |= 2;
    diff -= step >> 1;
    delta += step >> 1;
  }
  if (diff >= (step >> 2)) {
    code |= 1;
    delta += step >> 2;
  }
  pred += (code & 8) ? -delta : delta;
  if (pred > 32767) pred = 32767;
  if (pred < -32768) pred = -32768;
  index += kIndexTable[code];
  if (index < 0) index = 0;
  if (index > 88) index = 88;
  return code;
}

inline void put16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xff);
  p[1] = (uint8_t)(v >> 8);
}
inline void put32(uint8_t *p, uint32_t v) {
  put16(p, (uint16_t)(v & 0xffff));
  put16(p + 2, (uint16_t)(v >> 16));
}

// Writes a complete IMA ADPCM WAV into `out` (size encodedWavBytes(samples)).
// Returns bytes written. The final block is padded with the last sample.
inline size_t encodeWav(const int16_t *pcm, size_t samples, uint32_t rate, uint8_t *out) {
  const size_t blocks = blocksFor(samples);
  const uint32_t dataBytes = (uint32_t)(blocks * kBlockAlign);
  memcpy(out, "RIFF", 4);
  put32(out + 4, (uint32_t)(kHeaderBytes - 8 + dataBytes));
  memcpy(out + 8, "WAVEfmt ", 8);
  put32(out + 16, 20);                 // fmt chunk size
  put16(out + 20, 0x11);               // WAVE_FORMAT_IMA_ADPCM
  put16(out + 22, 1);                  // mono
  put32(out + 24, rate);
  put32(out + 28, rate * kBlockAlign / kSamplesPerBlock);  // avg bytes/s
  put16(out + 32, kBlockAlign);
  put16(out + 34, 4);                  // bits per sample
  put16(out + 36, 2);                  // cbSize
  put16(out + 38, kSamplesPerBlock);
  memcpy(out + 40, "fact", 4);
  put32(out + 44, 4);
  put32(out + 48, (uint32_t)samples);
  memcpy(out + 52, "data", 4);
  put32(out + 56, dataBytes);

  uint8_t *w = out + kHeaderBytes;
  size_t pos = 0;
  int index = 0;
  for (size_t b = 0; b < blocks; b++) {
    const int16_t first = pos < samples ? pcm[pos] : (samples ? pcm[samples - 1] : 0);
    int32_t pred = first;
    pos++;
    put16(w, (uint16_t)first);
    w[2] = (uint8_t)index;
    w[3] = 0;
    w += 4;
    for (int i = 0; i < (kBlockAlign - 4); i++) {
      const int16_t s0 = pos < samples ? pcm[pos] : (samples ? pcm[samples - 1] : 0);
      pos++;
      const int16_t s1 = pos < samples ? pcm[pos] : (samples ? pcm[samples - 1] : 0);
      pos++;
      const uint8_t lo = encodeNibble(s0, pred, index);
      const uint8_t hi = encodeNibble(s1, pred, index);
      *w++ = (uint8_t)(lo | (hi << 4));
    }
  }
  return kHeaderBytes + dataBytes;
}

}  // namespace pebble_adpcm
