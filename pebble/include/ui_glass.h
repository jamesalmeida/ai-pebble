#pragma once
// Fixed-point liquid-glass UI renderer for the 466x466 round CO5300 AMOLED.
// Pure C++17 (no Arduino/IDF deps): compiles identically in the host CO5300
// partial-update simulator and on ESP32-S3, with clean integer hot loops
// designed for Xtensa LX7 PIE SIMD acceleration.
//
// Visual layers composited per dirty tile:
//   1. Cached static background/text layer (4-bit antialiased RGB565 in bgFb)
//   2. Radial refractive glass shockwave with R/G/B chromatic dispersion + caustic
//   3. Center liquid-glass voice wave (Theme-synced, mic/reply-reactive)
//   4. Always-alive chromatic glass bezel ring (organic multi-harmonic rim glow)
//   5. Semantic state overlays: emerald confirm checkmark, crimson rising cancel + X
//
// All polar math uses ~3.3 KB of internal-RAM-friendly integer LUTs (no float,
// no division in the inner pixel loop).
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
constexpr int kAngBins = 512;
constexpr int kRadBins = 256;
constexpr int kToneBins = 2048;  // Q8 input 0..8.0

enum class Mode { Idle, Listening, Thinking, Reply, Confirm, Cancel };

struct FrameState {
  float timeSec = 0.0f;
  Mode mode = Mode::Idle;

  // Center voice wave (0..1 presence + 0..1 audio loudness).
  float waveAlpha = 0.0f;
  float voiceLevel = 0.0f;
  float wavePhase = 0.0f;
  float waveRipple = 0.0f;

  // Perimeter chromatic glass bezel ring.
  float bezelAlpha = 1.0f;      // overall ring presence
  float bezelIntensity = 1.0f;  // bloom & brightness multiplier (surges on ripple hit)
  float bezelSpeed = 1.0f;      // angular rotation multiplier (higher when Thinking)
  float bezelWidth = 1.0f;      // radial thickness multiplier

  // Radial refractive glass shockwave (0 = inactive).
  bool rippleActive = false;
  float rippleRadius = 0.0f;    // center radius in pixels (0..250)
  float rippleWidth = 36.0f;    // half-width of wave ring in pixels
  float rippleStrength = 22.0f; // peak radial lens displacement in pixels
  float rippleCaustic = 1.0f;   // peak specular crest glow (0..1.5)

  // Text layer opacity (0..1) applied when compositing bgFb.
  float textOpacity = 1.0f;

  // Semantic overlays (0..1, smoothly eased).
  float confirmMix = 0.0f;      // emerald ring + glowing checkmark
  float cancelMix = 0.0f;       // rising crimson bottom glow + X + dimmed text
  float cancelArrowMix = 0.0f;  // subtle upward release cue when backing out of cancel

  pebble_ribbon::Theme theme = pebble_ribbon::prism();
};

// Fast integer-only 4-bit antialiased text helper into logical RGB565 bgFb.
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
        const int a = (int(cov4) * int(alphaScale) + 7) / 15;  // 0..255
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

// Wrap and optically center multiline text inside the circular safe zone.
// Returns the tight bounding rect written so callers can markOnceRect().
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
    const char *lastBreakP = nullptr;
    int lastBreakLen = 0;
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
      if (clen + wlen >= 94) {
        p = wordStart;
        break;
      }
      std::memcpy(cand + clen, word, size_t(wlen));
      clen += wlen;
      cand[clen] = 0;
      if (len > 0 && textWidth4(cand, f) > maxWidth) {
        p = wordStart;
        break;
      }
      std::memcpy(buf, cand, size_t(clen + 1));
      len = clen;
      lastBreakP = p;
      lastBreakLen = len;
      while (*p == ' ') ++p;
    }
    if (*p == '\n') ++p;
    (void)lastBreakP;
    (void)lastBreakLen;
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

// Internal-RAM-resident hot lookup tables (~10.5 KB total) so PSRAM cache
// streaming of the 434 KB framebuffers never evicts polar/tone/bezel LUTs.
struct GlassHot {
  static constexpr int kGaussStep = 64;
  static constexpr int kGaussBins = 4 * kGaussStep + 2;
  static constexpr int kRadSubBins = kRadBins * 4;
  uint8_t tone[kToneBins];
  uint16_t gauss[kGaussBins];
  uint16_t sqrtLut[1025];
  uint16_t invR[kRadBins];
  uint32_t invMax[kRadBins];
  uint8_t atanLut[256];
  uint16_t radHaloSub[kRadSubBins];
  uint16_t radCoreSub[kRadSubBins];
};
inline GlassHot &glassHot() { static GlassHot h; return h; }

// Pure integer/fixed-point liquid-glass renderer.
class GlassRenderer {
 public:
  GlassRenderer() : h_(glassHot()) {
    // 1. Filmic tone curve: 255 * (1 - exp(-1.55 * x)) for x in [0, 8).
    for (int i = 0; i < kToneBins; ++i) {
      const float x = float(i) / 256.0f;
      h_.tone[i] = uint8_t(255.0f * (1.0f - std::exp(-1.55f * x)) + 0.5f);
    }
    // 2. Gaussian LUT: exp(-z^2) in Q8 (0..256) for z in [0, 4.0) at 1/64 steps.
    for (int i = 0; i < kGaussBins; ++i) {
      const float z = float(i) / float(kGaussStep);
      h_.gauss[i] = uint16_t(256.0f * std::exp(-z * z) + 0.5f);
    }
    // 3. Fast integer polar LUTs (~3.3 KB total, internal-SRAM resident):
    //    sqrtLut[k] = round(sqrt(k * 64) * 16) in Q4 pixels (for r^2 up to 65536).
    for (int i = 0; i <= 1024; ++i) {
      h_.sqrtLut[i] = uint16_t(std::sqrt(float(i * 64)) * 16.0f + 0.5f);
    }
    //    invR[r] = round(4096 / max(r, 1)) in Q12 for unit radial normal.
    h_.invR[0] = 0;
    for (int r = 1; r < kRadBins; ++r) {
      h_.invR[r] = uint16_t((4096 + r / 2) / r);
    }
    //    invMax[m] = round(65536 / max(m, 1)) for division-free atan ratio.
    h_.invMax[0] = 0;
    for (int m = 1; m < kRadBins; ++m) {
      h_.invMax[m] = uint32_t((65536u + uint32_t(m / 2)) / uint32_t(m));
    }
    //    atanLut[i] = round(atan(i / 255.0) * 512 / (2*pi)) in 0..64 (1 octant).
    for (int i = 0; i < 256; ++i) {
      h_.atanLut[i] = uint8_t(std::atan(float(i) / 255.0f) * (512.0f / 6.2831853f) + 0.5f);
    }
    // 4. Center voice wave horizontal geometry.
    for (int x = 0; x < kSize; ++x) {
      const float u = (x + 0.5f - kCenter) / float(kRadius);
      const float au = std::fabs(u);
      // Taper cleanly to zero before reaching the bezel ring (|u| >= 0.88).
      const float w = au >= 0.88f ? 0.0f : std::cos(au / 0.88f * 1.5707963f);
      waveEnv_[x] = w * w;
      waveFan_[x] = std::pow(au, 1.35f);
      for (int k = 0; k < 3; ++k) {
        sinU_[k][x] = std::sin(kWaveFreq[k] * u);
        cosU_[k][x] = std::cos(kWaveFreq[k] * u);
      }
    }
  }

  // Precompute all 1D per-frame tables (< 0.05 ms) and mark the exact dirty
  // regions needed by this frame into `dirty`.
  void prepareFrame(const FrameState &st, pebble_dirty::DirtyTracker &dirty) {
    st_ = st;
    const float t = st.timeSec;

    // --- 1. Chromatic Glass Bezel Angular LUT (512 bins) ---
    bezelActive_ = (st.bezelAlpha > 0.004f);
    if (bezelActive_) {
      // Base theme stops (cool cobalt, cyan, warm pearl, amber, coral) for Prism look.
      const int tn = std::max(2, std::min<int>(pebble_ribbon::kMaxStrands, st.theme.n));
      const float confirm = clamp01(st.confirmMix);
      const float cancel = clamp01(st.cancelMix);
      const float baseMix = std::max(0.0f, 1.0f - confirm - cancel * 0.85f);

      // Compute ripple impact boost when shockwave meets the outer rim.
      float rimImpact = 0.0f;
      if (st.rippleActive) {
        const float d = (st.rippleRadius - 216.0f) / 28.0f;
        rimImpact = std::exp(-d * d) * 0.85f;
      }
      const float intens = st.bezelAlpha * (st.bezelIntensity + rimImpact);

      for (int a = 0; a < kAngBins; ++a) {
        const float th = float(a) * (6.2831853f / float(kAngBins));
        // Multi-harmonic organic drifting lobes around the circular glass rim.
        const float p1 = th - t * 1.15f * st.bezelSpeed;
        const float p2 = th * 2.0f + t * 0.82f * st.bezelSpeed;
        const float p3 = th - t * 0.55f * st.bezelSpeed + 2.35f;

        // Palette coordinate wraps smoothly around the circle with organic flow.
        float uCol = 0.5f + 0.5f * std::sin(p1 + 0.35f * std::sin(p2));
        // Sample the user's Prism/custom ribbon theme smoothly.
        const float fIdx = uCol * float(tn - 1);
        const int i0 = std::min(tn - 2, std::max(0, int(fIdx)));
        const float frac = fIdx - float(i0);
        float pr = lerp(st.theme.rgb[i0][0], st.theme.rgb[i0 + 1][0], frac) / 255.0f;
        float pg = lerp(st.theme.rgb[i0][1], st.theme.rgb[i0 + 1][1], frac) / 255.0f;
        float pb = lerp(st.theme.rgb[i0][2], st.theme.rgb[i0 + 1][2], frac) / 255.0f;

        // Add subtle warm-vs-cool glass dispersion modulation like the video.
        const float warmLobe = std::pow(0.5f + 0.5f * std::cos(p3), 2.4f);
        const float coolLobe = std::pow(0.5f + 0.5f * std::cos(p1 + 3.14159f), 2.0f);
        pr = pr * 0.68f + warmLobe * 0.62f + coolLobe * 0.10f;
        pg = pg * 0.68f + warmLobe * 0.28f + coolLobe * 0.34f;
        pb = pb * 0.68f + warmLobe * 0.08f + coolLobe * 0.72f;

        // Traveling luminance modulation (so the glass feels alive, not flat).
        const float waveBright = 0.52f + 0.48f * (0.65f * (0.5f + 0.5f * std::cos(p1)) +
                                                  0.35f * (0.5f + 0.5f * std::cos(p2)));
        // Crisp hot-white specular arc along parts of the rim.
        const float specArc = std::pow(0.5f + 0.5f * std::cos(p1 + 0.4f), 3.0f) * 0.55f +
                              std::pow(0.5f + 0.5f * std::cos(p2 - 1.1f), 4.0f) * 0.45f;

        // Semantic confirm (emerald green) & cancel (bottom-heavy fiery crimson-orange).
        // Bottom of screen is theta = +pi/2 (a = 128).
        const float bottomWeight = std::pow(0.5f + 0.5f * std::sin(th), 2.0f);
        const float cr = 0.06f, cg = 0.98f, cb = 0.56f;  // emerald
        const float xr = 1.25f * (0.22f + 1.05f * bottomWeight);
        const float xg = 0.22f * (0.15f + 0.95f * bottomWeight);
        const float xb = 0.12f * (0.15f + 0.40f * bottomWeight);

        const float r = (pr * waveBright * baseMix + cr * confirm + xr * cancel) * intens;
        const float g = (pg * waveBright * baseMix + cg * confirm + xg * cancel) * intens;
        const float b = (pb * waveBright * baseMix + cb * confirm + xb * cancel) * intens;

        // Store Q8 HDR values (256 = 1.0).
        angHaloR_[a] = uint16_t(clampf(r * 245.0f, 0.0f, 1400.0f));
        angHaloG_[a] = uint16_t(clampf(g * 245.0f, 0.0f, 1400.0f));
        angHaloB_[a] = uint16_t(clampf(b * 245.0f, 0.0f, 1400.0f));

        // Crisp white/tinted specular filament along the rim peak.
        const float coreBase = (0.34f + 0.66f * specArc) * (1.0f - 0.35f * cancel) + 0.38f * confirm;
        angCoreR_[a] = uint16_t(clampf((0.62f * coreBase + 0.38f * r) * intens * 310.0f, 0.0f, 1500.0f));
        angCoreG_[a] = uint16_t(clampf((0.66f * coreBase + 0.34f * g) * intens * 310.0f, 0.0f, 1500.0f));
        angCoreB_[a] = uint16_t(clampf((0.72f * coreBase + 0.28f * b) * intens * 310.0f, 0.0f, 1500.0f));

        // Smooth subpixel organic rim breathing in Q4 pixels (-12..+12 = +/-0.75 px).
        angRimShiftQ4_[a] = int8_t(clampf((std::sin(p2) * 0.7f + std::cos(p1) * 0.45f) * 10.0f, -16.0f, 16.0f));
      }

      // Radial bezel envelope in Q2 subpixels (1024 bins = 0.25 px step) for
      // silky, zero-aliasing glass rim falloff.
      const float bw = std::max(0.55f, st.bezelWidth) * (1.0f + 0.25f * rimImpact + 0.18f * confirm);
      const float haloSigma = 8.4f * bw;
      const float coreSigma = 2.1f * std::sqrt(bw);
      bezelInnerR_ = std::max(162, int(223.5f - haloSigma * 2.65f) - 2);
      for (int q = 0; q < kRadSubBins; ++q) {
        const float r = float(q) * 0.25f;
        if (r >= float(kRadius)) {
          h_.radHaloSub[q] = 0;
          h_.radCoreSub[q] = 0;
          continue;
        }
        // Crisp outer bezel edge anti-aliasing at r = 229.5..233.
        const float outerFade = r > 229.0f ? clamp01((232.8f - r) / 3.8f) : 1.0f;
        const float dh = (r - 223.5f) / haloSigma;
        const float dc = (r - 224.2f) / coreSigma;
        // Asymmetric inward bloom: lush inward fade, tight outer edge.
        const float dhAdj = (r < 223.5f) ? dh : dh * 1.55f;
        const float hVal = std::exp(-dhAdj * dhAdj) * outerFade;
        const float cVal = std::exp(-dc * dc) * outerFade;
        h_.radHaloSub[q] = uint16_t(clampf(hVal * 256.0f, 0.0f, 256.0f));
        h_.radCoreSub[q] = uint16_t(clampf(cVal * 256.0f, 0.0f, 256.0f));
      }
      dirty.markDynamicAnnulus(bezelInnerR_, kRadius);
    } else {
      bezelInnerR_ = kRadius + 1;
    }

    // --- 2. Radial Refractive Glass Ripple LUT (256 bins) ---
    rippleActive_ = st.rippleActive && (st.rippleStrength > 0.25f);
    rippleMinR_ = kRadius + 1;
    rippleMaxR_ = -1;
    std::memset(rippleDispQ4_, 0, sizeof(rippleDispQ4_));
    std::memset(rippleCausticQ8_, 0, sizeof(rippleCausticQ8_));
    std::memset(rippleChromaQ8_, 0, sizeof(rippleChromaQ8_));
    if (rippleActive_) {
      const float R = st.rippleRadius;
      const float W = std::max(8.0f, st.rippleWidth);
      const int r0 = std::max(0, int(std::floor(R - W)));
      const int r1 = std::min(kRadius - 1, int(std::ceil(R + W)));
      for (int r = r0; r <= r1; ++r) {
        const float u = (float(r) - R) / W;
        if (std::fabs(u) >= 1.0f) continue;
        const float env = (1.0f - u * u);
        const float env2 = env * env;
        const float s = std::sin(3.14159265f * u);
        // Smooth optical lens displacement in Q4 subpixels.
        const float disp = -s * env2 * st.rippleStrength;
        rippleDispQ4_[r] = int16_t(clampf(disp * 16.0f, -768.0f, 768.0f));
        // Crystalline thin specular glass crest (sharp highlight, low haze over black).
        const float crest = std::exp(-u * u * 18.0f);
        const float caust = crest * st.rippleCaustic * 0.42f;
        rippleCausticQ8_[r] = uint16_t(clampf(caust * 256.0f, 0.0f, 256.0f));
        // Subtle chromatic prism glint along the leading/trailing glass ridge.
        const float ridge = std::exp(-u * u * 9.0f) * s;
        rippleChromaQ8_[r] = int16_t(clampf(ridge * st.rippleCaustic * 190.0f, -256.0f, 256.0f));
      }
      if (r1 >= r0) {
        rippleMinR_ = r0;
        rippleMaxR_ = r1;
        dirty.markDynamicAnnulus(rippleMinR_, rippleMaxR_);
      } else {
        rippleActive_ = false;
      }
    }

    // --- 3. Center Liquid-Glass Voice Wave (Fixed-Point Column Curves) ---
    waveActive_ = (st.waveAlpha > 0.004f);
    waveTop_ = kCenter;
    waveBottom_ = kCenter;
    if (waveActive_) {
      const auto &th = st.theme;
      waveStrands_ = std::max(pebble_ribbon::kMinStrands, std::min<int>(pebble_ribbon::kMaxStrands, th.n));
      const float react = th.react / 100.0f;
      const float level = clamp01(st.voiceLevel) * react;
      const float stagger = th.stagger / 100.0f * 1.15f;
      const float waveAmp = (16.0f + th.wave / 100.0f * 52.0f) * (0.28f + level * 1.45f) * st.waveAlpha;
      const float spread = (th.spread / 100.0f) * (10.0f + level * 14.0f) * st.waveAlpha;
      const float sigma = (2.2f + th.thickness / 100.0f * 4.5f) * (0.85f + 0.35f * level);
      const float glowSigma = sigma * 4.2f;
      const float glowAmp = (0.32f + th.glow / 100.0f * 0.36f) * st.waveAlpha;
      const float bright = (0.85f + 0.55f * level) * st.waveAlpha;

      waveInvSigmaQ8_ = int(float(kGaussStep) * 16.0f / sigma);      // scales |dy_q4| -> gauss idx
      waveInvGlowQ8_ = int(float(kGaussStep) * 16.0f / glowSigma);
      waveReach_ = int(std::ceil(std::max(sigma * 2.6f, glowSigma * 2.2f))) + 2;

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
          waveColQ8_[i][c] = uint16_t(clampf(v * 256.0f, 0.0f, 1024.0f));
          waveGlowQ8_[i][c] = uint16_t(clampf(v * glowAmp * 256.0f, 0.0f, 1024.0f));
        }
      }
      // Also build a bright luminous white-core swell in the middle (like 00:00.5 & 00:10.0).
      waveCoreGainQ8_ = uint16_t(clampf((0.65f + 1.15f * level) * st.waveAlpha * 256.0f, 0.0f, 1024.0f));

      int loY = kSize, hiY = 0;
      for (int x = 0; x < kSize; ++x) {
        const float env = waveEnv_[x];
        waveEnvQ8_[x] = uint16_t(clampf(env * 256.0f, 0.0f, 256.0f));
        if (env < 0.004f) {
          waveColMinY_[x] = kCenter;
          waveColMaxY_[x] = kCenter - 1;
          continue;
        }
        int colLo = kSize, colHi = 0;
        for (int i = 0; i < waveStrands_; ++i) {
          const float s0 = sinU_[0][x] * cp[i][0] + cosU_[0][x] * sp[i][0];
          const float s1 = sinU_[1][x] * cp[i][1] + cosU_[1][x] * sp[i][1];
          const float s2 = sinU_[2][x] * cp[i][2] + cosU_[2][x] * sp[i][2];
          // Pinch tightly at tips, bloom smoothly in center.
          const float cy = float(kCenter) +
                           waveAmp * env * (0.70f * s0 + 0.30f * s1) +
                           level * 22.0f * env * s2 +
                           off[i] * (1.2f * env + spread * env * (0.35f + 0.65f * waveFan_[x]));
          const int yq4 = int(cy * 16.0f + 0.5f);
          waveCenterQ4_[i][x] = int16_t(yq4);
          colLo = std::min(colLo, (yq4 >> 4) - waveReach_);
          colHi = std::max(colHi, (yq4 >> 4) + waveReach_);
        }
        waveColMinY_[x] = int16_t(std::max(0, colLo));
        waveColMaxY_[x] = int16_t(std::min(kSize - 1, colHi));
        loY = std::min(loY, int(waveColMinY_[x]));
        hiY = std::max(hiY, int(waveColMaxY_[x]));
      }
      if (hiY >= loY) {
        waveTop_ = loY;
        waveBottom_ = hiY + 1;
        dirty.markDynamicRect(28, waveTop_, kSize - 28, waveBottom_);
      } else {
        waveActive_ = false;
      }
    }

    // --- 4. Semantic Overlays (Confirm Checkmark / Cancel Bottom Glow + X) ---
    confirmActive_ = (st.confirmMix > 0.004f);
    if (confirmActive_) {
      dirty.markDynamicRect(kCenter - 104, kCenter - 104, kCenter + 104, kCenter + 104);
    }
    cancelActive_ = (st.cancelMix > 0.004f);
    if (cancelActive_) {
      // Rising red glow from bottom + X icon (circle mask trims corners).
      dirty.markDynamicRect(0, 210, kSize, kSize);
    }
    cancelArrowActive_ = (st.cancelArrowMix > 0.004f);
    if (cancelArrowActive_) {
      dirty.markDynamicRect(kCenter - 36, 336, kCenter + 36, 408);
    }
    const uint16_t newTextOp =
        uint16_t(clampf(st.textOpacity * (1.0f - 0.62f * clamp01(st.cancelMix)) * 256.0f, 0.0f, 256.0f));
    if (newTextOp != textOpacityQ8_) {
      dirty.markOnceRect(50, 60, kSize - 50, kSize - 60);
    }
    textOpacityQ8_ = newTextOp;
  }

  // Render a single logical tile/span rect into a native-oriented RGB565
  // framebuffer `fb` (honoring `rot` 0..3), reading static content from `bgFb`.
  // Strictly integer/fixed-point in the per-pixel inner loop.
  void renderTile(uint16_t *fb, int rot, const uint16_t *bgFb, const pebble_dirty::Rect &rect) const {
    const int x0 = rect.x, y0 = rect.y;
    const int x1 = rect.x + rect.w, y1 = rect.y + rect.h;
    const int rMode = rot & 3;
    const int colStep = (rMode == 0) ? 1 : (rMode == 1) ? kSize : (rMode == 2) ? -1 : -kSize;

    // Tile-level coarse checks so we skip layers that cannot intersect this rect.
    const bool tileHasWave = waveActive_ && (y1 > waveTop_) && (y0 < waveBottom_);
    const bool tileHasConfirm = confirmActive_ && (x1 > kCenter - 104) && (x0 < kCenter + 104) &&
                                (y1 > kCenter - 104) && (y0 < kCenter + 104);
    const bool tileHasCancelGlow = cancelActive_ && (y1 > 210);
    const bool tileHasCancelX = cancelActive_ && (x1 > kCenter - 64) && (x0 < kCenter + 64) &&
                                (y1 > 312) && (y0 < 424);
    const bool tileHasArrow = cancelArrowActive_ && (x1 > kCenter - 36) && (x0 < kCenter + 36) &&
                              (y1 > 336) && (y0 < 408);

    const int confirmQ8 = int(clamp01(st_.confirmMix) * 256.0f);
    const int cancelQ8 = int(clamp01(st_.cancelMix) * 256.0f);
    const int arrowQ8 = int(clamp01(st_.cancelArrowMix) * 256.0f);

    // Fast PIE-SIMD bezel-only path when this tile contains only the animated
    // bezel ring over static background (no ripple, wave, or semantic overlays).
    const bool bezelFastPath = bezelActive_ && !rippleActive_ && !tileHasWave &&
                               !tileHasConfirm && !tileHasCancelGlow && !tileHasCancelX && !tileHasArrow;

    for (int y = y0; y < y1; ++y) {
      const int dy = y - kCenter;
      const int dy2 = dy * dy;
      const int bayerRow = (y & 3) << 2;
      int dstIdx = pebble_ribbon::Renderer::index(x0, y, rMode);
      const uint16_t *bgRow = bgFb ? (bgFb + y * kSize) : nullptr;

      if (bezelFastPath) {
        int x = x0;
        // Vectorized 8-pixel batches using Xtensa LX7 PIE SIMD on ESP32-S3.
        alignas(16) int16_t hR[8], hG[8], hB[8], cR[8], cG[8], cB[8], radH[8], radC[8];
        alignas(16) int16_t outR[8], outG[8], outB[8];
        while (x + 8 <= x1) {
          bool anyBezel = false;
          for (int k = 0; k < 8; ++k) {
            const int px = x + k;
            const int dx = px - kCenter;
            const int r2 = dx * dx + dy2;
            if (r2 >= kRadius * kRadius) {
              radH[k] = radC[k] = 0;
              hR[k] = hG[k] = hB[k] = cR[k] = cG[k] = cB[k] = 0;
              continue;
            }
            const int sqIdx = r2 >> 6;
            const int sqFrac = r2 & 63;
            const int rQ4 = int(h_.sqrtLut[sqIdx]) +
                            (((int(h_.sqrtLut[sqIdx + 1]) - int(h_.sqrtLut[sqIdx])) * sqFrac) >> 6);
            if ((rQ4 >> 4) >= bezelInnerR_) {
              const int a = fastAtan512(dx, dy);
              const int rSub = clampInt((rQ4 + int(angRimShiftQ4_[a])) >> 2, 0, kRadSubBins - 1);
              radH[k] = int16_t(h_.radHaloSub[rSub]);
              radC[k] = int16_t(h_.radCoreSub[rSub]);
              hR[k] = int16_t(angHaloR_[a]); hG[k] = int16_t(angHaloG_[a]); hB[k] = int16_t(angHaloB_[a]);
              cR[k] = int16_t(angCoreR_[a]); cG[k] = int16_t(angCoreG_[a]); cB[k] = int16_t(angCoreB_[a]);
              anyBezel = true;
            } else {
              radH[k] = radC[k] = 0;
              hR[k] = hG[k] = hB[k] = cR[k] = cG[k] = cB[k] = 0;
            }
          }
          if (anyBezel) {
            pebble_simd::bezelMulAdd8(outR, hR, radH, cR, radC);
            pebble_simd::bezelMulAdd8(outG, hG, radH, cG, radC);
            pebble_simd::bezelMulAdd8(outB, hB, radH, cB, radC);
          }
          for (int k = 0; k < 8; ++k, dstIdx += colStep) {
            const int px = x + k;
            const int dx = px - kCenter;
            if (dx * dx + dy2 >= kRadius * kRadius) { fb[dstIdx] = 0; continue; }
            int lr = anyBezel ? int(outR[k]) : 0;
            int lg = anyBezel ? int(outG[k]) : 0;
            int lb = anyBezel ? int(outB[k]) : 0;
            if (bgRow && textOpacityQ8_ > 0) {
              const uint16_t bg = bgRow[px];
              if (bg) {
                const int r8 = ((bg >> 11) * 255 + 15) / 31;
                const int g8 = (((bg >> 5) & 63) * 255 + 31) / 63;
                const int b8 = ((bg & 31) * 255 + 15) / 31;
                lr += (r8 * textOpacityQ8_ * 340) >> 16;
                lg += (g8 * textOpacityQ8_ * 340) >> 16;
                lb += (b8 * textOpacityQ8_ * 340) >> 16;
              }
            }
            if ((lr | lg | lb) == 0) {
              fb[dstIdx] = 0;
            } else {
              const int tr = h_.tone[lr >= kToneBins ? (kToneBins - 1) : lr];
              const int tg = h_.tone[lg >= kToneBins ? (kToneBins - 1) : lg];
              const int tb = h_.tone[lb >= kToneBins ? (kToneBins - 1) : lb];
              const int d = kDither[bayerRow | (px & 3)];
              fb[dstIdx] = uint16_t((q565(tr, 31, d) << 11) | (q565(tg, 63, d) << 5) | q565(tb, 31, d));
            }
          }
          x += 8;
        }
        // Tail pixels (< 8 remaining on right edge of tile).
        for (; x < x1; ++x, dstIdx += colStep) {
          const int dx = x - kCenter;
          const int r2 = dx * dx + dy2;
          if (r2 >= kRadius * kRadius) { fb[dstIdx] = 0; continue; }
          int lr = 0, lg = 0, lb = 0;
          if (bgRow && textOpacityQ8_ > 0) {
            const uint16_t bg = bgRow[x];
            if (bg) {
              const int r8 = ((bg >> 11) * 255 + 15) / 31;
              const int g8 = (((bg >> 5) & 63) * 255 + 31) / 63;
              const int b8 = ((bg & 31) * 255 + 15) / 31;
              lr += (r8 * textOpacityQ8_ * 340) >> 16;
              lg += (g8 * textOpacityQ8_ * 340) >> 16;
              lb += (b8 * textOpacityQ8_ * 340) >> 16;
            }
          }
          const int sqIdx = r2 >> 6;
          const int sqFrac = r2 & 63;
          const int rQ4 = int(h_.sqrtLut[sqIdx]) +
                          (((int(h_.sqrtLut[sqIdx + 1]) - int(h_.sqrtLut[sqIdx])) * sqFrac) >> 6);
          if ((rQ4 >> 4) >= bezelInnerR_) {
            const int a = fastAtan512(dx, dy);
            const int rSub = clampInt((rQ4 + int(angRimShiftQ4_[a])) >> 2, 0, kRadSubBins - 1);
            const int rh = int(h_.radHaloSub[rSub]);
            const int rc = int(h_.radCoreSub[rSub]);
            if (rh | rc) {
              lr += ((int(angHaloR_[a]) * rh) >> 8) + ((int(angCoreR_[a]) * rc) >> 8);
              lg += ((int(angHaloG_[a]) * rh) >> 8) + ((int(angCoreG_[a]) * rc) >> 8);
              lb += ((int(angHaloB_[a]) * rh) >> 8) + ((int(angCoreB_[a]) * rc) >> 8);
            }
          }
          if ((lr | lg | lb) == 0) fb[dstIdx] = 0;
          else {
            const int tr = h_.tone[lr >= kToneBins ? (kToneBins - 1) : lr];
            const int tg = h_.tone[lg >= kToneBins ? (kToneBins - 1) : lg];
            const int tb = h_.tone[lb >= kToneBins ? (kToneBins - 1) : lb];
            const int d = kDither[bayerRow | (x & 3)];
            fb[dstIdx] = uint16_t((q565(tr, 31, d) << 11) | (q565(tg, 63, d) << 5) | q565(tb, 31, d));
          }
        }
        continue;
      }

      for (int x = x0; x < x1; ++x, dstIdx += colStep) {
        const int dx = x - kCenter;
        const int r2 = dx * dx + dy2;
        if (r2 >= kRadius * kRadius) {
          fb[dstIdx] = 0;
          continue;
        }

        // Fast integer radius via 1024-entry sqrt LUT (Q4 subpixels, zero float).
        const int sqIdx = r2 >> 6;
        const int sqFrac = r2 & 63;
        const int rQ4 = int(h_.sqrtLut[sqIdx]) + (((int(h_.sqrtLut[sqIdx + 1]) - int(h_.sqrtLut[sqIdx])) * sqFrac) >> 6);
        const int rInt = rQ4 >> 4;

        // HDR linear light accumulators in Q8 (256 = 1.0).
        int lr = 0, lg = 0, lb = 0;

        // --- Layer 1 & 2: Static Background / Text + Radial Refractive Ripple ---
        const int dispQ4 = (rippleActive_ && rInt >= rippleMinR_ && rInt <= rippleMaxR_)
                               ? int(rippleDispQ4_[rInt])
                               : 0;
        if (bgRow && textOpacityQ8_ > 0) {
          if (dispQ4 != 0) {
            // Unit radial vector in Q12 via SRAM invR LUT (no division!).
            const int inv = int(h_.invR[rInt]);
            const int nx = dx * inv;  // Q12
            const int ny = dy * inv;  // Q12
            // Chromatic dispersion: tight, glossy optical prism split (R +18%, B -18%)
            // so white text gets cyan/amber glass edges without detaching channels.
            const int dispR = (dispQ4 * 151) >> 7;  // ~1.18x
            const int dispG = dispQ4;
            const int dispB = (dispQ4 * 105) >> 7;  // ~0.82x

            const int r8 = sampleBgChannelR(bgFb, (x << 4) + ((nx * dispR) >> 12),
                                            (y << 4) + ((ny * dispR) >> 12));
            const int g8 = sampleBgChannelG(bgFb, (x << 4) + ((nx * dispG) >> 12),
                                            (y << 4) + ((ny * dispG) >> 12));
            const int b8 = sampleBgChannelB(bgFb, (x << 4) + ((nx * dispB) >> 12),
                                            (y << 4) + ((ny * dispB) >> 12));
            // Convert sRGB-ish 0..255 into our HDR Q8 space (scaled so white stays crisp).
            lr += (r8 * textOpacityQ8_ * 340) >> 16;
            lg += (g8 * textOpacityQ8_ * 340) >> 16;
            lb += (b8 * textOpacityQ8_ * 340) >> 16;
          } else {
            const uint16_t bg = bgRow[x];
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

        // Compute angle (0..511) lazily ONLY if bezel or ripple caustic needs it.
        int ang = -1;
        auto getAngle = [&]() -> int {
          if (ang < 0) ang = fastAtan512(dx, dy);
          return ang;
        };

        // Add subtle refractive glass crest caustic & prismatic shimmer along the wave.
        if (rippleActive_ && rInt >= rippleMinR_ && rInt <= rippleMaxR_) {
          const int caust = int(rippleCausticQ8_[rInt]);
          const int chroma = int(rippleChromaQ8_[rInt]);
          if (caust > 1 || chroma != 0) {
            const int a = getAngle();
            // Modulate caustic subtly with bezel angular highlight so it looks glassy.
            const int mod = 140 + ((int(angCoreB_[a]) * 116) >> 8);
            const int cVal = (caust * mod) >> 10;
            lr += cVal + (chroma > 0 ? ((chroma * 48) >> 8) : ((-chroma * 16) >> 8));
            lg += cVal + ((std::abs(chroma) * 22) >> 8);
            lb += cVal + (chroma < 0 ? ((-chroma * 68) >> 8) : ((chroma * 18) >> 8));
          }
        }

        // --- Layer 3: Center Liquid-Glass Voice Wave ---
        if (tileHasWave && y >= waveColMinY_[x] && y <= waveColMaxY_[x]) {
          const int env = int(waveEnvQ8_[x]);
          if (env > 0) {
            const int yq4 = y << 4;
            int wr = 0, wg = 0, wb = 0, coreSum = 0;
            for (int i = 0; i < waveStrands_; ++i) {
              const int ad = std::abs(yq4 - int(waveCenterQ4_[i][x]));
              const int zc = (ad * waveInvSigmaQ8_) >> 8;
              if (zc < kGaussBins) {
                const int k = int(h_.gauss[zc]);
                wr += (int(waveColQ8_[i][0]) * k) >> 8;
                wg += (int(waveColQ8_[i][1]) * k) >> 8;
                wb += (int(waveColQ8_[i][2]) * k) >> 8;
                coreSum += k;
              }
              const int zg = (ad * waveInvGlowQ8_) >> 8;
              if (zg < kGaussBins) {
                const int g = int(h_.gauss[zg]);
                wr += (int(waveGlowQ8_[i][0]) * g) >> 8;
                wg += (int(waveGlowQ8_[i][1]) * g) >> 8;
                wb += (int(waveGlowQ8_[i][2]) * g) >> 8;
              }
            }
            // Luminous hot-white core where strands overlap (silky liquid-glass look).
            const int white = coreSum > 180 ? (((coreSum - 180) * int(waveCoreGainQ8_)) >> 8) : 0;
            lr += ((wr + white) * env) >> 8;
            lg += ((wg + white) * env) >> 8;
            lb += ((wb + white) * env) >> 8;
          }
        }

        // --- Layer 4: Chromatic Glass Bezel Ring (0.25 px subpixel radial LUT) ---
        if (bezelActive_ && rInt >= bezelInnerR_) {
          const int a = getAngle();
          const int rSub = clampInt((rQ4 + int(angRimShiftQ4_[a])) >> 2, 0, kRadSubBins - 1);
          const int rh = int(h_.radHaloSub[rSub]);
          const int rc = int(h_.radCoreSub[rSub]);
          if (rh | rc) {
            lr += ((int(angHaloR_[a]) * rh) >> 8) + ((int(angCoreR_[a]) * rc) >> 8);
            lg += ((int(angHaloG_[a]) * rh) >> 8) + ((int(angCoreG_[a]) * rc) >> 8);
            lb += ((int(angHaloB_[a]) * rh) >> 8) + ((int(angCoreB_[a]) * rc) >> 8);
          }
        }

        // --- Layer 5a: Rising Crimson Bottom Glow (Cancel State) ---
        if (tileHasCancelGlow) {
          // Radial warm crimson-orange wash rising from bottom edge (233, 476),
          // tapering smoothly to zero well before y = 210 (zero clipping seam).
          const int cx = x - kCenter;
          const int cy = y - 476;
          const int d2 = cx * cx + cy * cy;
          const int maxR = 115 + ((cancelQ8 * 130) >> 8);  // <= 245 -> 476-245=231 > 210
          if (d2 < maxR * maxR) {
            const int d = isqrtApprox(d2);
            const int z = (d * kGaussStep * 3) / std::max(1, maxR);
            if (z < kGaussBins) {
              // Multiply by smooth quadratic zero-cutoff at d == maxR so it vanishes cleanly.
              const int u = maxR - d;
              const int cut = (u * 256) / std::max(1, maxR);
              const int g = (((int(h_.gauss[z]) * cut) >> 8) * cancelQ8) >> 8;
              lr += (g * 520) >> 8;
              lg += (g * 82) >> 8;
              lb += (g * 38) >> 8;
            }
          }
        }

        // --- Layer 5b: Crisp SDF Antialiased Checkmark (Confirm State) ---
        if (tileHasConfirm && std::abs(x - kCenter) < 104 && std::abs(y - kCenter) < 104) {
          // Two clean segments forming a bold rounded checkmark centered at (233, 233).
          const int px = x - kCenter;
          const int py = y - kCenter;
          const int d1 = distSegQ4(px, py, -32, 2, -8, 26);
          const int d2 = distSegQ4(px, py, -8, 26, 36, -24);
          const int d = std::min(d1, d2);
          // Core stroke radius = 6.5 px (104 in Q4), smooth 1.8 px AA edge.
          const int core = clampInt(((116 - d) * 256) / 28, 0, 256);
          const int zGlow = (std::max(0, d - 88) * kGaussStep) / (22 * 16);
          const int glow = (zGlow < kGaussBins) ? int(h_.gauss[zGlow]) : 0;
          const int cAmt = (core * confirmQ8) >> 8;
          const int gAmt = (glow * confirmQ8) >> 8;
          lr += ((cAmt * 195) + (gAmt * 18)) >> 8;
          lg += ((cAmt * 420) + (gAmt * 210)) >> 8;
          lb += ((cAmt * 290) + (gAmt * 125)) >> 8;
        }

        // --- Layer 5c: Crisp SDF Antialiased Cancel X ---
        if (tileHasCancelX && std::abs(x - kCenter) < 64 && y >= 312 && y < 424) {
          const int px = x - kCenter;
          const int py = y - 368;
          const int d1 = distSegQ4(px, py, -16, -16, 16, 16);
          const int d2 = distSegQ4(px, py, 16, -16, -16, 16);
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

        // --- Layer 5d: Crisp SDF Up Arrow (Cancel Abort Cue) ---
        if (tileHasArrow) {
          const int px = x - kCenter;
          const int py = y - 372;
          const int d1 = distSegQ4(px, py, 0, -14, 0, 14);
          const int d2 = distSegQ4(px, py, -10, -4, 0, -14);
          const int d3 = distSegQ4(px, py, 10, -4, 0, -14);
          const int d = std::min(d1, std::min(d2, d3));
          const int core = clampInt(((60 - d) * 256) / 20, 0, 256);
          const int cAmt = (core * arrowQ8) >> 8;
          lr += (cAmt * 340) >> 8;
          lg += (cAmt * 345) >> 8;
          lb += (cAmt * 360) >> 8;
        }

        // --- Filmic Tone-Map + 4x4 Bayer Dither -> RGB565 ---
        if ((lr | lg | lb) == 0) {
          fb[dstIdx] = 0;
        } else {
          const int tr = h_.tone[lr >= kToneBins ? (kToneBins - 1) : lr];
          const int tg = h_.tone[lg >= kToneBins ? (kToneBins - 1) : lg];
          const int tb = h_.tone[lb >= kToneBins ? (kToneBins - 1) : lb];
          const int d = kDither[bayerRow | (x & 3)];
          fb[dstIdx] = uint16_t((q565(tr, 31, d) << 11) | (q565(tg, 63, d) << 5) | q565(tb, 31, d));
        }
      }
    }
  }

  // Render all dirty spans for this frame and submit them to `submitFn(nativeRect)`.
  template <typename SubmitFn>
  pebble_dirty::FrameStats renderAndFlush(uint16_t *fb, int rot, const uint16_t *bgFb,
                                          pebble_dirty::DirtyTracker &dirty, SubmitFn &&submitFn) const {
    dirty.finalize();
    return dirty.forEachSpan([&](const pebble_dirty::Rect &logicalRect) {
      renderTile(fb, rot, bgFb, logicalRect);
      submitFn(pebble_dirty::toNative(logicalRect, rot));
    });
  }

 private:
  static constexpr int kGaussStep = GlassHot::kGaussStep;
  static constexpr int kGaussBins = GlassHot::kGaussBins;
  static constexpr int kRadSubBins = GlassHot::kRadSubBins;
  static constexpr float kWaveFreq[3] = {3.1415927f * 1.15f, 3.1415927f * 2.35f, 3.1415927f * 5.0f};
  static constexpr int kDither[16] = {8, 136, 40, 168, 200, 72, 232, 104, 56, 184, 24, 152, 248, 120, 216, 88};

  GlassHot &h_;
  float waveEnv_[kSize], waveFan_[kSize];
  float sinU_[3][kSize], cosU_[3][kSize];

  // Per-frame precomputed tables.
  FrameState st_{};
  bool bezelActive_ = false;
  int bezelInnerR_ = kRadius;
  uint16_t angHaloR_[kAngBins], angHaloG_[kAngBins], angHaloB_[kAngBins];
  uint16_t angCoreR_[kAngBins], angCoreG_[kAngBins], angCoreB_[kAngBins];
  int8_t angRimShiftQ4_[kAngBins];

  bool rippleActive_ = false;
  int rippleMinR_ = kRadius, rippleMaxR_ = -1;
  int16_t rippleDispQ4_[kRadBins];
  uint16_t rippleCausticQ8_[kRadBins];
  int16_t rippleChromaQ8_[kRadBins];

  bool waveActive_ = false;
  int waveStrands_ = 5, waveReach_ = 0, waveTop_ = kCenter, waveBottom_ = kCenter;
  int waveInvSigmaQ8_ = 0, waveInvGlowQ8_ = 0;
  uint16_t waveCoreGainQ8_ = 0;
  uint16_t waveColQ8_[pebble_ribbon::kMaxStrands][3];
  uint16_t waveGlowQ8_[pebble_ribbon::kMaxStrands][3];
  uint16_t waveEnvQ8_[kSize];
  int16_t waveCenterQ4_[pebble_ribbon::kMaxStrands][kSize];
  int16_t waveColMinY_[kSize], waveColMaxY_[kSize];

  bool confirmActive_ = false, cancelActive_ = false, cancelArrowActive_ = false;
  uint16_t textOpacityQ8_ = 256;

  static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
  static inline float clamp01(float v) { return clampf(v, 0.0f, 1.0f); }
  static inline float lerp(float a, float b, float k) { return a + (b - a) * k; }
  static inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
  static inline int q565(int v, int levels, int d) { return (v * levels * 257 + d * 256) >> 16; }

  // Division-free octant atan2 returning angle in 0..511 (0 = +X, 128 = +Y).
  inline int fastAtan512(int dx, int dy) const {
    const int ax = dx < 0 ? -dx : dx;
    const int ay = dy < 0 ? -dy : dy;
    const int mx = ax > ay ? ax : ay;
    if (mx == 0) return 0;
    const int mn = ax > ay ? ay : ax;
    const int ratio = int((uint32_t(mn) * h_.invMax[mx < kRadBins ? mx : (kRadBins - 1)]) >> 8);
    const int oct = h_.atanLut[ratio > 255 ? 255 : ratio];  // 0..64
    int a = (ax >= ay) ? oct : (128 - oct);
    if (dx < 0) a = 256 - a;
    if (dy < 0) a = (512 - a) & 511;
    return a & 511;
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

  // Exact fixed-point distance from point (px, py) to segment (ax, ay)-(bx, by),
  // returned in Q4 subpixels (16 = 1.0 px).
  inline int distSegQ4(int px, int py, int ax, int ay, int bx, int by) const {
    const int vx = bx - ax, vy = by - ay;
    const int wx = px - ax, wy = py - ay;
    const int len2 = vx * vx + vy * vy;
    int tQ8 = len2 > 0 ? ((wx * vx + wy * vy) * 256) / len2 : 0;
    tQ8 = clampInt(tQ8, 0, 256);
    const int dxQ4 = (px - ax) * 16 - ((vx * tQ8) >> 4);
    const int dyQ4 = (py - ay) * 16 - ((vy * tQ8) >> 4);
    const int d2Q8 = (dxQ4 * dxQ4 + dyQ4 * dyQ4) >> 4;  // scaled so sqrt gives Q4
    if (d2Q8 < 65536) {
      const int i = d2Q8 >> 6;
      const int f = d2Q8 & 63;
      return (int(h_.sqrtLut[i]) + (((int(h_.sqrtLut[i + 1]) - int(h_.sqrtLut[i])) * f) >> 6)) >> 2;
    }
    return int(std::sqrt(float(dxQ4 * dxQ4 + dyQ4 * dyQ4)));
  }

  // Fast integer bilinear single-channel sampling of logical RGB565 bgFb at Q4 coords.
  static inline int sampleBgChannelR(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int c00 = (r0[0] >> 11), c10 = (r0[1] >> 11);
    const int c01 = (r1[0] >> 11), c11 = (r1[1] >> 11);
    const int top = c00 * (16 - fx) + c10 * fx;
    const int bot = c01 * (16 - fx) + c11 * fx;
    const int v5 = (top * (16 - fy) + bot * fy + 128) >> 8;
    return (v5 * 255 + 15) / 31;
  }

  static inline int sampleBgChannelG(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int c00 = (r0[0] >> 5) & 63, c10 = (r0[1] >> 5) & 63;
    const int c01 = (r1[0] >> 5) & 63, c11 = (r1[1] >> 5) & 63;
    const int top = c00 * (16 - fx) + c10 * fx;
    const int bot = c01 * (16 - fx) + c11 * fx;
    const int v6 = (top * (16 - fy) + bot * fy + 128) >> 8;
    return (v6 * 255 + 31) / 63;
  }

  static inline int sampleBgChannelB(const uint16_t *bg, int xQ4, int yQ4) {
    const int ix = clampInt(xQ4 >> 4, 0, kSize - 2);
    const int iy = clampInt(yQ4 >> 4, 0, kSize - 2);
    const int fx = xQ4 & 15, fy = yQ4 & 15;
    const uint16_t *r0 = bg + iy * kSize + ix;
    const uint16_t *r1 = r0 + kSize;
    const int c00 = r0[0] & 31, c10 = r0[1] & 31;
    const int c01 = r1[0] & 31, c11 = r1[1] & 31;
    const int top = c00 * (16 - fx) + c10 * fx;
    const int bot = c01 * (16 - fx) + c11 * fx;
    const int v5 = (top * (16 - fy) + bot * fy + 128) >> 8;
    return (v5 * 255 + 15) / 31;
  }
};

}  // namespace pebble_glass
