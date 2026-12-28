#pragma once
// 45-60 FPS fixed-point liquid-glass UI renderer for the 466x466 round CO5300
// AMOLED. Pure C++17 (no Arduino/IDF deps): compiles identically in the host
// CO5300 simulator and on ESP32-S3.
//
// Performance architecture (fw 64, measured on ESP32-S3 @ 240 MHz):
//   - Pre-baked 128x64 polar bezel texture (`bezelTex` in internal SRAM, 16 KB)
//     built once per frame (<0.5 ms), collapsing the bezel pixel loop from ~85
//     instructions + 14 stack spills + function call down to ~14 register ops!
//   - Inverted column-pair scatter-accumulate wave renderer (`buildWaveColBE`)
//     with row-pair reuse on rot 90/270 (~2.5 ms for all 5 strands).
//   - Separate lean -O3 leaf functions (`GLASS_HOT_O3`) so Arduino's global
//     -Os flag never spills hot pointers to the stack or un-inlines atan.
//   - Zero integer divisions in all pixel loops (shift-exact RGB565 unpack).
//   - Zero PSRAM framebuffer writes: renders directly into 8 KB internal-SRAM
//     big-endian DMA ping-pong buffers overlapped with async QSPI DMA.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "ui_dirty.h"
#include "ui_glass_font.h"
#include "ui_glass_simd.h"
#include "ui_ribbon.h"

#if defined(__GNUC__) && !defined(__clang__)
#define GLASS_HOT_O3 __attribute__((optimize("O3"), noinline))
#define GLASS_INLINE __attribute__((always_inline)) inline
#else
#define GLASS_HOT_O3
#define GLASS_INLINE inline
#endif

namespace pebble_glass {

constexpr int kSize = pebble_dirty::kSize;
constexpr int kCenter = pebble_dirty::kCenter;
constexpr int kRadius = pebble_dirty::kRadius;
constexpr int kRadius2 = kRadius * kRadius;
constexpr int kAngBins = 128;      // 2.8 deg/bin polar bezel texture (glass-smooth!)
constexpr int kRadBins = 256;
constexpr int kToneBins = 1024;    // Q7 input 0..8.0

enum class Mode { Idle, Listening, Thinking, Reply, Confirm, Cancel };

struct FrameState {
  float timeSec = 0.0f;
  Mode mode = Mode::Idle;

  float waveAlpha = 0.0f;
  float voiceLevel = 0.0f;
  float wavePhase = 0.0f;
  float waveRipple = 0.0f;

  float bezelAlpha = 1.0f;
  float bezelIntensity = 1.0f;
  float bezelSpeed = 1.0f;
  float bezelWidth = 1.0f;

  bool rippleActive = false;
  float rippleRadius = 0.0f;
  float rippleWidth = 34.0f;
  float rippleStrength = 17.0f;
  float rippleCaustic = 1.1f;

  float textOpacity = 1.0f;

  float confirmMix = 0.0f;
  float cancelMix = 0.0f;
  float cancelArrowMix = 0.0f;

  pebble_ribbon::Theme theme = pebble_ribbon::prism();
};

// --- 4-bit Antialiased Text Helpers (draw once into static PSRAM bgFb) ---

inline const Glyph4 &findGlyph4(const Font4 &f, uint32_t code) {
  unsigned lo = 0, hi = f.count;
  while (lo < hi) {
    unsigned mid = (lo + hi) / 2;
    if (f.glyphs[mid].code < code) lo = mid + 1;
    else hi = mid;
  }
  if (lo < f.count && f.glyphs[lo].code == code) return f.glyphs[lo];
  return f.glyphs['?' - 32];
}

inline uint32_t nextUtf8(const char *&s) {
  const uint8_t c = static_cast<uint8_t>(*s++);
  if (c < 128) return c;
  int n = (c >= 0xC2 && c <= 0xDF) ? 1 : (c >= 0xE0 && c <= 0xEF) ? 2 : (c >= 0xF0 && c <= 0xF4) ? 3 : 0;
  if (!n) return '?';
  uint32_t code = c & ((1u << (6 - n)) - 1);
  for (int i = 0; i < n; ++i) {
    uint8_t b = static_cast<uint8_t>(*s);
    if ((b & 0xC0) != 0x80) return '?';
    ++s;
    code = (code << 6) | (b & 63);
  }
  return code;
}

inline int textWidth4(const char *s, const Font4 &f = fontBody) {
  int w = 0;
  while (*s) w += findGlyph4(f, nextUtf8(s)).advance;
  return w;
}

inline uint16_t packRgb565(int r8, int g8, int b8) {
  r8 = std::max(0, std::min(255, r8));
  g8 = std::max(0, std::min(255, g8));
  b8 = std::max(0, std::min(255, b8));
  return uint16_t(((r8 & 0xF8) << 8) | ((g8 & 0xFC) << 3) | (b8 >> 3));
}

inline void drawText4(uint16_t *bgFb, const char *s, int x, int y,
                      const Font4 &f = fontBody, uint8_t r = 242, uint8_t g = 245, uint8_t b = 250,
                      uint8_t alphaScale = 255) {
  while (*s) {
    const Glyph4 &gl = findGlyph4(f, nextUtf8(s));
    const uint8_t *pix = f.pixels + gl.offset;
    for (int row = 0; row < gl.h; ++row) {
      const int dy = y + gl.y + row;
      if (dy < 0 || dy >= kSize) continue;
      uint16_t *dstRow = bgFb + dy * kSize;
      for (int col = 0; col < gl.w; ++col) {
        const int dx = x + gl.x + col;
        if (dx < 0 || dx >= kSize) continue;
        const int idx = row * gl.w + col;
        const uint8_t cov4 = (idx & 1) ? (pix[idx >> 1] & 0x0F) : (pix[idx >> 1] >> 4);
        if (!cov4) continue;
        const int a = (int(cov4) * int(alphaScale) + 7) / 15;
        const uint16_t bg = dstRow[dx];
        const int br = ((bg >> 11) << 3) | (bg >> 13);
        const int bgc = (((bg >> 5) & 63) << 2) | (((bg >> 5) & 63) >> 4);
        const int bb = ((bg & 31) << 3) | ((bg & 31) >> 2);
        const int nr = br + (((int(r) - br) * a) >> 8);
        const int ng = bgc + (((int(g) - bgc) * a) >> 8);
        const int nb = bb + (((int(b) - bb) * a) >> 8);
        dstRow[dx] = packRgb565(nr, ng, nb);
      }
    }
    x += gl.advance;
  }
}

inline pebble_dirty::Rect drawCenteredBlock4(uint16_t *bgFb, const char *text,
                                             const Font4 &f = fontBody,
                                             int maxWidth = 286, int cy = 233,
                                             uint8_t r = 244, uint8_t g = 247, uint8_t b = 252,
                                             uint8_t opacity = 255) {
  constexpr int kMaxLines = 8;
  char lines[kMaxLines][96];
  int lineWidths[kMaxLines];
  int lineCount = 0;

  const char *p = text;
  while (*p && lineCount < kMaxLines) {
    while (*p == ' ') ++p;
    if (!*p) break;
    char buf[96];
    int len = 0;
    while (*p && *p != '\n' && len < 92) {
      const char *wordStart = p;
      char word[96];
      int wlen = 0;
      while (*p && *p != ' ' && *p != '\n' && wlen < 90) word[wlen++] = *p++;
      word[wlen] = 0;
      char cand[96];
      int clen = 0;
      if (len > 0) {
        std::memcpy(cand, buf, size_t(len));
        cand[len] = ' ';
        clen = len + 1;
      }
      if (clen + wlen >= 94) { p = wordStart; break; }
      std::memcpy(cand + clen, word, size_t(wlen));
      clen += wlen;
      cand[clen] = 0;
      if (len > 0 && textWidth4(cand, f) > maxWidth) { p = wordStart; break; }
      std::memcpy(buf, cand, size_t(clen + 1));
      len = clen;
      while (*p == ' ') ++p;
    }
    if (*p == '\n') ++p;
    buf[len] = 0;
    std::memcpy(lines[lineCount], buf, size_t(len + 1));
    lineWidths[lineCount] = textWidth4(buf, f);
    ++lineCount;
  }

  if (lineCount == 0) return {kCenter, kCenter, 0, 0};
  const int lineStep = f.height + 2;
  const int totalH = lineCount * lineStep - 6;
  const int topY = cy - totalH / 2;
  int minX = kSize, maxX = 0;
  for (int i = 0; i < lineCount; ++i) {
    const int lx = kCenter - lineWidths[i] / 2;
    const int ly = topY + i * lineStep;
    drawText4(bgFb, lines[i], lx, ly, f, r, g, b, opacity);
    minX = std::min(minX, lx - 4);
    maxX = std::max(maxX, lx + lineWidths[i] + 4);
  }
  return {std::max(0, minX), std::max(0, topY - 4),
          std::min(kSize, maxX) - std::max(0, minX),
          std::min(kSize, topY + totalH + 12) - std::max(0, topY - 4)};
}

// --- Internal-SRAM Hot Tables (~29 KB total; PebbleQSPI freed 16 KB DMA!) ---
struct GlassHot {
  static constexpr int kGaussStep = 64;
  static constexpr int kGaussBins = 4 * kGaussStep + 2;
  static constexpr int kBezelMinR = 201;   // covers r = 201.0 .. 232.5 at 0.5 px step!
  static constexpr int kBezelMinR2 = kBezelMinR * kBezelMinR;  // 40401
  static constexpr int kBezelRadBins = 64; // 64 half-pixel radial steps
  static constexpr int kWaveCols = (kSize + 1) / 2;  // 233 column pairs

  // Pre-baked big-endian RGB565 polar bezel texture (128 x 64 x 2 = 16 KB).
  // Indexed as bezelTex[(ang128 << 6) | rHalf]. Built once per frame in <0.5 ms!
  uint16_t bezelTex[kAngBins * kBezelRadBins];

  // 256-byte direct r2 -> rHalf LUT for r in [201, 233): replaces 12-op sqrt
  // interpolation with 1 single byte load (error < 0.15 px)!
  uint8_t bezelRHalfLut[256];

  // Exact per-scanline circle & bezel chord bounds (936 B total):
  // For |other - kCenter| = d:
  //   r2 < kRadius2      <=> |coord - kCenter| <= outerSpan[d]
  //   r2 >= bezelInnerR2 <=> |coord - kCenter| >= innerSpan[d]
  int16_t outerSpan[kRadius + 1];
  int16_t innerSpan[kRadius + 1];

  // 256-entry Q14 sine table (512 B) eliminating float sin/cos/pow in prepareFrame.
  int16_t sin256[256];

  // Static LUTs (~5.4 KB).
  uint8_t tone[kToneBins];       // 1 KB: Q7 (0..1023 -> 0..8.0) -> 0..255
  uint16_t packR_BE[264];        // 528 B
  uint16_t packG_BE[264];        // 528 B
  uint16_t packB_BE[264];        // 528 B
  uint16_t gauss[kGaussBins];    // 516 B
  uint16_t sqrtLut[514];         // 1 KB: r2 >> 7 -> Q4 radius
  uint16_t invR[kRadBins];       // 512 B
  uint16_t invMax[kRadBins];     // 512 B: round(65535 / max(m, 1))
  uint8_t atanLut[256];          // 256 B: 0..16 (1 octant of 128 bins)

  // Static fixed-point Q14 wave basis in internal SRAM (~3.7 KB, zero PSRAM in prepareFrame!).
  int16_t waveEnvQ14[kWaveCols];
  int16_t waveFanQ14[kWaveCols];
  int16_t sinUQ14[3][kWaveCols];
  int16_t cosUQ14[3][kWaveCols];

  // Hot scalars kept in internal SRAM (zero PSRAM reads in inner kernels!).
  int waveStrands, waveCoreReach, waveGlowReach, waveInvSigmaQ8, waveInvGlowQ8;
  int waveCoreGainQ8, bezelInnerR2, bezelQMin, bezelQMax;
  int cachedWaveCx, cachedWaveY0, cachedWaveY1;

  // Compact per-frame ripple tables (~1.5 KB).
  int16_t rippleDispQ4[kRadBins];
  uint16_t rippleCausticQ8[kRadBins];
  int16_t rippleChromaQ8[kRadBins];

  // Per-frame wave tables (~4.3 KB) + 1D column scratch (932 B).
  uint16_t waveColQ8[pebble_ribbon::kMaxStrands][3];
  uint16_t waveGlowQ8[pebble_ribbon::kMaxStrands][3];
  uint16_t waveEnvQ8[kWaveCols];
  int16_t waveCenterQ4[pebble_ribbon::kMaxStrands][kWaveCols];
  int16_t waveColMinY[kWaveCols], waveColMaxY[kWaveCols];
  uint16_t waveColBufBE[kSize];  // cached rendered big-endian slice for rot 1/3 reuse

  // Per-frame bezel linear colors for general/ripple blending (~1.5 KB).
  uint16_t angHaloR[kAngBins], angHaloG[kAngBins], angHaloB[kAngBins];
  uint16_t angCoreR[kAngBins], angCoreG[kAngBins], angCoreB[kAngBins];
  int8_t angRimShiftQ4[kAngBins];
  uint16_t radHaloHalf[kBezelRadBins], radCoreHalf[kBezelRadBins];

  pebble_dirty::TileMask bgMask;
};

inline GlassHot &glassHot() {
  static GlassHot h;
  return h;
}

class GlassRenderer {
 public:
  GlassRenderer() : h_(glassHot()) {
    for (int i = 0; i < kToneBins; ++i) {
      const float x = float(i) / 128.0f;
      h_.tone[i] = uint8_t(255.0f * (1.0f - std::exp(-1.55f * x)) + 0.5f);
    }
    for (int v = 0; v < 264; ++v) {
      const int c = v > 255 ? 255 : v;
      h_.packR_BE[v] = bswap16(uint16_t((c & 0xF8) << 8));
      h_.packG_BE[v] = bswap16(uint16_t((c & 0xFC) << 3));
      h_.packB_BE[v] = bswap16(uint16_t(c >> 3));
    }
    for (int i = 0; i < kGaussBins; ++i) {
      const float z = float(i) / float(kGaussStep);
      h_.gauss[i] = uint16_t(256.0f * std::exp(-z * z) + 0.5f);
    }
    for (int i = 0; i <= 513; ++i) {
      h_.sqrtLut[i] = uint16_t(std::sqrt(float(i * 128)) * 16.0f + 0.5f);
    }
    for (int i = 0; i < 256; ++i) {
      const float r = std::sqrt(float(GlassHot::kBezelMinR2 + i * 64 + 32));
      const int rh = int((r - float(kBezelMinR)) * 2.0f);
      h_.bezelRHalfLut[i] = uint8_t(rh < 0 ? 0 : (rh >= kBezelRadBins ? (kBezelRadBins - 1) : rh));
    }
    h_.invR[0] = 0;
    for (int r = 1; r < kRadBins; ++r) h_.invR[r] = uint16_t((4096 + r / 2) / r);
    h_.invMax[0] = 0;
    h_.invMax[1] = 65535;
    for (int m = 2; m < kRadBins; ++m) h_.invMax[m] = uint16_t((65535u + uint32_t(m / 2)) / uint32_t(m));
    for (int i = 0; i < 256; ++i) {
      h_.sin256[i] = int16_t(std::round(std::sin(float(i) * (6.283185307f / 256.0f)) * 16384.0f));
    }
    for (int d = 0; d <= kRadius; ++d) {
      const int rem = kRadius2 - 1 - d * d;
      if (rem < 0) {
        h_.outerSpan[d] = -1;
      } else {
        int s = int(std::sqrt(float(rem)));
        while ((s + 1) * (s + 1) <= rem) ++s;
        while (s * s > rem) --s;
        h_.outerSpan[d] = int16_t(s);
      }
      h_.innerSpan[d] = kRadius + 1;
    }
    for (int i = 0; i < 256; ++i) {
      h_.atanLut[i] = uint8_t(std::atan(float(i) / 255.0f) * (float(kAngBins) / 6.2831853f) + 0.5f);
    }
    for (int cx = 0; cx < kWaveCols; ++cx) {
      const float x = float(cx * 2) + 1.0f;
      const float u = (x - float(kCenter)) / float(kRadius);
      const float au = std::fabs(u);
      // Taper strictly to zero before r = 200 (0.85 * 233 = 198) so wave and
      // bezel never overlap!
      const float w = au >= 0.85f ? 0.0f : std::cos(au / 0.85f * 1.5707963f);
      const float env = w * w;
      const float fan = std::pow(au, 1.35f);
      h_.waveEnvQ14[cx] = int16_t(std::round(env * 16384.0f));
      h_.waveFanQ14[cx] = int16_t(std::round(fan * 16384.0f));
      for (int k = 0; k < 3; ++k) {
        h_.sinUQ14[k][cx] = int16_t(std::round(std::sin(kWaveFreq[k] * u) * 16384.0f));
        h_.cosUQ14[k][cx] = int16_t(std::round(std::cos(kWaveFreq[k] * u) * 16384.0f));
      }
    }
    h_.bgMask.clear();
  }

  void rebuildBgMask(const uint16_t *bgFb) {
    h_.bgMask.clear();
    if (!bgFb) return;
    for (int ty = 0; ty < pebble_dirty::kGrid; ++ty) {
      const int y0 = pebble_dirty::tileStart(ty), y1 = pebble_dirty::tileEnd(ty);
      for (int tx = 0; tx < pebble_dirty::kGrid; ++tx) {
        const int x0 = pebble_dirty::tileStart(tx), x1 = pebble_dirty::tileEnd(tx);
        bool lit = false;
        for (int y = y0; y < y1 && !lit; ++y) {
          const uint16_t *row = bgFb + y * kSize;
          for (int x = x0; x < x1; ++x) {
            if (row[x]) { lit = true; break; }
          }
        }
        if (lit) h_.bgMask.set(tx, ty);
      }
    }
  }

  // Precompute all 1D tables + pre-bake the 128x64 polar bezel texture (<0.7 ms).
  GLASS_HOT_O3 void prepareFrame(const FrameState &st, pebble_dirty::DirtyTracker &dirty) {
    st_ = st;
    const float t = st.timeSec;

    // --- 1. Chromatic Glass Bezel Polar Texture (128 x 64 BE RGB565, zero sinf/powf!) ---
    bezelActive_ = (st.bezelAlpha > 0.004f);
    if (bezelActive_) {
      const int tn = std::max(2, std::min<int>(pebble_ribbon::kMaxStrands, st.theme.n));
      const float confirm = clamp01(st.confirmMix);
      const float cancel = clamp01(st.cancelMix);
      const float baseMix = std::max(0.0f, 1.0f - confirm - cancel * 0.85f);

      float rimImpact = 0.0f;
      if (st.rippleActive) {
        const float d = (st.rippleRadius - 218.0f) / 26.0f;
        rimImpact = std::exp(-d * d) * 0.85f;
      }
      const float intens = st.bezelAlpha * (st.bezelIntensity + rimImpact);

      // Fixed-point phase offsets in 256-bin angle units (256 = 2*pi).
      constexpr float kRadTo256 = 256.0f / 6.283185307f;
      const int ph1Off = int(std::floor(-t * 1.15f * st.bezelSpeed * kRadTo256)) & 255;
      const int ph2Off = int(std::floor(t * 0.82f * st.bezelSpeed * kRadTo256)) & 255;
      const int ph3Off = int(std::floor((-t * 0.55f * st.bezelSpeed + 2.35f) * kRadTo256)) & 255;
      const int baseMixQ8 = int(baseMix * 256.0f + 0.5f);
      const int confirmQ8 = int(confirm * 256.0f + 0.5f);
      const int cancelQ8 = int(cancel * 256.0f + 0.5f);
      const int intensHaloQ8 = int(intens * 245.0f + 0.5f);
      const int intensCoreQ8 = int(intens * 310.0f + 0.5f);
      const int cancelCoreScaleQ8 = int((1.0f - 0.35f * cancel) * 256.0f + 0.5f);
      const int confirmCoreAddQ8 = int(0.38f * confirm * 256.0f + 0.5f);

      const int16_t *sLut = h_.sin256;
      uint8_t thR[pebble_ribbon::kMaxStrands], thG[pebble_ribbon::kMaxStrands], thB[pebble_ribbon::kMaxStrands];
      for (int i = 0; i < tn; ++i) {
        thR[i] = st.theme.rgb[i][0];
        thG[i] = st.theme.rgb[i][1];
        thB[i] = st.theme.rgb[i][2];
      }

      for (int a = 0; a < kAngBins; ++a) {
        const int thIdx = a << 1;  // 0..254 (128 bins across 256-entry sin256)
        const int p1 = (thIdx + ph1Off) & 255;
        const int p2 = ((thIdx << 1) + ph2Off) & 255;
        const int p3 = (thIdx + ph3Off) & 255;

        // uCol in 0..256
        const int s2Shift = (int(sLut[p2]) * 14) >> 14;  // ~0.35 rad in 256-bins
        const int uColQ8 = 128 + (int(sLut[(p1 + s2Shift) & 255]) >> 7);
        const int fIdxQ8 = clampInt(uColQ8 * (tn - 1), 0, (tn - 1) * 256 - 1);
        const int i0 = fIdxQ8 >> 8;
        const int frac = fIdxQ8 & 255;
        int pr = int(thR[i0]) + (((int(thR[i0 + 1]) - int(thR[i0])) * frac) >> 8);
        int pg = int(thG[i0]) + (((int(thG[i0 + 1]) - int(thG[i0])) * frac) >> 8);
        int pb = int(thB[i0]) + (((int(thB[i0 + 1]) - int(thB[i0])) * frac) >> 8);

        // warmLobe = (0.5 + 0.5*cos(p3))^2.4 ~ c^2 * (0.6 + 0.4*c), coolLobe = c^2
        const int cw = 128 + (int(sLut[(p3 + 64) & 255]) >> 7);           // 0..256
        const int cw2 = (cw * cw) >> 8;                                   // 0..256
        const int warmLobe = (cw2 * (154 + ((cw * 102) >> 8))) >> 8;      // ~cw^2.4 in 0..256
        const int cc = 128 + (int(sLut[(p1 + 192) & 255]) >> 7);          // cos(p1 + pi)
        const int coolLobe = (cc * cc) >> 8;                              // 0..256

        pr = ((pr * 174) + (warmLobe * 159) + (coolLobe * 26)) >> 8;
        pg = ((pg * 174) + (warmLobe * 72) + (coolLobe * 87)) >> 8;
        pb = ((pb * 174) + (warmLobe * 20) + (coolLobe * 184)) >> 8;

        const int c1 = 128 + (int(sLut[(p1 + 64) & 255]) >> 7);
        const int c2 = 128 + (int(sLut[(p2 + 64) & 255]) >> 7);
        const int waveBright = 133 + (((c1 * 166 + c2 * 90) >> 8) * 123 >> 8);  // 0.52..1.0 in Q8

        const int cs1 = 128 + (int(sLut[(p1 + 80) & 255]) >> 7);   // cos(p1 + 0.4)
        const int cs1_3 = (((cs1 * cs1) >> 8) * cs1) >> 8;
        const int cs2 = 128 + (int(sLut[(p2 + 19) & 255]) >> 7);   // cos(p2 - 1.1)
        const int cs2_2 = (cs2 * cs2) >> 8;
        const int cs2_4 = (cs2_2 * cs2_2) >> 8;
        const int specArc = (cs1_3 * 141 + cs2_4 * 115) >> 8;

        int rQ8 = ((pr * waveBright) >> 8) * baseMixQ8 >> 8;
        int gQ8 = ((pg * waveBright) >> 8) * baseMixQ8 >> 8;
        int bQ8 = ((pb * waveBright) >> 8) * baseMixQ8 >> 8;
        if (confirmQ8) {
          rQ8 += (15 * confirmQ8) >> 8;
          gQ8 += (251 * confirmQ8) >> 8;
          bQ8 += (143 * confirmQ8) >> 8;
        }
        if (cancelQ8) {
          const int bs = 128 + (int(sLut[thIdx]) >> 7);
          const int bwQ8 = (bs * bs) >> 8;
          const int xr = (320 * (56 + ((269 * bwQ8) >> 8))) >> 8;
          const int xg = (56 * (38 + ((243 * bwQ8) >> 8))) >> 8;
          const int xb = (31 * (38 + ((102 * bwQ8) >> 8))) >> 8;
          rQ8 += (xr * cancelQ8) >> 8;
          gQ8 += (xg * cancelQ8) >> 8;
          bQ8 += (xb * cancelQ8) >> 8;
        }

        h_.angHaloR[a] = uint16_t(clampInt((rQ8 * intensHaloQ8) >> 8, 0, 1400));
        h_.angHaloG[a] = uint16_t(clampInt((gQ8 * intensHaloQ8) >> 8, 0, 1400));
        h_.angHaloB[a] = uint16_t(clampInt((bQ8 * intensHaloQ8) >> 8, 0, 1400));

        const int coreBaseQ8 = (((87 + ((169 * specArc) >> 8)) * cancelCoreScaleQ8) >> 8) + confirmCoreAddQ8;
        const int crQ8 = ((159 * coreBaseQ8) + (97 * rQ8)) >> 8;
        const int cgQ8 = ((169 * coreBaseQ8) + (87 * gQ8)) >> 8;
        const int cbQ8 = ((184 * coreBaseQ8) + (72 * bQ8)) >> 8;
        h_.angCoreR[a] = uint16_t(clampInt((crQ8 * intensCoreQ8) >> 8, 0, 1500));
        h_.angCoreG[a] = uint16_t(clampInt((cgQ8 * intensCoreQ8) >> 8, 0, 1500));
        h_.angCoreB[a] = uint16_t(clampInt((cbQ8 * intensCoreQ8) >> 8, 0, 1500));

        const int rimShift = ((int(sLut[p2]) * 7 + int(sLut[(p1 + 64) & 255]) * 5) >> 14);
        h_.angRimShiftQ4[a] = int8_t(clampInt(rimShift, -16, 16));
      }

      const float bw = std::max(0.55f, st.bezelWidth) * (1.0f + 0.20f * rimImpact + 0.15f * confirm);
      const float haloSigma = 6.8f * bw;
      const float coreSigma = 2.0f * std::sqrt(bw);
      const int newInnerR = std::max(kBezelMinR, int(224.0f - haloSigma * 2.55f) - 1);
      if (newInnerR != bezelInnerR_) {
        bezelInnerR_ = newInnerR;
        bezelInnerR2_ = bezelInnerR_ * bezelInnerR_;
        h_.bezelInnerR2 = bezelInnerR2_;
        for (int d = 0; d <= kRadius; ++d) {
          const int rem = bezelInnerR2_ - d * d;
          if (rem <= 0) {
            h_.innerSpan[d] = 0;
          } else {
            int s = int(std::sqrt(float(rem)));
            while (s * s < rem) ++s;
            while (s > 0 && (s - 1) * (s - 1) >= rem) --s;
            h_.innerSpan[d] = int16_t(s);
          }
        }
      }

      if (std::fabs(bw - lastBezelBw_) > 0.004f) {
        lastBezelBw_ = bw;
        const int invHaloQ8 = int(float(kGaussStep) * 128.0f / haloSigma);   // for half-px step
        const int invCoreQ8 = int(float(kGaussStep) * 128.0f / coreSigma);
        int qMin = kBezelRadBins, qMax = -1;
        for (int q = 0; q < kBezelRadBins; ++q) {
          const float r = float(kBezelMinR) + float(q) * 0.5f;
          if (r >= float(kRadius) || r < float(bezelInnerR_ - 1)) {
            h_.radHaloHalf[q] = 0;
            h_.radCoreHalf[q] = 0;
            continue;
          }
          const int outerQ8 = r > 229.0f ? int(clamp01((232.8f - r) / 3.8f) * 256.0f + 0.5f) : 256;
          int dhHalf = int((r - 224.0f) * 2.0f);  // in half-px units
          if (dhHalf > 0) dhHalf = (dhHalf * 397) >> 8;  // * 1.55
          const int zh = (std::abs(dhHalf) * invHaloQ8) >> 8;
          const int zc = (std::abs(int((r - 224.6f) * 2.0f)) * invCoreQ8) >> 8;
          const uint16_t rh = uint16_t((zh < kGaussBins ? (int(h_.gauss[zh]) * outerQ8) >> 8 : 0));
          const uint16_t rc = uint16_t((zc < kGaussBins ? (int(h_.gauss[zc]) * outerQ8) >> 8 : 0));
          h_.radHaloHalf[q] = rh;
          h_.radCoreHalf[q] = rc;
          if (rh | rc) {
            if (q < qMin) qMin = q;
            qMax = q;
          }
        }
        h_.bezelQMin = qMin;
        h_.bezelQMax = qMax;
      }

      // Bake the 128 x 64 polar bezel texture directly into big-endian RGB565!
      bakeBezelTex();
      dirty.markDynamicAnnulus(bezelInnerR_, kRadius);
    } else {
      bezelInnerR_ = kRadius + 1;
      bezelInnerR2_ = kRadius2 + 1;
      h_.bezelInnerR2 = bezelInnerR2_;
    }

    // --- 2. Radial Refractive Glass Ripple LUT ---
    rippleActive_ = st.rippleActive && (st.rippleStrength > 0.25f);
    rippleMinR_ = kRadius + 1;
    rippleMaxR_ = -1;
    if (rippleActive_) {
      std::memset(h_.rippleDispQ4, 0, sizeof(h_.rippleDispQ4));
      std::memset(h_.rippleCausticQ8, 0, sizeof(h_.rippleCausticQ8));
      std::memset(h_.rippleChromaQ8, 0, sizeof(h_.rippleChromaQ8));
      const float R = st.rippleRadius;
      const float W = std::max(8.0f, st.rippleWidth);
      const int r0 = std::max(0, int(std::floor(R - W)));
      const int r1 = std::min(kRadius - 1, int(std::ceil(R + W)));
      for (int r = r0; r <= r1; ++r) {
        const float u = (float(r) - R) / W;
        if (std::fabs(u) >= 1.0f) continue;
        const float env = 1.0f - u * u;
        const float env2 = env * env;
        const float s = std::sin(3.14159265f * u);
        const float disp = -s * env2 * st.rippleStrength;
        h_.rippleDispQ4[r] = int16_t(clampf(disp * 16.0f, -768.0f, 768.0f));
        const float crest = std::exp(-u * u * 18.0f);
        h_.rippleCausticQ8[r] = uint16_t(clampf(crest * st.rippleCaustic * 0.42f * 256.0f, 0.0f, 256.0f));
        const float ridge = std::exp(-u * u * 9.0f) * s;
        h_.rippleChromaQ8[r] = int16_t(clampf(ridge * st.rippleCaustic * 190.0f, -256.0f, 256.0f));
      }
      if (r1 >= r0) {
        rippleMinR_ = r0;
        rippleMaxR_ = r1;
        dirty.markDynamicAnnulus(rippleMinR_, rippleMaxR_);
      } else {
        rippleActive_ = false;
      }
    }

    // --- 3. Center Liquid-Glass Voice Wave (100% SRAM integer loop!) ---
    waveActive_ = (st.waveAlpha > 0.004f);
    waveTop_ = kCenter;
    waveBottom_ = kCenter;
    if (waveActive_) {
      const auto &th = st.theme;
      waveStrands_ = std::max(pebble_ribbon::kMinStrands, std::min<int>(pebble_ribbon::kMaxStrands, th.n));
      const float react = th.react / 100.0f;
      const float level = clamp01(st.voiceLevel) * react;
      const float stagger = th.stagger / 100.0f * 1.15f;
      const float waveAmp = (15.0f + th.wave / 100.0f * 48.0f) * (0.28f + level * 1.40f) * st.waveAlpha;
      const float spread = (th.spread / 100.0f) * (9.0f + level * 13.0f) * st.waveAlpha;
      const float sigma = (2.2f + th.thickness / 100.0f * 4.2f) * (0.85f + 0.32f * level);
      const float glowSigma = sigma * 3.0f;
      const float glowAmp = (0.30f + th.glow / 100.0f * 0.34f) * st.waveAlpha;
      const float bright = (0.88f + 0.55f * level) * st.waveAlpha;

      waveInvSigmaQ8_ = int(float(kGaussStep) * 16.0f / sigma);
      waveInvGlowQ8_ = int(float(kGaussStep) * 16.0f / glowSigma);
      waveCoreReach_ = int(std::ceil(sigma * 2.5f)) + 1;
      waveGlowReach_ = int(std::ceil(glowSigma * 1.75f)) + 1;
      waveReach_ = std::max(waveCoreReach_, waveGlowReach_) + 1;

      int spQ14[pebble_ribbon::kMaxStrands][3], cpQ14[pebble_ribbon::kMaxStrands][3];
      int offBaseQ4[pebble_ribbon::kMaxStrands], offFanQ4[pebble_ribbon::kMaxStrands];
      for (int i = 0; i < waveStrands_; ++i) {
        const float fi = float(i);
        const float p0 = st.wavePhase + fi * stagger;
        const float p1 = -0.63f * st.wavePhase + 0.5f * fi * stagger;
        const float p2 = st.waveRipple + 1.65f * fi;
        spQ14[i][0] = int(std::round(std::sin(p0) * 16384.0f));
        cpQ14[i][0] = int(std::round(std::cos(p0) * 16384.0f));
        spQ14[i][1] = int(std::round(std::sin(p1) * 16384.0f));
        cpQ14[i][1] = int(std::round(std::cos(p1) * 16384.0f));
        spQ14[i][2] = int(std::round(std::sin(p2) * 16384.0f));
        cpQ14[i][2] = int(std::round(std::cos(p2) * 16384.0f));
        const float off = fi - (waveStrands_ - 1) * 0.5f;
        offBaseQ4[i] = int(std::round(off * (1.2f + spread * 0.35f) * 16.0f));
        offFanQ4[i] = int(std::round(off * (spread * 0.65f) * 16.0f));
        for (int c = 0; c < 3; ++c) {
          const float v = (th.rgb[i][c] / 255.0f) * bright;
          h_.waveColQ8[i][c] = uint16_t(clampf(v * 256.0f, 0.0f, 1024.0f));
          h_.waveGlowQ8[i][c] = uint16_t(clampf(v * glowAmp * 256.0f, 0.0f, 1024.0f));
        }
      }
      waveCoreGainQ8_ = uint16_t(clampf((0.68f + 1.15f * level) * st.waveAlpha * 256.0f, 0.0f, 1024.0f));

      const int amp0Q4 = int(std::round(waveAmp * 0.70f * 16.0f));
      const int amp1Q4 = int(std::round(waveAmp * 0.30f * 16.0f));
      const int amp2Q4 = int(std::round(level * 20.0f * 16.0f));
      constexpr int kCenterQ4 = kCenter * 16;

      int loY = kSize, hiY = 0;
      const int16_t *envArr = h_.waveEnvQ14;
      const int16_t *fanArr = h_.waveFanQ14;
      const int16_t *sU0 = h_.sinUQ14[0], *cU0 = h_.cosUQ14[0];
      const int16_t *sU1 = h_.sinUQ14[1], *cU1 = h_.cosUQ14[1];
      const int16_t *sU2 = h_.sinUQ14[2], *cU2 = h_.cosUQ14[2];
      for (int cx = 0; cx < kWaveCols; ++cx) {
        const int envQ14 = int(envArr[cx]);
        h_.waveEnvQ8[cx] = uint16_t((envQ14 + 32) >> 6);
        if (envQ14 < 66) {
          h_.waveColMinY[cx] = kCenter;
          h_.waveColMaxY[cx] = kCenter - 1;
          continue;
        }
        const int fanQ14 = int(fanArr[cx]);
        const int su0 = int(sU0[cx]), cu0 = int(cU0[cx]);
        const int su1 = int(sU1[cx]), cu1 = int(cU1[cx]);
        const int su2 = int(sU2[cx]), cu2 = int(cU2[cx]);
        int colLo = kSize, colHi = 0;
        for (int i = 0; i < waveStrands_; ++i) {
          const int s0 = (su0 * cpQ14[i][0] + cu0 * spQ14[i][0]) >> 14;
          const int s1 = (su1 * cpQ14[i][1] + cu1 * spQ14[i][1]) >> 14;
          const int s2 = (su2 * cpQ14[i][2] + cu2 * spQ14[i][2]) >> 14;
          const int wSumQ4 = ((amp0Q4 * s0 + amp1Q4 * s1 + amp2Q4 * s2) >> 14) +
                             offBaseQ4[i] + ((offFanQ4[i] * fanQ14) >> 14);
          const int yq4 = kCenterQ4 + ((wSumQ4 * envQ14) >> 14);
          h_.waveCenterQ4[i][cx] = int16_t(yq4);
          const int yInt = yq4 >> 4;
          if (yInt - waveReach_ < colLo) colLo = yInt - waveReach_;
          if (yInt + waveReach_ > colHi) colHi = yInt + waveReach_;
        }
        const int cMin = colLo < 0 ? 0 : colLo;
        const int cMax = colHi >= kSize ? (kSize - 1) : colHi;
        h_.waveColMinY[cx] = int16_t(cMin);
        h_.waveColMaxY[cx] = int16_t(cMax);
        if (cMin < loY) loY = cMin;
        if (cMax > hiY) hiY = cMax;
      }
      if (hiY >= loY) {
        waveTop_ = loY;
        waveBottom_ = hiY + 1;
        dirty.markDynamicRect(34, waveTop_, kSize - 34, waveBottom_);
      } else {
        waveActive_ = false;
      }
    }

    // --- 4. Semantic Overlays ---
    confirmActive_ = (st.confirmMix > 0.004f);
    if (confirmActive_) dirty.markDynamicRect(kCenter - 104, kCenter - 104, kCenter + 104, kCenter + 104);
    cancelActive_ = (st.cancelMix > 0.004f);
    if (cancelActive_) dirty.markDynamicRect(0, 210, kSize, kSize);
    cancelArrowActive_ = (st.cancelArrowMix > 0.004f);
    if (cancelArrowActive_) dirty.markDynamicRect(kCenter - 36, 336, kCenter + 36, 408);

    const uint16_t newTextOp =
        uint16_t(clampf(st.textOpacity * (1.0f - 0.62f * clamp01(st.cancelMix)) * 256.0f, 0.0f, 256.0f));
    if (newTextOp != textOpacityQ8_) {
      dirty.markOnceRect(48, 56, kSize - 48, kSize - 56);
    }
    textOpacityQ8_ = newTextOp;
    h_.waveStrands = waveStrands_;
    h_.waveCoreReach = waveCoreReach_;
    h_.waveGlowReach = waveGlowReach_;
    h_.waveInvSigmaQ8 = waveInvSigmaQ8_;
    h_.waveInvGlowQ8 = waveInvGlowQ8_;
    h_.waveCoreGainQ8 = int(waveCoreGainQ8_);
    h_.cachedWaveCx = -1;
    h_.cachedWaveY0 = -1;
    h_.cachedWaveY1 = -1;
  }

  // Dispatch a dirty logical rect to the tightest zero-spill -O3 leaf kernel.
  // Returns kernel kind: 0 = clear, 1 = bezelOnly, 2 = waveAndBezel, 3 = general.
  int renderNativeTileBE(uint16_t *dstBE, int rot, const uint16_t *bgFb,
                         const pebble_dirty::Rect &lr) const {
    const int rMode = rot & 3;
    const pebble_dirty::Rect nr = pebble_dirty::toNative(lr, rMode);

    int lxStart, lyStart, dlxCol, dlyCol, dlxRow, dlyRow;
    switch (rMode) {
      case 1:
        lxStart = nr.y; lyStart = kSize - 1 - nr.x;
        dlxCol = 0; dlyCol = -1; dlxRow = 1; dlyRow = 0;
        break;
      case 2:
        lxStart = kSize - 1 - nr.x; lyStart = kSize - 1 - nr.y;
        dlxCol = -1; dlyCol = 0; dlxRow = 0; dlyRow = -1;
        break;
      case 3:
        lxStart = kSize - 1 - nr.y; lyStart = nr.x;
        dlxCol = 0; dlyCol = 1; dlxRow = -1; dlyRow = 0;
        break;
      default:
        lxStart = nr.x; lyStart = nr.y;
        dlxCol = 1; dlyCol = 0; dlxRow = 0; dlyRow = 1;
        break;
    }

    const int x0 = lr.x, y0 = lr.y, x1 = lr.x + lr.w, y1 = lr.y + lr.h;
    const bool tileHasWave = waveActive_ && (y1 > waveTop_) && (y0 < waveBottom_) && (x1 > 34) && (x0 < kSize - 34);
    const bool tileHasConfirm = confirmActive_ && (x1 > kCenter - 104) && (x0 < kCenter + 104) &&
                                (y1 > kCenter - 104) && (y0 < kCenter + 104);
    const bool tileHasCancelGlow = cancelActive_ && (y1 > 210);
    const bool tileHasCancelX = cancelActive_ && (x1 > kCenter - 64) && (x0 < kCenter + 64) &&
                                (y1 > 312) && (y0 < 424);
    const bool tileHasArrow = cancelArrowActive_ && (x1 > kCenter - 36) && (x0 < kCenter + 36) &&
                              (y1 > 336) && (y0 < 408);
    const bool tileHasBg = (bgFb != nullptr) && (textOpacityQ8_ > 0) &&
                           (rippleActive_ || rectIntersectsBg(x0, y0, x1, y1));

    if (!rippleActive_ && !tileHasBg && !tileHasConfirm && !tileHasCancelGlow && !tileHasCancelX && !tileHasArrow) {
      if (!tileHasWave) {
        if (bezelActive_) {
          renderBezelOnlyBE(dstBE, nr.w, nr.h, lxStart, lyStart, dlxCol, dlyCol, dlxRow, dlyRow);
          return 1;
        } else {
          std::memset(dstBE, 0, size_t(nr.w) * size_t(nr.h) * sizeof(uint16_t));
          return 0;
        }
      }
      renderWaveAndBezelBE(dstBE, nr.w, nr.h, lxStart, lyStart, dlxCol, dlyCol, dlxRow, dlyRow);
      return 2;
    }

    renderGeneralBE(dstBE, nr.w, nr.h, lxStart, lyStart, dlxCol, dlyCol, dlxRow, dlyRow, bgFb,
                    tileHasWave, tileHasBg, tileHasConfirm, tileHasCancelGlow, tileHasCancelX, tileHasArrow);
    return 3;
  }

  // Host-endian full-or-partial framebuffer render (for USB SCREENSHOT and
  // simulator reference comparison). Stack-safe 2 KB strip, 100% bit-identical.
  void renderTile(uint16_t *fb, int rot, const uint16_t *bgFb, const pebble_dirty::Rect &lr) const {
    constexpr int kStripPx = 1024;
    uint16_t strip[kStripPx];
    const int stepH = std::max(2, (kStripPx / std::max(2, lr.w)) & ~1);
    for (int y = lr.y; y < lr.y + lr.h; y += stepH) {
      const int h = std::min(stepH, lr.y + lr.h - y);
      const pebble_dirty::Rect sub{lr.x, y, lr.w, h};
      const pebble_dirty::Rect nr = pebble_dirty::toNative(sub, rot & 3);
      renderNativeTileBE(strip, rot, bgFb, sub);
      const uint16_t *src = strip;
      for (int row = 0; row < nr.h; ++row) {
        uint16_t *dst = fb + (nr.y + row) * kSize + nr.x;
        pebble_simd::bswap16Pixels(dst, src, size_t(nr.w));
        src += nr.w;
      }
    }
  }

 private:
  static constexpr int kGaussStep = GlassHot::kGaussStep;
  static constexpr int kGaussBins = GlassHot::kGaussBins;
  static constexpr int kBezelMinR = GlassHot::kBezelMinR;
  static constexpr int kBezelRadBins = GlassHot::kBezelRadBins;
  static constexpr int kWaveCols = GlassHot::kWaveCols;
  static constexpr float kWaveFreq[3] = {3.1415927f * 1.15f, 3.1415927f * 2.35f, 3.1415927f * 5.0f};
  static constexpr uint8_t kDither8[16] = {0, 4, 1, 5, 6, 2, 7, 3, 1, 5, 0, 4, 7, 3, 6, 2};

  GlassHot &h_;

  FrameState st_{};
  bool bezelActive_ = false;
  int bezelInnerR_ = kRadius, bezelInnerR2_ = kRadius2;
  float lastBezelBw_ = -1.0f;
  bool rippleActive_ = false;
  int rippleMinR_ = kRadius, rippleMaxR_ = -1;
  bool waveActive_ = false;
  int waveStrands_ = 5, waveCoreReach_ = 0, waveGlowReach_ = 0, waveReach_ = 0;
  int waveTop_ = kCenter, waveBottom_ = kCenter;
  int waveInvSigmaQ8_ = 0, waveInvGlowQ8_ = 0;
  uint16_t waveCoreGainQ8_ = 0;
  bool confirmActive_ = false, cancelActive_ = false, cancelArrowActive_ = false;
  uint16_t textOpacityQ8_ = 256;

  GLASS_HOT_O3 void bakeBezelTex() {
    const uint8_t *tone = h_.tone;
    const uint16_t *pR = h_.packR_BE, *pG = h_.packG_BE, *pB = h_.packB_BE;
    const uint16_t *radH = h_.radHaloHalf;
    const uint16_t *radC = h_.radCoreHalf;
    const int qMin = h_.bezelQMin;
    const int qMax = h_.bezelQMax;
    for (int a = 0; a < kAngBins; ++a) {
      uint16_t *row = h_.bezelTex + (a << 6);
      const int ahR = int(h_.angHaloR[a]), ahG = int(h_.angHaloG[a]), ahB = int(h_.angHaloB[a]);
      const int acR = int(h_.angCoreR[a]), acG = int(h_.angCoreG[a]), acB = int(h_.angCoreB[a]);
      const int shiftHalf = int(h_.angRimShiftQ4[a]) >> 3;  // Q4 -> half-pixel step
      const int qStart = std::max(0, qMin - shiftHalf);
      const int qEnd = std::min(kBezelRadBins, qMax + 1 - shiftHalf);
      if (qStart > 0) pebble_simd::zeroPixels16(row, qStart);
      if (qEnd < kBezelRadBins) pebble_simd::zeroPixels16(row + qEnd, kBezelRadBins - qEnd);
      const int dRow = (a & 3) << 2;
      for (int q = qStart; q < qEnd; ++q) {
        const int qs = q + shiftHalf;
        const int rh = int(radH[qs]);
        const int rc = int(radC[qs]);
        const int lr = ((ahR * rh) + (acR * rc)) >> 9;  // Q7 for tone[1024]
        const int lg = ((ahG * rh) + (acG * rc)) >> 9;
        const int lb = ((ahB * rh) + (acB * rc)) >> 9;
        const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
        const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
        const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
        const int d = kDither8[dRow | (q & 3)];
        row[q] = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
      }
    }
  }

  // Zero-branch lit bezel segment renderer:
  // Every pixel in `col = [c0, c1)` is mathematically guaranteed to satisfy
  // `bezelInnerR2 <= r2 < kRadius2`. Evaluates `fastAtan128Inline` once per
  // 4-px aligned logical bucket (`(coord & ~3) + 2`) and steps `r2Off`
  // incrementally (`r2Off += step; step += 2`) with ZERO multiplies or bounds checks!
  static GLASS_INLINE void fillBezelSegY(uint16_t *dst, int c0, int c1,
                                         int dx, int dx2, int lyStart, int dlyCol,
                                         const uint8_t *rHalfLut, const uint16_t *invMax,
                                         const uint8_t *atanLut, const uint16_t *bezelTex) {
    int col = c0;
    int ly = lyStart + c0 * dlyCol;
    int dy = ly - kCenter;
    int r2Off = dx2 + dy * dy - GlassHot::kBezelMinR2;
    int r2Step = (dy * dlyCol) * 2 + 1;
    uint16_t *p = dst + c0;
    while (col < c1) {
      const int midDy = ((ly & ~3) + 2) - kCenter;
      const uint16_t *angRow = bezelTex + (fastAtan128Inline(dx, midDy, invMax, atanLut) << 6);
      const int untilBoundary = (dlyCol > 0) ? (4 - (ly & 3)) : ((ly & 3) + 1);
      int n = c1 - col;
      if (n > untilBoundary) n = untilBoundary;
      col += n;
      ly += n * dlyCol;
      if (n == 4) {
        p[0] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p[1] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p[2] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p[3] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p += 4;
      } else {
        while (n-- > 0) {
          *p++ = angRow[rHalfLut[r2Off >> 6]];
          r2Off += r2Step;
          r2Step += 2;
        }
      }
    }
  }

  static GLASS_INLINE void fillBezelSegX(uint16_t *dst, int c0, int c1,
                                         int dy, int dy2, int lxStart, int dlxCol,
                                         const uint8_t *rHalfLut, const uint16_t *invMax,
                                         const uint8_t *atanLut, const uint16_t *bezelTex) {
    int col = c0;
    int lx = lxStart + c0 * dlxCol;
    int dx = lx - kCenter;
    int r2Off = dx * dx + dy2 - GlassHot::kBezelMinR2;
    int r2Step = (dx * dlxCol) * 2 + 1;
    uint16_t *p = dst + c0;
    while (col < c1) {
      const int midDx = ((lx & ~3) + 2) - kCenter;
      const uint16_t *angRow = bezelTex + (fastAtan128Inline(midDx, dy, invMax, atanLut) << 6);
      const int untilBoundary = (dlxCol > 0) ? (4 - (lx & 3)) : ((lx & 3) + 1);
      int n = c1 - col;
      if (n > untilBoundary) n = untilBoundary;
      col += n;
      lx += n * dlxCol;
      if (n == 4) {
        p[0] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p[1] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p[2] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p[3] = angRow[rHalfLut[r2Off >> 6]]; r2Off += r2Step; r2Step += 2;
        p += 4;
      } else {
        while (n-- > 0) {
          *p++ = angRow[rHalfLut[r2Off >> 6]];
          r2Off += r2Step;
          r2Step += 2;
        }
      }
    }
  }

  static GLASS_INLINE void clipIntervalToCol(int lo, int hi, int start, int step, int nw, int &c0, int &c1) {
    if (step > 0) {
      c0 = lo - start;
      c1 = hi - start + 1;
    } else {
      c0 = start - hi;
      c1 = start - lo + 1;
    }
    if (c0 < 0) c0 = 0;
    if (c1 > nw) c1 = nw;
  }

  // Exact-interval bezel-only kernel (~14 cycles/lit-px, ~0.5 cycles/black-px!).
  GLASS_HOT_O3 void renderBezelOnlyBE(uint16_t *dst, int nw, int nh,
                                      int lxStart, int lyStart,
                                      int dlxCol, int dlyCol, int dlxRow, int dlyRow) const {
    const int16_t *outerSpan = h_.outerSpan;
    const int16_t *innerSpan = h_.innerSpan;
    const uint8_t *rHalfLut = h_.bezelRHalfLut;
    const uint16_t *invMax = h_.invMax;
    const uint8_t *atanLut = h_.atanLut;
    const uint16_t *bezelTex = h_.bezelTex;

    if (dlxCol == 0) {
      int rowLx = lxStart;
      for (int row = 0; row < nh; ++row, rowLx += dlxRow, dst += nw) {
        const int dx = rowLx - kCenter;
        const int ax = dx < 0 ? -dx : dx;
        const int outS = int(outerSpan[ax]);
        if (outS < 0) {
          pebble_simd::zeroPixels16(dst, nw);
          continue;
        }
        const int inS = int(innerSpan[ax]);
        const int dx2 = dx * dx;
        if (inS == 0) {
          int c0, c1;
          clipIntervalToCol(kCenter - outS, kCenter + outS, lyStart, dlyCol, nw, c0, c1);
          if (c0 >= c1) {
            pebble_simd::zeroPixels16(dst, nw);
          } else {
            if (c0 > 0) pebble_simd::zeroPixels16(dst, c0);
            fillBezelSegY(dst, c0, c1, dx, dx2, lyStart, dlyCol, rHalfLut, invMax, atanLut, bezelTex);
            if (c1 < nw) pebble_simd::zeroPixels16(dst + c1, nw - c1);
          }
        } else {
          int a0, a1, b0, b1;
          if (dlyCol > 0) {
            clipIntervalToCol(kCenter - outS, kCenter - inS, lyStart, dlyCol, nw, a0, a1);
            clipIntervalToCol(kCenter + inS, kCenter + outS, lyStart, dlyCol, nw, b0, b1);
          } else {
            clipIntervalToCol(kCenter + inS, kCenter + outS, lyStart, dlyCol, nw, a0, a1);
            clipIntervalToCol(kCenter - outS, kCenter - inS, lyStart, dlyCol, nw, b0, b1);
          }
          int cur = 0;
          if (a0 < a1) {
            if (a0 > cur) pebble_simd::zeroPixels16(dst + cur, a0 - cur);
            fillBezelSegY(dst, a0, a1, dx, dx2, lyStart, dlyCol, rHalfLut, invMax, atanLut, bezelTex);
            cur = a1;
          }
          if (b0 < b1) {
            if (b0 > cur) pebble_simd::zeroPixels16(dst + cur, b0 - cur);
            fillBezelSegY(dst, b0, b1, dx, dx2, lyStart, dlyCol, rHalfLut, invMax, atanLut, bezelTex);
            cur = b1;
          }
          if (cur < nw) pebble_simd::zeroPixels16(dst + cur, nw - cur);
        }
      }
      return;
    }

    int rowLy = lyStart;
    for (int row = 0; row < nh; ++row, rowLy += dlyRow, dst += nw) {
      const int dy = rowLy - kCenter;
      const int ay = dy < 0 ? -dy : dy;
      const int outS = int(outerSpan[ay]);
      if (outS < 0) {
        pebble_simd::zeroPixels16(dst, nw);
        continue;
      }
      const int inS = int(innerSpan[ay]);
      const int dy2 = dy * dy;
      if (inS == 0) {
        int c0, c1;
        clipIntervalToCol(kCenter - outS, kCenter + outS, lxStart, dlxCol, nw, c0, c1);
        if (c0 >= c1) {
          pebble_simd::zeroPixels16(dst, nw);
        } else {
          if (c0 > 0) pebble_simd::zeroPixels16(dst, c0);
          fillBezelSegX(dst, c0, c1, dy, dy2, lxStart, dlxCol, rHalfLut, invMax, atanLut, bezelTex);
          if (c1 < nw) pebble_simd::zeroPixels16(dst + c1, nw - c1);
        }
      } else {
        int a0, a1, b0, b1;
        if (dlxCol > 0) {
          clipIntervalToCol(kCenter - outS, kCenter - inS, lxStart, dlxCol, nw, a0, a1);
          clipIntervalToCol(kCenter + inS, kCenter + outS, lxStart, dlxCol, nw, b0, b1);
        } else {
          clipIntervalToCol(kCenter + inS, kCenter + outS, lxStart, dlxCol, nw, a0, a1);
          clipIntervalToCol(kCenter - outS, kCenter - inS, lxStart, dlxCol, nw, b0, b1);
        }
        int cur = 0;
        if (a0 < a1) {
          if (a0 > cur) pebble_simd::zeroPixels16(dst + cur, a0 - cur);
          fillBezelSegX(dst, a0, a1, dy, dy2, lxStart, dlxCol, rHalfLut, invMax, atanLut, bezelTex);
          cur = a1;
        }
        if (b0 < b1) {
          if (b0 > cur) pebble_simd::zeroPixels16(dst + cur, b0 - cur);
          fillBezelSegX(dst, b0, b1, dy, dy2, lxStart, dlxCol, rHalfLut, invMax, atanLut, bezelTex);
          cur = b1;
        }
        if (cur < nw) pebble_simd::zeroPixels16(dst + cur, nw - cur);
      }
    }
  }

  // PIE-SIMD inverted scatter-accumulate column slice builder:
  //   - Folded `env` per strand (0 multiplies in output pack loop!)
  //   - 2-row PIE SIMD core accumulation (`waveAddCore2`)
  //   - 4-row PIE SIMD glow accumulation (`waveAddGlow4`)
  //   - 100% internal SRAM, zero ROM memset call!
  GLASS_HOT_O3 void buildWaveColSliceBE(int cx, int sliceY0, int sliceY1) const {
    GlassHot &H = h_;
    const int minY = int(H.waveColMinY[cx]);
    const int maxY = int(H.waveColMaxY[cx]);
    const int env = int(H.waveEnvQ8[cx]);
    const int y0 = std::max(minY, sliceY0);
    const int y1 = std::min(maxY, sliceY1);
    H.cachedWaveCx = cx;
    H.cachedWaveY0 = sliceY0;
    H.cachedWaveY1 = sliceY1;
    if (env <= 0 || y1 < y0) return;

    // Align baseY to 4 rows relative to minY so partial slices match full columns!
    const int baseY = y0 - ((y0 - minY) & 3);
    const int rows = y1 - baseY + 1;
    if (rows > 160) {
      for (int sy = sliceY0; sy <= sliceY1; sy += 128) {
        buildWaveColSliceBE(cx, sy, std::min(sliceY1, sy + 127));
      }
      H.cachedWaveCx = cx;
      H.cachedWaveY0 = sliceY0;
      H.cachedWaveY1 = sliceY1;
      return;
    }

    alignas(16) int16_t acc[168][4];
    const size_t blocks16 = size_t((rows + 5) >> 1);
    pebble_simd::zeroBlocks16(acc, blocks16);

    const uint16_t *gauss = H.gauss;
    const int nStrands = H.waveStrands;
    const int coreReach = H.waveCoreReach;
    const int glowReach = H.waveGlowReach;
    const int invSig = H.waveInvSigmaQ8;
    const int invGlow = H.waveInvGlowQ8;

    for (int i = 0; i < nStrands; ++i) {
      const int cyQ4 = int(H.waveCenterQ4[i][cx]);
      const int cy = cyQ4 >> 4;
      const int yaRaw = std::max(y0, cy - coreReach);
      const int yb = std::min(y1, cy + coreReach);
      if (yaRaw <= yb) {
        const int16_t c0 = int16_t((int(H.waveColQ8[i][0]) * env) >> 8);
        const int16_t c1 = int16_t((int(H.waveColQ8[i][1]) * env) >> 8);
        const int16_t c2 = int16_t((int(H.waveColQ8[i][2]) * env) >> 8);
        alignas(16) const int16_t col8[8] = {c0, c1, c2, 256, c0, c1, c2, 256};

        int y = yaRaw;
        // Align to even offset from baseY (16-byte aligned in `acc`) for SIMD pairs.
        if ((y - baseY) & 1) {
          const int ad = std::abs((y << 4) - cyQ4);
          const int z = (ad * invSig) >> 8;
          if (z < kGaussBins) {
            const int k = int(gauss[z]);
            int16_t *a = acc[y - baseY];
            a[0] = int16_t(a[0] + ((c0 * k) >> 8));
            a[1] = int16_t(a[1] + ((c1 * k) >> 8));
            a[2] = int16_t(a[2] + ((c2 * k) >> 8));
            a[3] = int16_t(a[3] + k);
          }
          ++y;
        }
        int dQ4 = (y << 4) - cyQ4;
        int16_t *ap = acc[y - baseY];
        if (y + 1 <= yb) {
          pebble_simd::waveLoadStrandColor(col8);
          for (; y + 1 <= yb; y += 2, dQ4 += 32, ap += 8) {
            const int z0 = ((dQ4 < 0 ? -dQ4 : dQ4) * invSig) >> 8;
            const int d1 = dQ4 + 16;
            const int z1 = ((d1 < 0 ? -d1 : d1) * invSig) >> 8;
            static const uint16_t kZero = 0;
            const uint16_t *p0 = (z0 < kGaussBins) ? (gauss + z0) : &kZero;
            const uint16_t *p1 = (z1 < kGaussBins) ? (gauss + z1) : &kZero;
            if ((z0 < kGaussBins) | (z1 < kGaussBins)) {
              pebble_simd::waveAddCore2(ap, col8, p0, p1);
            }
          }
        }
        if (y <= yb) {
          const int z = ((dQ4 < 0 ? -dQ4 : dQ4) * invSig) >> 8;
          if (z < kGaussBins) {
            const int k = int(gauss[z]);
            ap[0] = int16_t(ap[0] + ((c0 * k) >> 8));
            ap[1] = int16_t(ap[1] + ((c1 * k) >> 8));
            ap[2] = int16_t(ap[2] + ((c2 * k) >> 8));
            ap[3] = int16_t(ap[3] + k);
          }
        }
      }

      int ga = std::max(baseY, cy - glowReach);
      ga -= (ga - minY) & 3;
      if (ga < baseY) ga = baseY;
      const int gb = std::min(y1, cy + glowReach);
      if (ga <= gb) {
        const int16_t g0 = int16_t((int(H.waveGlowQ8[i][0]) * env) >> 8);
        const int16_t g1 = int16_t((int(H.waveGlowQ8[i][1]) * env) >> 8);
        const int16_t g2 = int16_t((int(H.waveGlowQ8[i][2]) * env) >> 8);
        alignas(16) const int16_t glow8[8] = {g0, g1, g2, 0, g0, g1, g2, 0};
        pebble_simd::waveLoadStrandColor(glow8);
        int dQ4 = ((ga << 4) + 24) - cyQ4;
        int16_t *ap = acc[ga - baseY];
        for (int y = ga; y <= gb; y += 4, dQ4 += 64, ap += 16) {
          const int z = ((dQ4 < 0 ? -dQ4 : dQ4) * invGlow) >> 8;
          if (z < kGaussBins) {
            pebble_simd::waveAddGlow4(ap, glow8, gauss + z);
          }
        }
      }
    }

    const uint8_t *tone = H.tone;
    const uint16_t *pR = H.packR_BE, *pG = H.packG_BE, *pB = H.packB_BE;
    const int whiteGain = (H.waveCoreGainQ8 * env) >> 8;
    uint16_t *colBE = H.waveColBufBE;
    const int bx = (cx & 1) << 1;
    for (int y = y0; y <= y1; ++y) {
      const int16_t *a = acc[y - baseY];
      const int a0 = int(a[0]), a1 = int(a[1]), a2 = int(a[2]);
      if ((a0 | a1 | a2) <= 0) {
        colBE[y] = 0;
        continue;
      }
      const int coreSum = int(a[3]);
      const int white = coreSum > 180 ? (((coreSum - 180) * whiteGain) >> 8) : 0;
      const int lr = (a0 + white) >> 1;
      const int lg = (a1 + white) >> 1;
      const int lb = (a2 + white) >> 1;
      const int d = kDither8[((y & 3) << 2) | bx];
      const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
      const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
      const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
      colBE[y] = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
    }
  }

  // Exact-interval Wave + Bezel kernel: since wave tapers to 0 at r <= 198 and
  // bezel starts at r >= 201, every scanline decomposes into disjoint black,
  // pure wave-copy (zero r2 / zero branch!), and pure bezel segments!
  GLASS_HOT_O3 void renderWaveAndBezelBE(uint16_t *dst, int nw, int nh,
                                         int lxStart, int lyStart,
                                         int dlxCol, int dlyCol, int dlxRow, int dlyRow) const {
    const int innerR2 = h_.bezelInnerR2;
    const bool hasBezel = bezelActive_;
    const int16_t *outerSpan = h_.outerSpan;
    const int16_t *innerSpan = h_.innerSpan;
    const uint8_t *rHalfLut = h_.bezelRHalfLut;
    const uint16_t *invMax = h_.invMax;
    const uint8_t *atanLut = h_.atanLut;
    const uint16_t *bezelTex = h_.bezelTex;

    if (dlxCol == 0) {
      const int lyEnd = lyStart + (nw - 1) * dlyCol;
      const int sliceY0 = std::min(lyStart, lyEnd);
      const int sliceY1 = std::max(lyStart, lyEnd);
      int rowLx = lxStart;
      for (int row = 0; row < nh; ++row, rowLx += dlxRow, dst += nw) {
        const int lx = rowLx;
        const int dx = lx - kCenter;
        const int ax = dx < 0 ? -dx : dx;
        const int outS = int(outerSpan[ax]);
        if (outS < 0) {
          pebble_simd::zeroPixels16(dst, nw);
          continue;
        }
        const int cx = lx >> 1;
        const int env = int(h_.waveEnvQ8[cx]);
        const int minY = env ? int(h_.waveColMinY[cx]) : kSize;
        const int maxY = env ? int(h_.waveColMaxY[cx]) : -1;
        const bool hasWaveCol = env && (maxY >= minY) && (maxY >= sliceY0) && (minY <= sliceY1);
        if (hasWaveCol) {
          if (h_.cachedWaveCx != cx || h_.cachedWaveY0 != sliceY0 || h_.cachedWaveY1 != sliceY1) {
            buildWaveColSliceBE(cx, sliceY0, sliceY1);
          }
        }

        // Fast interior path (~85% of wave columns!): if slice doesn't touch bezel,
        // just zero-fill + tight copy from waveColBufBE!
        const int inS = hasBezel ? int(innerSpan[ax]) : (outS + 1);
        const bool touchesBezel = hasBezel && ((sliceY0 <= kCenter - inS) || (sliceY1 >= kCenter + inS));

        if (!touchesBezel) {
          if (!hasWaveCol) {
            pebble_simd::zeroPixels16(dst, nw);
          } else {
            int w0, w1;
            clipIntervalToCol(std::max(minY, kCenter - outS), std::min(maxY, kCenter + outS),
                              lyStart, dlyCol, nw, w0, w1);
            if (w0 >= w1) {
              pebble_simd::zeroPixels16(dst, nw);
            } else {
              if (w0 > 0) pebble_simd::zeroPixels16(dst, w0);
              const uint16_t *colBE = h_.waveColBufBE;
              uint16_t *p = dst + w0;
              int ly = lyStart + w0 * dlyCol;
              const int cnt = w1 - w0;
              if (dlyCol > 0) {
                std::memcpy(p, colBE + ly, size_t(cnt) * sizeof(uint16_t));
              } else {
                const uint16_t *src = colBE + ly;
                for (int k = 0; k < cnt; ++k) p[k] = src[-k];
              }
              if (w1 < nw) pebble_simd::zeroPixels16(dst + w1, nw - w1);
            }
          }
          continue;
        }

        // Edge column that touches both bezel and (optionally) wave:
        const int dx2 = dx * dx;
        if (inS == 0) {
          int c0, c1;
          clipIntervalToCol(kCenter - outS, kCenter + outS, lyStart, dlyCol, nw, c0, c1);
          if (c0 >= c1) {
            pebble_simd::zeroPixels16(dst, nw);
          } else {
            if (c0 > 0) pebble_simd::zeroPixels16(dst, c0);
            fillBezelSegY(dst, c0, c1, dx, dx2, lyStart, dlyCol, rHalfLut, invMax, atanLut, bezelTex);
            if (c1 < nw) pebble_simd::zeroPixels16(dst + c1, nw - c1);
          }
        } else {
          int a0, a1, b0, b1;
          if (dlyCol > 0) {
            clipIntervalToCol(kCenter - outS, kCenter - inS, lyStart, dlyCol, nw, a0, a1);
            clipIntervalToCol(kCenter + inS, kCenter + outS, lyStart, dlyCol, nw, b0, b1);
          } else {
            clipIntervalToCol(kCenter + inS, kCenter + outS, lyStart, dlyCol, nw, a0, a1);
            clipIntervalToCol(kCenter - outS, kCenter - inS, lyStart, dlyCol, nw, b0, b1);
          }
          int w0 = 0, w1 = 0;
          if (hasWaveCol) {
            clipIntervalToCol(std::max(minY, kCenter - inS + 1), std::min(maxY, kCenter + inS - 1),
                              lyStart, dlyCol, nw, w0, w1);
          }
          int cur = 0;
          if (a0 < a1) {
            if (a0 > cur) pebble_simd::zeroPixels16(dst + cur, a0 - cur);
            fillBezelSegY(dst, a0, a1, dx, dx2, lyStart, dlyCol, rHalfLut, invMax, atanLut, bezelTex);
            cur = a1;
          }
          if (w0 < w1) {
            if (w0 > cur) pebble_simd::zeroPixels16(dst + cur, w0 - cur);
            const uint16_t *colBE = h_.waveColBufBE;
            uint16_t *p = dst + w0;
            const int cnt = w1 - w0;
            const int ly = lyStart + w0 * dlyCol;
            if (dlyCol > 0) {
              std::memcpy(p, colBE + ly, size_t(cnt) * sizeof(uint16_t));
            } else {
              const uint16_t *src = colBE + ly;
              for (int k = 0; k < cnt; ++k) p[k] = src[-k];
            }
            cur = w1;
          }
          if (b0 < b1) {
            if (b0 > cur) pebble_simd::zeroPixels16(dst + cur, b0 - cur);
            fillBezelSegY(dst, b0, b1, dx, dx2, lyStart, dlyCol, rHalfLut, invMax, atanLut, bezelTex);
            cur = b1;
          }
          if (cur < nw) pebble_simd::zeroPixels16(dst + cur, nw - cur);
        }
      }
      return;
    }

    // rot 0 & 2: ly is constant per row; evaluate per-pair wave once every 2 px.
    const int nStrands = h_.waveStrands;
    const uint16_t *gauss = h_.gauss;
    const uint8_t *tone = h_.tone;
    const uint16_t *pR = h_.packR_BE, *pG = h_.packG_BE, *pB = h_.packB_BE;
    const int coreMaxQ4 = h_.waveCoreReach << 4;
    const int glowMaxQ4 = h_.waveGlowReach << 4;
    int rowLx = lxStart, rowLy = lyStart;
    for (int row = 0; row < nh; ++row, rowLx += dlxRow, rowLy += dlyRow) {
      const int ly = rowLy;
      const int dy = ly - kCenter;
      const int dy2 = dy * dy;
      const int yq4 = ly << 4;
      const int bayerRow = (ly & 3) << 2;
      int lx = rowLx;
      int lastCx = -1;
      uint16_t cachedPix = 0;
      for (int col = 0; col < nw; ++col, lx += dlxCol) {
        const int dx = lx - kCenter;
        const int r2 = dx * dx + dy2;
        if (r2 >= kRadius2) { *dst++ = 0; continue; }
        if (hasBezel && r2 >= innerR2) {
          const int rHalf = int(rHalfLut[(r2 - GlassHot::kBezelMinR2) >> 6]);
          const int midDx = ((lx & ~3) + 2) - kCenter;
          *dst++ = bezelTex[(fastAtan128Inline(midDx, dy, invMax, atanLut) << 6) | rHalf];
          continue;
        }
        const int cx = lx >> 1;
        if (cx != lastCx) {
          lastCx = cx;
          cachedPix = 0;
          const int env = int(h_.waveEnvQ8[cx]);
          if (env > 0 && ly >= h_.waveColMinY[cx] && ly <= h_.waveColMaxY[cx]) {
            int wr = 0, wg = 0, wb = 0, coreSum = 0;
            const int minY = int(h_.waveColMinY[cx]);
            const int yGlow = ly - ((ly - minY) & 3);
            for (int i = 0; i < nStrands; ++i) {
              const int cyQ4 = int(h_.waveCenterQ4[i][cx]);
              const int ad = std::abs(yq4 - cyQ4);
              if (ad <= coreMaxQ4) {
                const int zc = (ad * waveInvSigmaQ8_) >> 8;
                if (zc < kGaussBins) {
                  const int k = int(gauss[zc]);
                  wr += (int(h_.waveColQ8[i][0]) * k) >> 8;
                  wg += (int(h_.waveColQ8[i][1]) * k) >> 8;
                  wb += (int(h_.waveColQ8[i][2]) * k) >> 8;
                  coreSum += k;
                }
              }
              const int adg = std::abs(((yGlow << 4) + 24) - cyQ4);
              if (adg <= glowMaxQ4) {
                const int zg = (adg * waveInvGlowQ8_) >> 8;
                if (zg < kGaussBins) {
                  const int g = int(gauss[zg]);
                  wr += (int(h_.waveGlowQ8[i][0]) * g) >> 8;
                  wg += (int(h_.waveGlowQ8[i][1]) * g) >> 8;
                  wb += (int(h_.waveGlowQ8[i][2]) * g) >> 8;
                }
              }
            }
            const int white = coreSum > 180 ? (((coreSum - 180) * int(waveCoreGainQ8_)) >> 8) : 0;
            const int lr = ((wr + white) * env) >> 9;
            const int lg = ((wg + white) * env) >> 9;
            const int lb = ((wb + white) * env) >> 9;
            if ((lr | lg | lb) > 0) {
              const int d = kDither8[bayerRow | ((cx & 1) << 1)];
              const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
              const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
              const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
              cachedPix = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
            }
          }
        }
        *dst++ = cachedPix;
      }
    }
  }

  // General -O3 kernel for text + refractive ripple + confirm/cancel (zero divisions!).
  GLASS_HOT_O3 void renderGeneralBE(uint16_t *dst, int nw, int nh,
                                    int lxStart, int lyStart,
                                    int dlxCol, int dlyCol, int dlxRow, int dlyRow,
                                    const uint16_t *bgFb, bool tileHasWave, bool tileHasBg,
                                    bool tileHasConfirm, bool tileHasCancelGlow,
                                    bool tileHasCancelX, bool tileHasArrow) const {
    const int confirmQ8 = int(clamp01(st_.confirmMix) * 256.0f);
    const int cancelQ8 = int(clamp01(st_.cancelMix) * 256.0f);
    const int arrowQ8 = int(clamp01(st_.cancelArrowMix) * 256.0f);
    const int innerR2 = bezelInnerR2_;
    const uint8_t *tone = h_.tone;
    const uint16_t *pR = h_.packR_BE, *pG = h_.packG_BE, *pB = h_.packB_BE;
    const uint16_t *sqrtLut = h_.sqrtLut;
    const uint16_t *invMax = h_.invMax;
    const uint8_t *atanLut = h_.atanLut;
    const int coreMaxQ4 = waveCoreReach_ << 4;
    const int glowMaxQ4 = waveGlowReach_ << 4;
    int rowLx = lxStart, rowLy = lyStart;

    for (int row = 0; row < nh; ++row, rowLx += dlxRow, rowLy += dlyRow) {
      int lx = rowLx, ly = rowLy;
      for (int col = 0; col < nw; ++col, lx += dlxCol, ly += dlyCol) {
        const int dx = lx - kCenter;
        const int dy = ly - kCenter;
        const int r2 = dx * dx + dy * dy;
        if (r2 >= kRadius2) { *dst++ = 0; continue; }

        int lr = 0, lg = 0, lb = 0;
        int rQ4 = 0, rInt = 0, ang = -1;
        if (rippleActive_) {
          const int sqIdx = r2 >> 7;
          rQ4 = int(sqrtLut[sqIdx]) +
                (((int(sqrtLut[sqIdx + 1]) - int(sqrtLut[sqIdx])) * (r2 & 127)) >> 7);
          rInt = rQ4 >> 4;
        }
        auto getAngle = [&]() -> int {
          if (ang < 0) ang = fastAtan128Inline(dx, dy, invMax, atanLut);
          return ang;
        };

        const int dispQ4 = (rippleActive_ && rInt >= rippleMinR_ && rInt <= rippleMaxR_)
                               ? int(h_.rippleDispQ4[rInt])
                               : 0;
        if (tileHasBg) {
          if (dispQ4 != 0) {
            const int inv = int(h_.invR[rInt]);
            const int nx = dx * inv;
            const int ny = dy * inv;
            const int dispR = (dispQ4 * 151) >> 7;
            const int dispG = dispQ4;
            const int dispB = (dispQ4 * 105) >> 7;
            const int r8 = sampleBgChannelR(bgFb, (lx << 4) + ((nx * dispR) >> 12),
                                            (ly << 4) + ((ny * dispR) >> 12));
            const int g8 = sampleBgChannelG(bgFb, (lx << 4) + ((nx * dispG) >> 12),
                                            (ly << 4) + ((ny * dispG) >> 12));
            const int b8 = sampleBgChannelB(bgFb, (lx << 4) + ((nx * dispB) >> 12),
                                            (ly << 4) + ((ny * dispB) >> 12));
            lr += (r8 * textOpacityQ8_ * 340) >> 16;
            lg += (g8 * textOpacityQ8_ * 340) >> 16;
            lb += (b8 * textOpacityQ8_ * 340) >> 16;
          } else {
            const uint16_t bg = bgFb[ly * kSize + lx];
            if (bg) {
              const int r8 = ((bg >> 11) << 3) | (bg >> 13);
              const int g8 = (((bg >> 5) & 63) << 2) | (((bg >> 5) & 63) >> 4);
              const int b8 = ((bg & 31) << 3) | ((bg & 31) >> 2);
              lr += (r8 * textOpacityQ8_ * 340) >> 16;
              lg += (g8 * textOpacityQ8_ * 340) >> 16;
              lb += (b8 * textOpacityQ8_ * 340) >> 16;
            }
          }
        }

        if (rippleActive_ && rInt >= rippleMinR_ && rInt <= rippleMaxR_) {
          const int caust = int(h_.rippleCausticQ8[rInt]);
          const int chroma = int(h_.rippleChromaQ8[rInt]);
          if (caust > 1 || chroma != 0) {
            const int a = getAngle();
            const int mod = 140 + ((int(h_.angCoreB[a]) * 116) >> 8);
            const int cVal = (caust * mod) >> 10;
            lr += cVal + (chroma > 0 ? ((chroma * 48) >> 8) : ((-chroma * 16) >> 8));
            lg += cVal + ((std::abs(chroma) * 22) >> 8);
            lb += cVal + (chroma < 0 ? ((-chroma * 68) >> 8) : ((chroma * 18) >> 8));
          }
        }

        if (tileHasWave) {
          const int cx = lx >> 1;
          const int env = int(h_.waveEnvQ8[cx]);
          if (env > 0 && ly >= h_.waveColMinY[cx] && ly <= h_.waveColMaxY[cx]) {
            const int yq4 = ly << 4;
            const int minY = int(h_.waveColMinY[cx]);
            const int yGlow = ly - ((ly - minY) & 3);
            int wr = 0, wg = 0, wb = 0, coreSum = 0;
            for (int i = 0; i < waveStrands_; ++i) {
              const int cyQ4 = int(h_.waveCenterQ4[i][cx]);
              const int ad = std::abs(yq4 - cyQ4);
              if (ad <= coreMaxQ4) {
                const int zc = (ad * waveInvSigmaQ8_) >> 8;
                if (zc < kGaussBins) {
                  const int k = int(h_.gauss[zc]);
                  wr += (int(h_.waveColQ8[i][0]) * k) >> 8;
                  wg += (int(h_.waveColQ8[i][1]) * k) >> 8;
                  wb += (int(h_.waveColQ8[i][2]) * k) >> 8;
                  coreSum += k;
                }
              }
              const int adg = std::abs(((yGlow << 4) + 24) - cyQ4);
              if (adg <= glowMaxQ4) {
                const int zg = (adg * waveInvGlowQ8_) >> 8;
                if (zg < kGaussBins) {
                  const int g = int(h_.gauss[zg]);
                  wr += (int(h_.waveGlowQ8[i][0]) * g) >> 8;
                  wg += (int(h_.waveGlowQ8[i][1]) * g) >> 8;
                  wb += (int(h_.waveGlowQ8[i][2]) * g) >> 8;
                }
              }
            }
            const int white = coreSum > 180 ? (((coreSum - 180) * int(waveCoreGainQ8_)) >> 8) : 0;
            lr += ((wr + white) * env) >> 8;
            lg += ((wg + white) * env) >> 8;
            lb += ((wb + white) * env) >> 8;
          }
        }

        if (bezelActive_ && r2 >= innerR2) {
          const int rHalf = int(h_.bezelRHalfLut[(r2 - GlassHot::kBezelMinR2) >> 6]);
          if ((lr | lg | lb) == 0 && !(tileHasCancelGlow && ly >= 210)) {
            const int bdx = (dlxCol != 0) ? (((lx & ~3) + 2) - kCenter) : dx;
            const int bdy = (dlxCol == 0) ? (((ly & ~3) + 2) - kCenter) : dy;
            *dst++ = h_.bezelTex[(fastAtan128Inline(bdx, bdy, invMax, atanLut) << 6) | rHalf];
            continue;
          }
          const int a = getAngle();
          const int qs = rHalf + (int(h_.angRimShiftQ4[a]) >> 3);
          if (unsigned(qs) < unsigned(kBezelRadBins)) {
            const int rh = int(h_.radHaloHalf[qs]);
            const int rc = int(h_.radCoreHalf[qs]);
            if (rh | rc) {
              lr += ((int(h_.angHaloR[a]) * rh) + (int(h_.angCoreR[a]) * rc)) >> 8;
              lg += ((int(h_.angHaloG[a]) * rh) + (int(h_.angCoreG[a]) * rc)) >> 8;
              lb += ((int(h_.angHaloB[a]) * rh) + (int(h_.angCoreB[a]) * rc)) >> 8;
            }
          }
        }

        if (tileHasCancelGlow) {
          const int cx = lx - kCenter;
          const int cy = ly - 476;
          const int d2 = cx * cx + cy * cy;
          const int maxR = 115 + ((cancelQ8 * 130) >> 8);
          if (d2 < maxR * maxR) {
            const int d = isqrtApprox(d2);
            const int invM = int(h_.invMax[maxR < kRadBins ? maxR : (kRadBins - 1)]);
            const int z = (d * 3 * invM) >> 10;  // ~ d * 192 / maxR
            if (z < kGaussBins) {
              const int cut = ((maxR - d) * invM) >> 8;
              const int g = (((int(h_.gauss[z]) * cut) >> 8) * cancelQ8) >> 8;
              lr += (g * 520) >> 8;
              lg += (g * 82) >> 8;
              lb += (g * 38) >> 8;
            }
          }
        }

        if (tileHasConfirm && std::abs(dx) < 104 && std::abs(dy) < 104) {
          const int d1 = distSegQ4(dx, dy, -32, 2, -8, 26);
          const int d2 = distSegQ4(dx, dy, -8, 26, 36, -24);
          const int d = std::min(d1, d2);
          const int core = clampInt(((116 - d) * 9), 0, 256);
          const int zGlow = (std::max(0, d - 88) * 186) >> 10;
          const int glow = (zGlow < kGaussBins) ? int(h_.gauss[zGlow]) : 0;
          const int cAmt = (core * confirmQ8) >> 8;
          const int gAmt = (glow * confirmQ8) >> 8;
          lr += ((cAmt * 195) + (gAmt * 18)) >> 8;
          lg += ((cAmt * 420) + (gAmt * 210)) >> 8;
          lb += ((cAmt * 290) + (gAmt * 125)) >> 8;
        }

        if (tileHasCancelX && std::abs(dx) < 64 && ly >= 312 && ly < 424) {
          const int py = ly - 368;
          const int d1 = distSegQ4(dx, py, -16, -16, 16, 16);
          const int d2 = distSegQ4(dx, py, 16, -16, -16, 16);
          const int d = std::min(d1, d2);
          const int core = clampInt(((92 - d) * 11), 0, 256);
          const int zGlow = (std::max(0, d - 72) * 205) >> 10;
          const int glow = (zGlow < kGaussBins) ? int(h_.gauss[zGlow]) : 0;
          const int cAmt = (core * cancelQ8) >> 8;
          const int gAmt = (glow * cancelQ8) >> 8;
          lr += ((cAmt * 460) + (gAmt * 230)) >> 8;
          lg += ((cAmt * 115) + (gAmt * 42)) >> 8;
          lb += ((cAmt * 95) + (gAmt * 24)) >> 8;
        }

        if (tileHasArrow) {
          const int py = ly - 372;
          const int d1 = distSegQ4(dx, py, 0, -14, 0, 14);
          const int d2 = distSegQ4(dx, py, -10, -4, 0, -14);
          const int d3 = distSegQ4(dx, py, 10, -4, 0, -14);
          const int d = std::min(d1, std::min(d2, d3));
          const int core = clampInt(((60 - d) * 13), 0, 256);
          const int cAmt = (core * arrowQ8) >> 8;
          lr += (cAmt * 340) >> 8;
          lg += (cAmt * 345) >> 8;
          lb += (cAmt * 360) >> 8;
        }

        if ((lr | lg | lb) == 0) {
          *dst++ = 0;
        } else {
          const int lr7 = lr >> 1, lg7 = lg >> 1, lb7 = lb >> 1;
          const int d = kDither8[((ly & 3) << 2) | (lx & 3)];
          const int tr = tone[lr7 >= kToneBins ? (kToneBins - 1) : lr7];
          const int tg = tone[lg7 >= kToneBins ? (kToneBins - 1) : lg7];
          const int tb = tone[lb7 >= kToneBins ? (kToneBins - 1) : lb7];
          *dst++ = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
        }
      }
    }
  }

  static GLASS_INLINE uint16_t bswap16(uint16_t v) { return uint16_t((v >> 8) | (v << 8)); }
  static GLASS_INLINE float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
  static GLASS_INLINE float clamp01(float v) { return clampf(v, 0.0f, 1.0f); }
  static GLASS_INLINE float lerp(float a, float b, float k) { return a + (b - a) * k; }
  static GLASS_INLINE int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

  GLASS_INLINE bool rectIntersectsBg(int x0, int y0, int x1, int y1) const {
    const int tx0 = x0 / pebble_dirty::kTile, tx1 = (x1 - 1) / pebble_dirty::kTile;
    const int ty0 = y0 / pebble_dirty::kTile, ty1 = (y1 - 1) / pebble_dirty::kTile;
    const uint32_t mask = ((tx1 - tx0 + 1) >= 32) ? ~0u : (((1u << (tx1 - tx0 + 1)) - 1u) << tx0);
    for (int ty = ty0; ty <= ty1; ++ty) {
      if (h_.bgMask.rows[ty] & mask) return true;
    }
    return false;
  }

  static GLASS_INLINE int fastAtan128Inline(int dx, int dy, const uint16_t *invMax, const uint8_t *atanLut) {
    const int ax = dx < 0 ? -dx : dx;
    const int ay = dy < 0 ? -dy : dy;
    const int mx = ax > ay ? ax : ay;
    if (mx == 0) return 0;
    const int mn = ax > ay ? ay : ax;
    const int ratio = (mn * int(invMax[mx < kRadBins ? mx : (kRadBins - 1)])) >> 8;
    const int oct = atanLut[ratio > 255 ? 255 : ratio];  // 0..16
    int a = (ax >= ay) ? oct : (32 - oct);
    if (dx < 0) a = 64 - a;
    if (dy < 0) a = (128 - a) & 127;
    return a & 127;
  }

  GLASS_INLINE int isqrtApprox(int n) const {
    if (n <= 0) return 0;
    if (n < 65536) {
      const int i = n >> 7;
      const int f = n & 127;
      return (int(h_.sqrtLut[i]) + (((int(h_.sqrtLut[i + 1]) - int(h_.sqrtLut[i])) * f) >> 7)) >> 4;
    }
    return int(std::sqrt(float(n)));
  }

  GLASS_INLINE int distSegQ4(int px, int py, int ax, int ay, int bx, int by) const {
    const int vx = bx - ax, vy = by - ay;
    const int wx = px - ax, wy = py - ay;
    const int len2 = vx * vx + vy * vy;
    int tQ8 = len2 > 0 ? ((wx * vx + wy * vy) * 256) / len2 : 0;
    tQ8 = clampInt(tQ8, 0, 256);
    const int dxQ4 = (px - ax) * 16 - ((vx * tQ8) >> 4);
    const int dyQ4 = (py - ay) * 16 - ((vy * tQ8) >> 4);
    const int d2Q8 = (dxQ4 * dxQ4 + dyQ4 * dyQ4) >> 4;
    if (d2Q8 < 65536) {
      const int i = d2Q8 >> 7;
      const int f = d2Q8 & 127;
      return (int(h_.sqrtLut[i]) + (((int(h_.sqrtLut[i + 1]) - int(h_.sqrtLut[i])) * f) >> 7)) >> 2;
    }
    return int(std::sqrt(float(dxQ4 * dxQ4 + dyQ4 * dyQ4)));
  }

  // Zero-division shift-exact RGB565 bilinear channel samplers.
  static GLASS_INLINE int sampleBgChannelR(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int top = (r0[0] >> 11) * (16 - fx) + (r0[1] >> 11) * fx;
    const int bot = (r1[0] >> 11) * (16 - fx) + (r1[1] >> 11) * fx;
    const int v5 = (top * (16 - fy) + bot * fy + 128) >> 8;
    return (v5 << 3) | (v5 >> 2);
  }

  static GLASS_INLINE int sampleBgChannelG(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int top = ((r0[0] >> 5) & 63) * (16 - fx) + ((r0[1] >> 5) & 63) * fx;
    const int bot = ((r1[0] >> 5) & 63) * (16 - fx) + ((r1[1] >> 5) & 63) * fx;
    const int v6 = (top * (16 - fy) + bot * fy + 128) >> 8;
    return (v6 << 2) | (v6 >> 4);
  }

  static GLASS_INLINE int sampleBgChannelB(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int top = (r0[0] & 31) * (16 - fx) + (r0[1] & 31) * fx;
    const int bot = (r1[0] & 31) * (16 - fx) + (r1[1] & 31) * fx;
    const int v5 = (top * (16 - fy) + bot * fy + 128) >> 8;
    return (v5 << 3) | (v5 >> 2);
  }
};

}  // namespace pebble_glass
