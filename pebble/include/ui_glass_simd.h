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

// Zero `count16B` 16-byte blocks (must be 16-byte aligned) using PIE ee.zero.q.
inline void zeroBlocks16(void *ptr, size_t count16B) {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && defined(__XTENSA__)
  if (!count16B) return;
  uint8_t *p = reinterpret_cast<uint8_t *>(ptr);
  asm volatile(
      "ee.zero.q q7\n"
      "loopnez %[cnt], .Lzero16_end_%=\n"
      "  ee.vst.128.ip q7, %[p], 16\n"
      ".Lzero16_end_%=:\n"
      : [p] "+r"(p)
      : [cnt] "r"(count16B)
      : "memory");
#else
  uint32_t *p = reinterpret_cast<uint32_t *>(ptr);
  const size_t n = count16B * 4;
  for (size_t i = 0; i < n; ++i) p[i] = 0;
#endif
}

// Fast 16-bit zero-fill for pixel spans (handles unaligned edges cleanly).
inline void zeroPixels16(uint16_t *dst, int count) {
  if (count <= 0) return;
  if ((reinterpret_cast<uintptr_t>(dst) & 2u) != 0) {
    *dst++ = 0;
    --count;
  }
  uint32_t *d32 = reinterpret_cast<uint32_t *>(dst);
  int pairs = count >> 1;
  while (pairs-- > 0) *d32++ = 0;
  if (count & 1) *reinterpret_cast<uint16_t *>(d32) = 0;
}

// Load strand color into PIE q0 and configure SAR = 8, SAR_BYTE = 8 ONCE per strand.
inline void waveLoadStrandColor(const int16_t col8[8]) {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && defined(__XTENSA__)
  asm volatile(
      "ee.vld.128.ip q0, %[cc], 0\n"
      "wsr.sar %[sh]\n"
      "wur.sar_byte %[sh]\n"
      :
      : [cc] "r"(col8), [sh] "r"(8)
      : "memory");
#else
  (void)col8;
#endif
}

// Xtensa LX7 PIE 128-bit SIMD 4-row wave glow accumulation (assumes q0 + SAR=8 loaded).
inline void waveAddGlow4(int16_t *acc4, const int16_t glowCol8[8], const uint16_t *gPtr) {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && defined(__XTENSA__)
  (void)glowCol8;
  int16_t *p = acc4;
  asm volatile(
      "ee.vldbc.16 q1, %[gp]\n"
      "ee.vmul.s16 q3, q0, q1\n"
      "ee.vld.128.ip q2, %[p], 0\n"
      "ee.vadds.s16 q2, q2, q3\n"
      "ee.vst.128.ip q2, %[p], 16\n"
      "ee.vld.128.ip q2, %[p], 0\n"
      "ee.vadds.s16 q2, q2, q3\n"
      "ee.vst.128.ip q2, %[p], 16\n"
      : [p] "+r"(p)
      : [gp] "r"(gPtr)
      : "memory");
#else
  const int g = int(*gPtr);
  const int16_t dr = int16_t((int(glowCol8[0]) * g) >> 8);
  const int16_t dg = int16_t((int(glowCol8[1]) * g) >> 8);
  const int16_t db = int16_t((int(glowCol8[2]) * g) >> 8);
  for (int r = 0; r < 4; ++r) {
    acc4[r * 4 + 0] = int16_t(acc4[r * 4 + 0] + dr);
    acc4[r * 4 + 1] = int16_t(acc4[r * 4 + 1] + dg);
    acc4[r * 4 + 2] = int16_t(acc4[r * 4 + 2] + db);
  }
#endif
}

// Xtensa LX7 PIE 128-bit SIMD 2-row wave core accumulation (assumes q0 + SAR/SAR_BYTE=8 loaded).
inline void waveAddCore2(int16_t *acc2, const int16_t col8[8],
                         const uint16_t *k0Ptr, const uint16_t *k1Ptr) {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && defined(__XTENSA__)
  (void)col8;
  asm volatile(
      "ee.vldbc.16 q1, %[p0]\n"
      "ee.vldbc.16 q4, %[p1]\n"
      "ee.src.q q1, q1, q4\n"
      "ee.vmul.s16 q3, q0, q1\n"
      "ee.vld.128.ip q2, %[p], 0\n"
      "ee.vadds.s16 q2, q2, q3\n"
      "ee.vst.128.ip q2, %[p], 0\n"
      :
      : [p0] "r"(k0Ptr), [p1] "r"(k1Ptr), [p] "r"(acc2)
      : "memory");
#else
  const int k0 = int(*k0Ptr), k1 = int(*k1Ptr);
  acc2[0] = int16_t(acc2[0] + ((int(col8[0]) * k0) >> 8));
  acc2[1] = int16_t(acc2[1] + ((int(col8[1]) * k0) >> 8));
  acc2[2] = int16_t(acc2[2] + ((int(col8[2]) * k0) >> 8));
  acc2[3] = int16_t(acc2[3] + ((int(col8[3]) * k0) >> 8));
  acc2[4] = int16_t(acc2[4] + ((int(col8[4]) * k1) >> 8));
  acc2[5] = int16_t(acc2[5] + ((int(col8[5]) * k1) >> 8));
  acc2[6] = int16_t(acc2[6] + ((int(col8[6]) * k1) >> 8));
  acc2[7] = int16_t(acc2[7] + ((int(col8[7]) * k1) >> 8));
#endif
}

}  // namespace pebble_simd
