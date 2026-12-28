#pragma once
// High-FPS fixed-point liquid-glass UI renderer for the 466x466 round CO5300
// AMOLED. Pure C++17 (no Arduino/IDF deps): compiles identically in the host
// CO5300 simulator and on ESP32-S3.
//
// Performance architecture (fw 63):
//   - ALL static & per-frame lookup tables live in internal SRAM (`GlassHot`,
//     ~20 KB) so PSRAM cache misses never occur inside the pixel loop.
//   - Renders directly in CO5300 native scanline order (`renderNativeTileBE`)
//     into an internal-SRAM big-endian RGB565 DMA ping-pong buffer: ZERO writes
//     to the 434 KB PSRAM framebuffer and ZERO rot-90 strided cache thrashing.
//   - Pre-swapped big-endian RGB565 LUTs (`packR_BE/packG_BE/packB_BE`) encode
//     Bayer-dithered big-endian pixels in 5 cycles with no byte-swap pass.
//   - Tracks `bgMask` (120-byte tile bitmask) so tiles without text never touch
//     PSRAM `bgFb`.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "ui_dirty.h"
#include "ui_glass_font.h"
#include "ui_glass_simd.h"
#include "ui_ribbon.h"

namespace pebble_glass {

constexpr int kSize = pebble_dirty::kSize;
constexpr int kCenter = pebble_dirty::kCenter;
constexpr int kRadius = pebble_dirty::kRadius;
constexpr int kRadius2 = kRadius * kRadius;
constexpr int kAngBins = 256;
constexpr int kRadBins = 256;
constexpr int kToneBins = 2048;  // Q8 input 0..8.0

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
        const int br = ((bg >> 11) * 255 + 15) / 31;
        const int bgc = (((bg >> 5) & 63) * 255 + 31) / 63;
        const int bb = ((bg & 31) * 255 + 15) / 31;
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

// --- Internal-SRAM Hot LUTs + Per-Frame Tables (~20 KB total) ---
// Every table read inside the pixel inner loop lives right here in internal
// SRAM — zero PSRAM cache misses during rendering!
struct GlassHot {
  static constexpr int kGaussStep = 64;
  static constexpr int kGaussBins = 4 * kGaussStep + 2;
  static constexpr int kRadSubMin = 169;  // 0.25 px steps covering r = 169.0..232.75
  static constexpr int kRadSubBins = 256;
  static constexpr int kWaveCols = (kSize + 1) / 2;  // 233 column pairs

  // Static LUTs (~8.9 KB).
  uint8_t tone[kToneBins];
  uint16_t packR_BE[264];
  uint16_t packG_BE[264];
  uint16_t packB_BE[264];
  uint16_t gauss[kGaussBins];
  uint16_t sqrtLut[1025];
  uint16_t invR[kRadBins];
  uint32_t invMax[kRadBins];
  uint8_t atanLut[256];

  // Per-frame bezel tables (~4.3 KB).
  uint16_t angHaloR[kAngBins], angHaloG[kAngBins], angHaloB[kAngBins];
  uint16_t angCoreR[kAngBins], angCoreG[kAngBins], angCoreB[kAngBins];
  int8_t angRimShiftQ4[kAngBins];
  uint16_t radHaloSub[kRadSubBins], radCoreSub[kRadSubBins];

  // Per-frame ripple tables (~1.5 KB).
  int16_t rippleDispQ4[kRadBins];
  uint16_t rippleCausticQ8[kRadBins];
  int16_t rippleChromaQ8[kRadBins];

  // Per-frame center wave tables (2-px horizontal pairs, ~4.3 KB).
  uint16_t waveColQ8[pebble_ribbon::kMaxStrands][3];
  uint16_t waveGlowQ8[pebble_ribbon::kMaxStrands][3];
  uint16_t waveEnvQ8[kWaveCols];
  int16_t waveCenterQ4[pebble_ribbon::kMaxStrands][kWaveCols];
  int16_t waveColMinY[kWaveCols], waveColMaxY[kWaveCols];

  // Non-empty 16x16 tile bitmask of bgFb (120 bytes) so empty tiles skip PSRAM reads.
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
      const float x = float(i) / 256.0f;
      h_.tone[i] = uint8_t(255.0f * (1.0f - std::exp(-1.55f * x)) + 0.5f);
    }
    for (int v = 0; v < 264; ++v) {
      const int c = v > 255 ? 255 : v;
      const uint16_t r565 = uint16_t((c & 0xF8) << 8);
      const uint16_t g565 = uint16_t((c & 0xFC) << 3);
      const uint16_t b565 = uint16_t(c >> 3);
      h_.packR_BE[v] = bswap16(r565);
      h_.packG_BE[v] = bswap16(g565);
      h_.packB_BE[v] = bswap16(b565);
    }
    for (int i = 0; i < kGaussBins; ++i) {
      const float z = float(i) / float(kGaussStep);
      h_.gauss[i] = uint16_t(256.0f * std::exp(-z * z) + 0.5f);
    }
    for (int i = 0; i <= 1024; ++i) {
      h_.sqrtLut[i] = uint16_t(std::sqrt(float(i * 64)) * 16.0f + 0.5f);
    }
    h_.invR[0] = 0;
    for (int r = 1; r < kRadBins; ++r) h_.invR[r] = uint16_t((4096 + r / 2) / r);
    h_.invMax[0] = 0;
    for (int m = 1; m < kRadBins; ++m) h_.invMax[m] = uint32_t((65536u + uint32_t(m / 2)) / uint32_t(m));
    // Octant atan LUT returning 0..32 (so 8 octants = 0..255 = kAngBins).
    for (int i = 0; i < 256; ++i) {
      h_.atanLut[i] = uint8_t(std::atan(float(i) / 255.0f) * (float(kAngBins) / 6.2831853f) + 0.5f);
    }
    for (int cx = 0; cx < kWaveCols; ++cx) {
      const float x = float(cx * 2) + 1.0f;
      const float u = (x - float(kCenter)) / float(kRadius);
      const float au = std::fabs(u);
      const float w = au >= 0.85f ? 0.0f : std::cos(au / 0.85f * 1.5707963f);
      waveEnv_[cx] = w * w;
      waveFan_[cx] = std::pow(au, 1.35f);
      for (int k = 0; k < 3; ++k) {
        sinU_[k][cx] = std::sin(kWaveFreq[k] * u);
        cosU_[k][cx] = std::cos(kWaveFreq[k] * u);
      }
    }
    h_.bgMask.clear();
  }

  // Scan `bgFb` once after text changes to record which 16x16 tiles have any
  // non-black pixel. Non-text tiles skip PSRAM reads completely every frame!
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

  // Precompute all 1D per-frame tables into internal SRAM (< 0.05 ms) and mark
  // the exact dirty regions needed by this frame.
  void prepareFrame(const FrameState &st, pebble_dirty::DirtyTracker &dirty) {
    st_ = st;
    const float t = st.timeSec;

    // --- 1. Chromatic Glass Bezel Angular LUT (256 bins in internal SRAM) ---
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

      for (int a = 0; a < kAngBins; ++a) {
        const float th = float(a) * (6.2831853f / float(kAngBins));
        const float p1 = th - t * 1.15f * st.bezelSpeed;
        const float p2 = th * 2.0f + t * 0.82f * st.bezelSpeed;
        const float p3 = th - t * 0.55f * st.bezelSpeed + 2.35f;

        const float uCol = 0.5f + 0.5f * std::sin(p1 + 0.35f * std::sin(p2));
        const float fIdx = uCol * float(tn - 1);
        const int i0 = std::min(tn - 2, std::max(0, int(fIdx)));
        const float frac = fIdx - float(i0);
        float pr = lerp(st.theme.rgb[i0][0], st.theme.rgb[i0 + 1][0], frac) / 255.0f;
        float pg = lerp(st.theme.rgb[i0][1], st.theme.rgb[i0 + 1][1], frac) / 255.0f;
        float pb = lerp(st.theme.rgb[i0][2], st.theme.rgb[i0 + 1][2], frac) / 255.0f;

        const float warmLobe = std::pow(0.5f + 0.5f * std::cos(p3), 2.4f);
        const float coolLobe = std::pow(0.5f + 0.5f * std::cos(p1 + 3.14159f), 2.0f);
        pr = pr * 0.68f + warmLobe * 0.62f + coolLobe * 0.10f;
        pg = pg * 0.68f + warmLobe * 0.28f + coolLobe * 0.34f;
        pb = pb * 0.68f + warmLobe * 0.08f + coolLobe * 0.72f;

        const float waveBright = 0.52f + 0.48f * (0.65f * (0.5f + 0.5f * std::cos(p1)) +
                                                  0.35f * (0.5f + 0.5f * std::cos(p2)));
        const float specArc = std::pow(0.5f + 0.5f * std::cos(p1 + 0.4f), 3.0f) * 0.55f +
                              std::pow(0.5f + 0.5f * std::cos(p2 - 1.1f), 4.0f) * 0.45f;

        const float bottomWeight = std::pow(0.5f + 0.5f * std::sin(th), 2.0f);
        const float cr = 0.06f, cg = 0.98f, cb = 0.56f;
        const float xr = 1.25f * (0.22f + 1.05f * bottomWeight);
        const float xg = 0.22f * (0.15f + 0.95f * bottomWeight);
        const float xb = 0.12f * (0.15f + 0.40f * bottomWeight);

        const float r = (pr * waveBright * baseMix + cr * confirm + xr * cancel) * intens;
        const float g = (pg * waveBright * baseMix + cg * confirm + xg * cancel) * intens;
        const float b = (pb * waveBright * baseMix + cb * confirm + xb * cancel) * intens;

        h_.angHaloR[a] = uint16_t(clampf(r * 245.0f, 0.0f, 1400.0f));
        h_.angHaloG[a] = uint16_t(clampf(g * 245.0f, 0.0f, 1400.0f));
        h_.angHaloB[a] = uint16_t(clampf(b * 245.0f, 0.0f, 1400.0f));

        const float coreBase = (0.34f + 0.66f * specArc) * (1.0f - 0.35f * cancel) + 0.38f * confirm;
        h_.angCoreR[a] = uint16_t(clampf((0.62f * coreBase + 0.38f * r) * intens * 310.0f, 0.0f, 1500.0f));
        h_.angCoreG[a] = uint16_t(clampf((0.66f * coreBase + 0.34f * g) * intens * 310.0f, 0.0f, 1500.0f));
        h_.angCoreB[a] = uint16_t(clampf((0.72f * coreBase + 0.28f * b) * intens * 310.0f, 0.0f, 1500.0f));

        h_.angRimShiftQ4[a] = int8_t(clampf((std::sin(p2) * 0.7f + std::cos(p1) * 0.45f) * 10.0f, -16.0f, 16.0f));
      }

      // Sleek 0.25 px radial bezel profile (r in [kRadSubMin, 233)).
      const float bw = std::max(0.55f, st.bezelWidth) * (1.0f + 0.22f * rimImpact + 0.16f * confirm);
      const float haloSigma = 7.0f * bw;
      const float coreSigma = 2.0f * std::sqrt(bw);
      bezelInnerR_ = std::max(kRadSubMin + 2, int(224.0f - haloSigma * 2.55f) - 2);
      bezelInnerR2_ = bezelInnerR_ * bezelInnerR_;
      for (int q = 0; q < kRadSubBins; ++q) {
        const float r = float(kRadSubMin) + float(q) * 0.25f;
        if (r >= float(kRadius) || r < float(bezelInnerR_ - 1)) {
          h_.radHaloSub[q] = 0;
          h_.radCoreSub[q] = 0;
          continue;
        }
        const float outerFade = r > 229.0f ? clamp01((232.8f - r) / 3.8f) : 1.0f;
        const float dh = (r - 224.0f) / haloSigma;
        const float dc = (r - 224.6f) / coreSigma;
        const float dhAdj = (r < 224.0f) ? dh : dh * 1.55f;
        const float hVal = std::exp(-dhAdj * dhAdj) * outerFade;
        const float cVal = std::exp(-dc * dc) * outerFade;
        h_.radHaloSub[q] = uint16_t(clampf(hVal * 256.0f, 0.0f, 256.0f));
        h_.radCoreSub[q] = uint16_t(clampf(cVal * 256.0f, 0.0f, 256.0f));
      }
      dirty.markDynamicAnnulus(bezelInnerR_, kRadius);
    } else {
      bezelInnerR_ = kRadius + 1;
      bezelInnerR2_ = kRadius2 + 1;
    }

    // --- 2. Radial Refractive Glass Ripple LUT ---
    rippleActive_ = st.rippleActive && (st.rippleStrength > 0.25f);
    rippleMinR_ = kRadius + 1;
    rippleMaxR_ = -1;
    std::memset(h_.rippleDispQ4, 0, sizeof(h_.rippleDispQ4));
    std::memset(h_.rippleCausticQ8, 0, sizeof(h_.rippleCausticQ8));
    std::memset(h_.rippleChromaQ8, 0, sizeof(h_.rippleChromaQ8));
    if (rippleActive_) {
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

    // --- 3. Center Liquid-Glass Voice Wave (2-px horizontal pairs in SRAM) ---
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
      waveCoreMaxQ4_ = int(sigma * 3.2f * 16.0f);
      waveGlowMaxQ4_ = int(glowSigma * 2.2f * 16.0f);
      waveReach_ = int(std::ceil(std::max(sigma * 2.4f, glowSigma * 1.75f))) + 2;

      float sp[pebble_ribbon::kMaxStrands][3], cp[pebble_ribbon::kMaxStrands][3];
      float off[pebble_ribbon::kMaxStrands];
      for (int i = 0; i < waveStrands_; ++i) {
        const float fi = float(i);
        const float p0 = st.wavePhase + fi * stagger;
        const float p1 = -0.63f * st.wavePhase + 0.5f * fi * stagger;
        const float p2 = st.waveRipple + 1.65f * fi;
        sp[i][0] = std::sin(p0); cp[i][0] = std::cos(p0);
        sp[i][1] = std::sin(p1); cp[i][1] = std::cos(p1);
        sp[i][2] = std::sin(p2); cp[i][2] = std::cos(p2);
        off[i] = fi - (waveStrands_ - 1) * 0.5f;
        for (int c = 0; c < 3; ++c) {
          const float v = (th.rgb[i][c] / 255.0f) * bright;
          h_.waveColQ8[i][c] = uint16_t(clampf(v * 256.0f, 0.0f, 1024.0f));
          h_.waveGlowQ8[i][c] = uint16_t(clampf(v * glowAmp * 256.0f, 0.0f, 1024.0f));
        }
      }
      waveCoreGainQ8_ = uint16_t(clampf((0.68f + 1.15f * level) * st.waveAlpha * 256.0f, 0.0f, 1024.0f));

      int loY = kSize, hiY = 0;
      for (int cx = 0; cx < kWaveCols; ++cx) {
        const float env = waveEnv_[cx];
        h_.waveEnvQ8[cx] = uint16_t(clampf(env * 256.0f, 0.0f, 256.0f));
        if (env < 0.004f) {
          h_.waveColMinY[cx] = kCenter;
          h_.waveColMaxY[cx] = kCenter - 1;
          continue;
        }
        int colLo = kSize, colHi = 0;
        for (int i = 0; i < waveStrands_; ++i) {
          const float s0 = sinU_[0][cx] * cp[i][0] + cosU_[0][cx] * sp[i][0];
          const float s1 = sinU_[1][cx] * cp[i][1] + cosU_[1][cx] * sp[i][1];
          const float s2 = sinU_[2][cx] * cp[i][2] + cosU_[2][cx] * sp[i][2];
          const float cy = float(kCenter) +
                           waveAmp * env * (0.70f * s0 + 0.30f * s1) +
                           level * 20.0f * env * s2 +
                           off[i] * (1.2f * env + spread * env * (0.35f + 0.65f * waveFan_[cx]));
          const int yq4 = int(cy * 16.0f + 0.5f);
          h_.waveCenterQ4[i][cx] = int16_t(yq4);
          colLo = std::min(colLo, (yq4 >> 4) - waveReach_);
          colHi = std::max(colHi, (yq4 >> 4) + waveReach_);
        }
        h_.waveColMinY[cx] = int16_t(std::max(0, colLo));
        h_.waveColMaxY[cx] = int16_t(std::min(kSize - 1, colHi));
        loY = std::min(loY, int(h_.waveColMinY[cx]));
        hiY = std::max(hiY, int(h_.waveColMaxY[cx]));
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
  }

  // Render a dirty logical rect directly into an internal-SRAM big-endian
  // RGB565 tile buffer `dstBE` in CO5300 native scanline order (nw * nh pixels).
  // ZERO PSRAM framebuffer writes, ZERO rot-90 strided cache misses, ZERO
  // post-render byte-swap pass!
  void renderNativeTileBE(uint16_t *dstBE, int rot, const uint16_t *bgFb,
                          const pebble_dirty::Rect &lr) const {
    const int rMode = rot & 3;
    const pebble_dirty::Rect nr = pebble_dirty::toNative(lr, rMode);

    // Map native scanline iteration (row = 0..nr.h-1, col = 0..nr.w-1) back to
    // logical (lx, ly) using exact linear integer steps.
    int lxStart, lyStart, dlxCol, dlyCol, dlxRow, dlyRow;
    switch (rMode) {
      case 1:  // native (nx, ny) = (kSize-1-ly, lx) => lx = ny, ly = kSize-1-nx
        lxStart = nr.y;
        lyStart = kSize - 1 - nr.x;
        dlxCol = 0;  dlyCol = -1;
        dlxRow = 1;  dlyRow = 0;
        break;
      case 2:  // native (nx, ny) = (kSize-1-lx, kSize-1-ly)
        lxStart = kSize - 1 - nr.x;
        lyStart = kSize - 1 - nr.y;
        dlxCol = -1; dlyCol = 0;
        dlxRow = 0;  dlyRow = -1;
        break;
      case 3:  // native (nx, ny) = (ly, kSize-1-lx) => lx = kSize-1-ny, ly = nx
        lxStart = kSize - 1 - nr.y;
        lyStart = nr.x;
        dlxCol = 0;  dlyCol = 1;
        dlxRow = -1; dlyRow = 0;
        break;
      default:  // rot == 0
        lxStart = nr.x;
        lyStart = nr.y;
        dlxCol = 1;  dlyCol = 0;
        dlxRow = 0;  dlyRow = 1;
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

    const uint8_t *tone = h_.tone;
    const uint16_t *pR = h_.packR_BE, *pG = h_.packG_BE, *pB = h_.packB_BE;
    uint16_t *dst = dstBE;

    // --- Fast Path A: Pure Bezel Ring (100% Internal SRAM, ZERO PSRAM!) ---
    if (bezelActive_ && !rippleActive_ && !tileHasWave && !tileHasBg &&
        !tileHasConfirm && !tileHasCancelGlow && !tileHasCancelX && !tileHasArrow) {
      const int innerR2 = bezelInnerR2_;
      const uint16_t *sqrtLut = h_.sqrtLut;
      const uint16_t *radH = h_.radHaloSub, *radC = h_.radCoreSub;
      const uint16_t *ahR = h_.angHaloR, *ahG = h_.angHaloG, *ahB = h_.angHaloB;
      const uint16_t *acR = h_.angCoreR, *acG = h_.angCoreG, *acB = h_.angCoreB;
      const int8_t *rimShift = h_.angRimShiftQ4;
      int rowLx = lxStart, rowLy = lyStart;
      for (int row = 0; row < nr.h; ++row, rowLx += dlxRow, rowLy += dlyRow) {
        int lx = rowLx, ly = rowLy;
        for (int col = 0; col < nr.w; ++col, lx += dlxCol, ly += dlyCol) {
          const int dx = lx - kCenter;
          const int dy = ly - kCenter;
          const int r2 = dx * dx + dy * dy;
          if (r2 >= kRadius2 || r2 < innerR2) {
            *dst++ = 0;
            continue;
          }
          const int sqIdx = r2 >> 6;
          const int rQ4 = int(sqrtLut[sqIdx]) +
                          (((int(sqrtLut[sqIdx + 1]) - int(sqrtLut[sqIdx])) * (r2 & 63)) >> 6);
          const int a = fastAtan256(dx, dy);
          const int rSub = ((rQ4 + int(rimShift[a])) >> 2) - (kRadSubMin * 4);
          if (unsigned(rSub) >= unsigned(kRadSubBins)) {
            *dst++ = 0;
            continue;
          }
          const int rh = int(radH[rSub]);
          const int rc = int(radC[rSub]);
          if (!(rh | rc)) {
            *dst++ = 0;
            continue;
          }
          const int lr = ((int(ahR[a]) * rh) + (int(acR[a]) * rc)) >> 8;
          const int lg = ((int(ahG[a]) * rh) + (int(acG[a]) * rc)) >> 8;
          const int lb = ((int(ahB[a]) * rh) + (int(acB[a]) * rc)) >> 8;
          const int d = kDither8[((ly & 3) << 2) | (lx & 3)];
          const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
          const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
          const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
          *dst++ = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
        }
      }
      return;
    }

    // --- Fast Path B: Center Voice Wave + Optional Bezel (ZERO PSRAM!) ---
    if (tileHasWave && !rippleActive_ && !tileHasBg &&
        !tileHasConfirm && !tileHasCancelGlow && !tileHasCancelX && !tileHasArrow) {
      const int innerR2 = bezelInnerR2_;
      const int nStrands = waveStrands_;
      const int coreMaxQ4 = waveCoreMaxQ4_, glowMaxQ4 = waveGlowMaxQ4_;
      const uint16_t *gauss = h_.gauss;
      int rowLx = lxStart, rowLy = lyStart;
      // When dlxCol == 0 (rot 1 & 3), lx is constant across the entire inner
      // loop: hoist cx, env, minY, maxY, and all strand centers out of the loop!
      if (dlxCol == 0) {
        for (int row = 0; row < nr.h; ++row, rowLx += dlxRow, rowLy += dlyRow) {
          const int lx = rowLx;
          const int dx = lx - kCenter;
          const int dx2 = dx * dx;
          const int cx = lx >> 1;
          const int env = int(h_.waveEnvQ8[cx]);
          const int minY = env ? int(h_.waveColMinY[cx]) : kSize;
          const int maxY = env ? int(h_.waveColMaxY[cx]) : -1;
          int sY[pebble_ribbon::kMaxStrands];
          if (env) {
            for (int i = 0; i < nStrands; ++i) sY[i] = int(h_.waveCenterQ4[i][cx]);
          }
          int ly = rowLy;
          for (int col = 0; col < nr.w; ++col, ly += dlyCol) {
            const int dy = ly - kCenter;
            const int r2 = dx2 + dy * dy;
            if (r2 >= kRadius2) { *dst++ = 0; continue; }
            int lr = 0, lg = 0, lb = 0;
            if (ly >= minY && ly <= maxY) {
              const int yq4 = ly << 4;
              int wr = 0, wg = 0, wb = 0, coreSum = 0;
              for (int i = 0; i < nStrands; ++i) {
                const int ad = std::abs(yq4 - sY[i]);
                if (ad < coreMaxQ4) {
                  const int zc = (ad * waveInvSigmaQ8_) >> 8;
                  if (zc < kGaussBins) {
                    const int k = int(gauss[zc]);
                    wr += (int(h_.waveColQ8[i][0]) * k) >> 8;
                    wg += (int(h_.waveColQ8[i][1]) * k) >> 8;
                    wb += (int(h_.waveColQ8[i][2]) * k) >> 8;
                    coreSum += k;
                  }
                }
                if (ad < glowMaxQ4) {
                  const int zg = (ad * waveInvGlowQ8_) >> 8;
                  if (zg < kGaussBins) {
                    const int g = int(gauss[zg]);
                    wr += (int(h_.waveGlowQ8[i][0]) * g) >> 8;
                    wg += (int(h_.waveGlowQ8[i][1]) * g) >> 8;
                    wb += (int(h_.waveGlowQ8[i][2]) * g) >> 8;
                  }
                }
              }
              const int white = coreSum > 180 ? (((coreSum - 180) * int(waveCoreGainQ8_)) >> 8) : 0;
              lr = ((wr + white) * env) >> 8;
              lg = ((wg + white) * env) >> 8;
              lb = ((wb + white) * env) >> 8;
            }
            if (bezelActive_ && r2 >= innerR2) {
              const int sqIdx = r2 >> 6;
              const int rQ4 = int(h_.sqrtLut[sqIdx]) +
                              (((int(h_.sqrtLut[sqIdx + 1]) - int(h_.sqrtLut[sqIdx])) * (r2 & 63)) >> 6);
              const int a = fastAtan256(dx, dy);
              const int rSub = ((rQ4 + int(h_.angRimShiftQ4[a])) >> 2) - (kRadSubMin * 4);
              if (unsigned(rSub) < unsigned(kRadSubBins)) {
                const int rh = int(h_.radHaloSub[rSub]);
                const int rc = int(h_.radCoreSub[rSub]);
                if (rh | rc) {
                  lr += ((int(h_.angHaloR[a]) * rh) + (int(h_.angCoreR[a]) * rc)) >> 8;
                  lg += ((int(h_.angHaloG[a]) * rh) + (int(h_.angCoreG[a]) * rc)) >> 8;
                  lb += ((int(h_.angHaloB[a]) * rh) + (int(h_.angCoreB[a]) * rc)) >> 8;
                }
              }
            }
            if ((lr | lg | lb) == 0) {
              *dst++ = 0;
            } else {
              const int d = kDither8[((ly & 3) << 2) | (lx & 3)];
              const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
              const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
              const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
              *dst++ = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
            }
          }
        }
        return;
      }

      // rot 0 & 2: ly is constant across the row; cache wave RGB per 2-px cx pair!
      for (int row = 0; row < nr.h; ++row, rowLx += dlxRow, rowLy += dlyRow) {
        const int ly = rowLy;
        const int dy = ly - kCenter;
        const int dy2 = dy * dy;
        const int yq4 = ly << 4;
        const int bayerRow = (ly & 3) << 2;
        int lx = rowLx;
        int lastCx = -1, cachedR = 0, cachedG = 0, cachedB = 0;
        for (int col = 0; col < nr.w; ++col, lx += dlxCol) {
          const int dx = lx - kCenter;
          const int r2 = dx * dx + dy2;
          if (r2 >= kRadius2) { *dst++ = 0; continue; }

          const int cx = lx >> 1;
          if (cx != lastCx) {
            lastCx = cx;
            cachedR = cachedG = cachedB = 0;
            if (ly >= h_.waveColMinY[cx] && ly <= h_.waveColMaxY[cx]) {
              const int env = int(h_.waveEnvQ8[cx]);
              if (env > 0) {
                int wr = 0, wg = 0, wb = 0, coreSum = 0;
                for (int i = 0; i < nStrands; ++i) {
                  const int ad = std::abs(yq4 - int(h_.waveCenterQ4[i][cx]));
                  if (ad < coreMaxQ4) {
                    const int zc = (ad * waveInvSigmaQ8_) >> 8;
                    if (zc < kGaussBins) {
                      const int k = int(gauss[zc]);
                      wr += (int(h_.waveColQ8[i][0]) * k) >> 8;
                      wg += (int(h_.waveColQ8[i][1]) * k) >> 8;
                      wb += (int(h_.waveColQ8[i][2]) * k) >> 8;
                      coreSum += k;
                    }
                  }
                  if (ad < glowMaxQ4) {
                    const int zg = (ad * waveInvGlowQ8_) >> 8;
                    if (zg < kGaussBins) {
                      const int g = int(gauss[zg]);
                      wr += (int(h_.waveGlowQ8[i][0]) * g) >> 8;
                      wg += (int(h_.waveGlowQ8[i][1]) * g) >> 8;
                      wb += (int(h_.waveGlowQ8[i][2]) * g) >> 8;
                    }
                  }
                }
                const int white = coreSum > 180 ? (((coreSum - 180) * int(waveCoreGainQ8_)) >> 8) : 0;
                cachedR = ((wr + white) * env) >> 8;
                cachedG = ((wg + white) * env) >> 8;
                cachedB = ((wb + white) * env) >> 8;
              }
            }
          }
          int lr = cachedR, lg = cachedG, lb = cachedB;

          if (bezelActive_ && r2 >= innerR2) {
            const int sqIdx = r2 >> 6;
            const int rQ4 = int(h_.sqrtLut[sqIdx]) +
                            (((int(h_.sqrtLut[sqIdx + 1]) - int(h_.sqrtLut[sqIdx])) * (r2 & 63)) >> 6);
            const int a = fastAtan256(dx, dy);
            const int rSub = ((rQ4 + int(h_.angRimShiftQ4[a])) >> 2) - (kRadSubMin * 4);
            if (unsigned(rSub) < unsigned(kRadSubBins)) {
              const int rh = int(h_.radHaloSub[rSub]);
              const int rc = int(h_.radCoreSub[rSub]);
              if (rh | rc) {
                lr += ((int(h_.angHaloR[a]) * rh) + (int(h_.angCoreR[a]) * rc)) >> 8;
                lg += ((int(h_.angHaloG[a]) * rh) + (int(h_.angCoreG[a]) * rc)) >> 8;
                lb += ((int(h_.angHaloB[a]) * rh) + (int(h_.angCoreB[a]) * rc)) >> 8;
              }
            }
          }

          if ((lr | lg | lb) == 0) {
            *dst++ = 0;
          } else {
            const int d = kDither8[bayerRow | (lx & 3)];
            const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
            const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
            const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
            *dst++ = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
          }
        }
      }
      return;
    }

    // --- General Path: Text + Refractive Ripple + Semantic Overlays ---
    const int confirmQ8 = int(clamp01(st_.confirmMix) * 256.0f);
    const int cancelQ8 = int(clamp01(st_.cancelMix) * 256.0f);
    const int arrowQ8 = int(clamp01(st_.cancelArrowMix) * 256.0f);
    const int innerR2 = bezelInnerR2_;
    int rowLx = lxStart, rowLy = lyStart;

    for (int row = 0; row < nr.h; ++row, rowLx += dlxRow, rowLy += dlyRow) {
      int lx = rowLx, ly = rowLy;
      for (int col = 0; col < nr.w; ++col, lx += dlxCol, ly += dlyCol) {
        const int dx = lx - kCenter;
        const int dy = ly - kCenter;
        const int r2 = dx * dx + dy * dy;
        if (r2 >= kRadius2) { *dst++ = 0; continue; }

        int lr = 0, lg = 0, lb = 0;
        const bool needPolar = rippleActive_ || (bezelActive_ && r2 >= innerR2);
        int rQ4 = 0, rInt = 0, ang = -1;
        if (needPolar) {
          const int sqIdx = r2 >> 6;
          rQ4 = int(h_.sqrtLut[sqIdx]) +
                (((int(h_.sqrtLut[sqIdx + 1]) - int(h_.sqrtLut[sqIdx])) * (r2 & 63)) >> 6);
          rInt = rQ4 >> 4;
        }
        auto getAngle = [&]() -> int {
          if (ang < 0) ang = fastAtan256(dx, dy);
          return ang;
        };

        // Layer 1 & 2: Static Text / Background + Refractive Ripple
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
              const int r8 = ((bg >> 11) * 255 + 15) / 31;
              const int g8 = (((bg >> 5) & 63) * 255 + 31) / 63;
              const int b8 = ((bg & 31) * 255 + 15) / 31;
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

        // Layer 3: Center Voice Wave
        if (tileHasWave) {
          const int cx = lx >> 1;
          if (ly >= h_.waveColMinY[cx] && ly <= h_.waveColMaxY[cx]) {
            const int env = int(h_.waveEnvQ8[cx]);
            if (env > 0) {
              const int yq4 = ly << 4;
              int wr = 0, wg = 0, wb = 0, coreSum = 0;
              for (int i = 0; i < waveStrands_; ++i) {
                const int ad = std::abs(yq4 - int(h_.waveCenterQ4[i][cx]));
                if (ad < waveCoreMaxQ4_) {
                  const int zc = (ad * waveInvSigmaQ8_) >> 8;
                  if (zc < kGaussBins) {
                    const int k = int(h_.gauss[zc]);
                    wr += (int(h_.waveColQ8[i][0]) * k) >> 8;
                    wg += (int(h_.waveColQ8[i][1]) * k) >> 8;
                    wb += (int(h_.waveColQ8[i][2]) * k) >> 8;
                    coreSum += k;
                  }
                }
                if (ad < waveGlowMaxQ4_) {
                  const int zg = (ad * waveInvGlowQ8_) >> 8;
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
        }

        // Layer 4: Chromatic Glass Bezel Ring
        if (bezelActive_ && r2 >= innerR2) {
          const int a = getAngle();
          const int rSub = ((rQ4 + int(h_.angRimShiftQ4[a])) >> 2) - (kRadSubMin * 4);
          if (unsigned(rSub) < unsigned(kRadSubBins)) {
            const int rh = int(h_.radHaloSub[rSub]);
            const int rc = int(h_.radCoreSub[rSub]);
            if (rh | rc) {
              lr += ((int(h_.angHaloR[a]) * rh) + (int(h_.angCoreR[a]) * rc)) >> 8;
              lg += ((int(h_.angHaloG[a]) * rh) + (int(h_.angCoreG[a]) * rc)) >> 8;
              lb += ((int(h_.angHaloB[a]) * rh) + (int(h_.angCoreB[a]) * rc)) >> 8;
            }
          }
        }

        // Layer 5a: Rising Crimson Bottom Glow
        if (tileHasCancelGlow) {
          const int cx = lx - kCenter;
          const int cy = ly - 476;
          const int d2 = cx * cx + cy * cy;
          const int maxR = 115 + ((cancelQ8 * 130) >> 8);
          if (d2 < maxR * maxR) {
            const int d = isqrtApprox(d2);
            const int z = (d * kGaussStep * 3) / std::max(1, maxR);
            if (z < kGaussBins) {
              const int u = maxR - d;
              const int cut = (u * 256) / std::max(1, maxR);
              const int g = (((int(h_.gauss[z]) * cut) >> 8) * cancelQ8) >> 8;
              lr += (g * 520) >> 8;
              lg += (g * 82) >> 8;
              lb += (g * 38) >> 8;
            }
          }
        }

        // Layer 5b: Crisp SDF Emerald Checkmark
        if (tileHasConfirm && std::abs(dx) < 104 && std::abs(dy) < 104) {
          const int d1 = distSegQ4(dx, dy, -32, 2, -8, 26);
          const int d2 = distSegQ4(dx, dy, -8, 26, 36, -24);
          const int d = std::min(d1, d2);
          const int core = clampInt(((116 - d) * 256) / 28, 0, 256);
          const int zGlow = (std::max(0, d - 88) * kGaussStep) / (22 * 16);
          const int glow = (zGlow < kGaussBins) ? int(h_.gauss[zGlow]) : 0;
          const int cAmt = (core * confirmQ8) >> 8;
          const int gAmt = (glow * confirmQ8) >> 8;
          lr += ((cAmt * 195) + (gAmt * 18)) >> 8;
          lg += ((cAmt * 420) + (gAmt * 210)) >> 8;
          lb += ((cAmt * 290) + (gAmt * 125)) >> 8;
        }

        // Layer 5c: Crisp SDF Cancel X
        if (tileHasCancelX && std::abs(dx) < 64 && ly >= 312 && ly < 424) {
          const int py = ly - 368;
          const int d1 = distSegQ4(dx, py, -16, -16, 16, 16);
          const int d2 = distSegQ4(dx, py, 16, -16, -16, 16);
          const int d = std::min(d1, d2);
          const int core = clampInt(((92 - d) * 256) / 24, 0, 256);
          const int zGlow = (std::max(0, d - 72) * kGaussStep) / (20 * 16);
          const int glow = (zGlow < kGaussBins) ? int(h_.gauss[zGlow]) : 0;
          const int cAmt = (core * cancelQ8) >> 8;
          const int gAmt = (glow * cancelQ8) >> 8;
          lr += ((cAmt * 460) + (gAmt * 230)) >> 8;
          lg += ((cAmt * 115) + (gAmt * 42)) >> 8;
          lb += ((cAmt * 95) + (gAmt * 24)) >> 8;
        }

        // Layer 5d: Crisp SDF Up Arrow
        if (tileHasArrow) {
          const int py = ly - 372;
          const int d1 = distSegQ4(dx, py, 0, -14, 0, 14);
          const int d2 = distSegQ4(dx, py, -10, -4, 0, -14);
          const int d3 = distSegQ4(dx, py, 10, -4, 0, -14);
          const int d = std::min(d1, std::min(d2, d3));
          const int core = clampInt(((60 - d) * 256) / 20, 0, 256);
          const int cAmt = (core * arrowQ8) >> 8;
          lr += (cAmt * 340) >> 8;
          lg += (cAmt * 345) >> 8;
          lb += (cAmt * 360) >> 8;
        }

        if ((lr | lg | lb) == 0) {
          *dst++ = 0;
        } else {
          const int d = kDither8[((ly & 3) << 2) | (lx & 3)];
          const int tr = tone[lr >= kToneBins ? (kToneBins - 1) : lr];
          const int tg = tone[lg >= kToneBins ? (kToneBins - 1) : lg];
          const int tb = tone[lb >= kToneBins ? (kToneBins - 1) : lb];
          *dst++ = uint16_t(pR[tr + d] | pG[tg + (d >> 1)] | pB[tb + d]);
        }
      }
    }
  }

  // Host-endian full-or-partial framebuffer render (for USB SCREENSHOT and
  // simulator reference comparison). Uses a 2 KB stack strip (safe on ESP32-S3)
  // and reuses renderNativeTileBE so output is 100% bit-identical to DMA.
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
  static constexpr int kRadSubMin = GlassHot::kRadSubMin;
  static constexpr int kRadSubBins = GlassHot::kRadSubBins;
  static constexpr int kWaveCols = GlassHot::kWaveCols;
  static constexpr float kWaveFreq[3] = {3.1415927f * 1.15f, 3.1415927f * 2.35f, 3.1415927f * 5.0f};
  // 4x4 Bayer matrix scaled to 0..7 for 5-bit channel dithering (6-bit uses >>1).
  static constexpr uint8_t kDither8[16] = {0, 4, 1, 5, 6, 2, 7, 3, 1, 5, 0, 4, 7, 3, 6, 2};

  GlassHot &h_;
  // Precomputed once in constructor, read only in prepareFrame (not per-pixel).
  float waveEnv_[kWaveCols], waveFan_[kWaveCols];
  float sinU_[3][kWaveCols], cosU_[3][kWaveCols];

  FrameState st_{};
  bool bezelActive_ = false;
  int bezelInnerR_ = kRadius, bezelInnerR2_ = kRadius2;
  bool rippleActive_ = false;
  int rippleMinR_ = kRadius, rippleMaxR_ = -1;
  bool waveActive_ = false;
  int waveStrands_ = 5, waveReach_ = 0, waveTop_ = kCenter, waveBottom_ = kCenter;
  int waveInvSigmaQ8_ = 0, waveInvGlowQ8_ = 0;
  int waveCoreMaxQ4_ = 0, waveGlowMaxQ4_ = 0;
  uint16_t waveCoreGainQ8_ = 0;
  bool confirmActive_ = false, cancelActive_ = false, cancelArrowActive_ = false;
  uint16_t textOpacityQ8_ = 256;

  static inline uint16_t bswap16(uint16_t v) { return uint16_t((v >> 8) | (v << 8)); }
  static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
  static inline float clamp01(float v) { return clampf(v, 0.0f, 1.0f); }
  static inline float lerp(float a, float b, float k) { return a + (b - a) * k; }
  static inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

  inline bool rectIntersectsBg(int x0, int y0, int x1, int y1) const {
    const int tx0 = x0 / pebble_dirty::kTile, tx1 = (x1 - 1) / pebble_dirty::kTile;
    const int ty0 = y0 / pebble_dirty::kTile, ty1 = (y1 - 1) / pebble_dirty::kTile;
    const uint32_t mask = ((tx1 - tx0 + 1) >= 32) ? ~0u : (((1u << (tx1 - tx0 + 1)) - 1u) << tx0);
    for (int ty = ty0; ty <= ty1; ++ty) {
      if (h_.bgMask.rows[ty] & mask) return true;
    }
    return false;
  }

  // Division-free octant atan2 returning 0..255 (kAngBins), 100% internal SRAM.
  inline int fastAtan256(int dx, int dy) const {
    const int ax = dx < 0 ? -dx : dx;
    const int ay = dy < 0 ? -dy : dy;
    const int mx = ax > ay ? ax : ay;
    if (mx == 0) return 0;
    const int mn = ax > ay ? ay : ax;
    const int ratio = int((uint32_t(mn) * h_.invMax[mx < kRadBins ? mx : (kRadBins - 1)]) >> 8);
    const int oct = h_.atanLut[ratio > 255 ? 255 : ratio];  // 0..32
    int a = (ax >= ay) ? oct : (64 - oct);
    if (dx < 0) a = 128 - a;
    if (dy < 0) a = (256 - a) & 255;
    return a & 255;
  }

  inline int isqrtApprox(int n) const {
    if (n <= 0) return 0;
    if (n < 65536) {
      const int i = n >> 6;
      const int f = n & 63;
      return (int(h_.sqrtLut[i]) + (((int(h_.sqrtLut[i + 1]) - int(h_.sqrtLut[i])) * f) >> 6)) >> 4;
    }
    return int(std::sqrt(float(n)));
  }

  inline int distSegQ4(int px, int py, int ax, int ay, int bx, int by) const {
    const int vx = bx - ax, vy = by - ay;
    const int wx = px - ax, wy = py - ay;
    const int len2 = vx * vx + vy * vy;
    int tQ8 = len2 > 0 ? ((wx * vx + wy * vy) * 256) / len2 : 0;
    tQ8 = clampInt(tQ8, 0, 256);
    const int dxQ4 = (px - ax) * 16 - ((vx * tQ8) >> 4);
    const int dyQ4 = (py - ay) * 16 - ((vy * tQ8) >> 4);
    const int d2Q8 = (dxQ4 * dxQ4 + dyQ4 * dyQ4) >> 4;
    if (d2Q8 < 65536) {
      const int i = d2Q8 >> 6;
      const int f = d2Q8 & 63;
      return (int(h_.sqrtLut[i]) + (((int(h_.sqrtLut[i + 1]) - int(h_.sqrtLut[i])) * f) >> 6)) >> 2;
    }
    return int(std::sqrt(float(dxQ4 * dxQ4 + dyQ4 * dyQ4)));
  }

  static inline int sampleBgChannelR(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int top = (r0[0] >> 11) * (16 - fx) + (r0[1] >> 11) * fx;
    const int bot = (r1[0] >> 11) * (16 - fx) + (r1[1] >> 11) * fx;
    return (((top * (16 - fy) + bot * fy + 128) >> 8) * 255 + 15) / 31;
  }

  static inline int sampleBgChannelG(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int top = ((r0[0] >> 5) & 63) * (16 - fx) + ((r0[1] >> 5) & 63) * fx;
    const int bot = ((r1[0] >> 5) & 63) * (16 - fx) + ((r1[1] >> 5) & 63) * fx;
    return (((top * (16 - fy) + bot * fy + 128) >> 8) * 255 + 31) / 63;
  }

  static inline int sampleBgChannelB(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int top = (r0[0] & 31) * (16 - fx) + (r0[1] & 31) * fx;
    const int bot = (r1[0] & 31) * (16 - fx) + (r1[1] & 31) * fx;
    return (((top * (16 - fy) + bot * fy + 128) >> 8) * 255 + 15) / 31;
  }
};

}  // namespace pebble_glass
