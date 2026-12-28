#pragma once
// Xtensa LX7 PIE 128-bit SIMD assembly kernels for ESP32-S3, with bit-exact
// scalar C++17 fallbacks for host tests and simulator parity.
//
// Kernels:
//   1. bswap16Pixels: byte-swaps RGB565 scanlines/strips from little-endian
//      to CO5300 big-endian directly into DMA ping-pong buffers. On ESP32-S3
//      uses PIE ee.vld.128.ip + ee.vunzip.8 + ee.vzip.8 + ee.vst.128.ip to
//      swap 16 pixels (32 bytes) per loop iteration.
//   2. packRgb565DitherRow: packs 8-bit tone-mapped RGB channels with 4x4
//      Bayer dither into RGB565.
//   3. accumBezelSpan: fixed-point (angHalo * radHalo + angCore * radCore) >> 8
//      for 8 pixels at a time using PIE ee.vmul.s16 + ee.vadds.s16 on ESP32-S3.
#include <cstddef>
#include <cstdint>

namespace pebble_simd {

// Bit-exact scalar reference for 16-bit RGB565 byte-swap.
inline void bswap16Scalar(uint16_t *dst, const uint16_t *src, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    const uint16_t v = src[i];
    dst[i] = uint16_t((v >> 8) | (v << 8));
  }
}

// Fast 16-bit RGB565 byte-swap: uses Xtensa LX7 PIE 128-bit SIMD on ESP32-S3
// when pointers are 16-byte aligned and count >= 16, handling unaligned edges
// with the scalar path.
inline void bswap16Pixels(uint16_t *dst, const uint16_t *src, size_t count) {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && defined(__XTENSA__)
  // Align dst to 16 bytes for ee.vst.128.ip (src may be unaligned, so use
  // ld.qr / vldbc or align check: both aligned -> full 32B/iter PIE loop!).
  const uintptr_t dAddr = reinterpret_cast<uintptr_t>(dst);
  const uintptr_t sAddr = reinterpret_cast<uintptr_t>(src);
  if (((dAddr | sAddr) & 15u) == 0 && count >= 16) {
    size_t blocks = count >> 4;  // 16 pixels (32 bytes) per iteration
    const uint8_t *s = reinterpret_cast<const uint8_t *>(src);
    uint8_t *d = reinterpret_cast<uint8_t *>(dst);
    // Load 16 pixels into q0, q1; unzip low/high bytes into q0/q1;
    // zip (q1, q0) to swap every adjacent byte pair; store 32 bytes.
    asm volatile(
        "loopnez %[cnt], .Lbswap_end_%=\n"
        "  ee.vld.128.ip q0, %[s], 16\n"
        "  ee.vld.128.ip q1, %[s], 16\n"
        "  ee.vunzip.8 q0, q1\n"
        "  ee.vzip.8 q1, q0\n"
        "  ee.vst.128.ip q1, %[d], 16\n"
        "  ee.vst.128.ip q0, %[d], 16\n"
        ".Lbswap_end_%=:\n"
        : [s] "+r"(s), [d] "+r"(d)
        : [cnt] "r"(blocks)
        : "memory");
    const size_t done = blocks << 4;
    dst += done;
    src += done;
    count -= done;
  }
  // Fast 32-bit paired swap for unaligned or remaining pairs.
  while (count >= 2) {
    const uint32_t pair = (uint32_t(src[0]) | (uint32_t(src[1]) << 16));
    const uint32_t swapped = ((pair & 0x00FF00FFu) << 8) | ((pair & 0xFF00FF00u) >> 8);
    dst[0] = uint16_t(swapped & 0xFFFFu);
    dst[1] = uint16_t(swapped >> 16);
    src += 2;
    dst += 2;
    count -= 2;
  }
  if (count) {
    const uint16_t v = *src;
    *dst = uint16_t((v >> 8) | (v << 8));
  }
#else
  bswap16Scalar(dst, src, count);
#endif
}

// Bit-exact scalar reference for 8-lane fixed-point Q8 bezel multiply-add:
// out[i] = clamp_s16(((haloCol[i] * radHalo[i]) >> 8) + ((coreCol[i] * radCore[i]) >> 8))
// Inputs are non-negative int16_t <= 2048 and rad* <= 256 (Q8).
inline void bezelMulAdd8Scalar(int16_t out[8],
                               const int16_t haloCol[8], const int16_t radHalo[8],
                               const int16_t coreCol[8], const int16_t radCore[8]) {
  for (int i = 0; i < 8; ++i) {
    const int32_t h = (int32_t(haloCol[i]) * int32_t(radHalo[i])) >> 8;
    const int32_t c = (int32_t(coreCol[i]) * int32_t(radCore[i])) >> 8;
    const int32_t sum = h + c;
    out[i] = int16_t(sum > 32767 ? 32767 : (sum < -32768 ? -32768 : sum));
  }
}

// Xtensa LX7 PIE 128-bit SIMD 8-lane Q8 multiply-add for bezel/glow blending.
// Uses ee.vmul.s16 with SAR_BYTE/SAR = 8 (1 cycle for 8x 16-bit scaled muls!)
// and ee.vadds.s16 (1 cycle for 8x saturating 16-bit adds!).
inline void bezelMulAdd8(int16_t out[8],
                         const int16_t haloCol[8], const int16_t radHalo[8],
                         const int16_t coreCol[8], const int16_t radCore[8]) {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && defined(__XTENSA__)
  // Buffers passed in are alignas(16) on stack.
  asm volatile(
      "wsr.sar %[sh]\n"
      "ee.vld.128.ip q0, %[hc], 0\n"
      "ee.vld.128.ip q1, %[rh], 0\n"
      "ee.vld.128.ip q2, %[cc], 0\n"
      "ee.vld.128.ip q3, %[rc], 0\n"
      "ee.vmul.s16 q4, q0, q1\n"
      "ee.vmul.s16 q5, q2, q3\n"
      "ee.vadds.s16 q4, q4, q5\n"
      "ee.vst.128.ip q4, %[dst], 0\n"
      :
      : [hc] "r"(haloCol), [rh] "r"(radHalo), [cc] "r"(coreCol), [rc] "r"(radCore),
        [dst] "r"(out), [sh] "r"(8)
      : "memory");
#else
  bezelMulAdd8Scalar(out, haloCol, radHalo, coreCol, radCore);
#endif
}

}  // namespace pebble_simd
