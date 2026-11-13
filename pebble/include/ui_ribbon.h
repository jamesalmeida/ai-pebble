#pragma once
// Ribbon orb (fw 59): coloured strands across the middle of the glass, the
// same look and maths as docs/ui-preview/ribbon-model.js and the iOS app's
// RibbonRenderer. Pure code: no tasks, I/O or allocation, so host tests and the
// gallery can run it. The orb task owns one Motion and one Renderer.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pebble_ribbon {

constexpr int kSize = 466, kCenter = 233, kRadius = 233;
constexpr int kMinStrands = 2, kMaxStrands = 6, kSliders = 7;
constexpr size_t kMaxBytes = 2 + kMaxStrands * 3 + kSliders;
constexpr uint8_t kVersion = 1;

// Same field order as the gallery's encode(): wave, speed, stagger, spread,
// thickness, glow, react, each 0..100.
struct Theme {
  uint8_t n = 5;
  uint8_t rgb[kMaxStrands][3] = {
      {0x2f, 0x6b, 0xff}, {0x38, 0xd6, 0xff}, {0xff, 0xf1, 0xb8}, {0xff, 0x9a, 0x2e}, {0xff, 0x3b, 0x4e}, {0, 0, 0}};
  uint8_t wave = 55, speed = 35, stagger = 30, spread = 55, thickness = 25, glow = 55, react = 70;
  bool operator==(const Theme &o) const {
    if (n != o.n || wave != o.wave || speed != o.speed || stagger != o.stagger || spread != o.spread ||
        thickness != o.thickness || glow != o.glow || react != o.react)
      return false;
    return memcmp(rgb, o.rgb, size_t(n) * 3) == 0;
  }
  bool operator!=(const Theme &o) const { return !(*this == o); }
};

// "Prism", the look James picked from the reference video. Default theme.
inline Theme prism() { return Theme(); }

// [u8 version=1][u8 count 2..6][rgb x count][7 sliders 0..100]. Anything else
// is refused whole, so a bad message can never leave a half-applied theme.
inline bool decode(const uint8_t *b, size_t len, Theme &out) {
  if (!b || len < 2 || b[0] != kVersion) return false;
  const int n = b[1];
  if (n < kMinStrands || n > kMaxStrands || len != size_t(2 + n * 3 + kSliders)) return false;
  const uint8_t *s = b + 2 + n * 3;
  for (int i = 0; i < kSliders; ++i) if (s[i] > 100) return false;
  Theme t;
  t.n = uint8_t(n);
  memset(t.rgb, 0, sizeof(t.rgb));
  memcpy(t.rgb, b + 2, size_t(n) * 3);
  t.wave = s[0]; t.speed = s[1]; t.stagger = s[2]; t.spread = s[3];
  t.thickness = s[4]; t.glow = s[5]; t.react = s[6];
  out = t;
  return true;
}

inline size_t encode(const Theme &t, uint8_t *out) {
  out[0] = kVersion;
  out[1] = t.n;
  memcpy(out + 2, t.rgb, size_t(t.n) * 3);
  uint8_t *s = out + 2 + t.n * 3;
  s[0] = t.wave; s[1] = t.speed; s[2] = t.stagger; s[3] = t.spread;
  s[4] = t.thickness; s[5] = t.glow; s[6] = t.react;
  return 2 + t.n * 3 + kSliders;
}

// fw 60 / #142: Talking follows the reply's loudness, like Listening follows the mic.
enum class State { Idle, Listening, Thinking, Talking };

// Eased speed / height / brightness / spread and phases that only move
// forward, so a state change never jumps. Port of Ribbon.advance in the gallery.
struct Motion {
  float speed = 1, amp = 0.55f, bright = 0.82f, spread = 1;
  float phase = 0, ripple = 0, level = 0;
  // Startup (Prism): gap between strands at the centre (1.5 = Idle; 0 = one
  // white line) and how far the line reaches from the centre (>= 1 = rim).
  float fanBase = 1.5f, lineLen = 2.0f;

  static void targets(State s, float &speed, float &amp, float &bright, float &spread) {
    switch (s) {
      case State::Listening: speed = 0.75f; amp = 0.38f; bright = 0.8f; spread = 1.1f; break;
      case State::Thinking: speed = 2.4f; amp = 0.85f; bright = 0.95f; spread = 0.3f; break;
      case State::Talking: speed = 0.9f; amp = 0.42f; bright = 0.86f; spread = 1.1f; break;
      default: speed = 1; amp = 0.55f; bright = 0.82f; spread = 1; break;
    }
  }

  // voice: 0..1 loudness this frame (mic while Listening, reply while Talking).
  void advance(uint32_t elapsedMs, State s, const Theme &t, float voice) {
    const float dt = std::min<uint32_t>(elapsedMs, 100) / 1000.0f;
    float ts, ta, tb, tsp;
    targets(s, ts, ta, tb, tsp);
    const float k = 1 - std::exp(-dt / 0.28f);
    speed += (ts - speed) * k; amp += (ta - amp) * k; bright += (tb - bright) * k; spread += (tsp - spread) * k;
    const bool voiced = s == State::Listening || s == State::Talking;
    const float goal = voiced ? std::max(0.0f, std::min(1.0f, voice)) : 0.0f;
    level += (goal - level) * (1 - std::exp(-dt / (goal > level ? 0.03f : 0.18f)));
    const float w = 0.35f + t.speed / 100.0f * 2.6f;
    phase = std::fmod(phase + w * speed * dt, 6.2831853f * 64);
    ripple = std::fmod(ripple + (2.2f + 2 * level * t.react / 100.0f) * dt * 2.7f, 6.2831853f * 64);
  }
};

// Microphone RMS (0..1 full scale) to a 0..1 level: -60 dBFS silent, -18 full.
inline float levelFromRms(float rms) {
  if (!(rms > 0)) return 0;
  return std::max(0.0f, std::min(1.0f, (20 * std::log10(rms) + 60) / 42));
}

// Hot per-pixel data lives in plain statics (internal RAM on the ESP32-S3):
// the framebuffer streams through the PSRAM cache every frame and would keep
// evicting these if they sat in PSRAM with the rest of the renderer (fw 59
// measured 27 ms -> see AGENTS.md). ~9 KB: gauss + tone tables, one column.
struct Hot {
  static constexpr int kLutStep = 32, kLut = 6 * kLutStep + 2;
  static constexpr int kToneStep = 64, kTone = 8 * kToneStep;
  static constexpr int kRows = kSize + 1;
  float gauss[kLut];
  uint8_t tone[kTone];
  float acc[kRows][4];
};
inline Hot &hot() { static Hot h; return h; }

// fw 59 startup, "Prism" (James picked it in the gallery, ribbon-startup-model.js):
// while setup runs, a white line grows from the centre and gently pulses; once
// setup is done, it splits into the theme's colours and rises into the Idle
// wave over 1.3 s while "Starting up" fades to "Hold to talk" over 0.6 s.
// t = seconds since startup began; handoff = seconds since setup finished
// (negative while still waiting). Ends exactly on the Idle values.
struct PrismPose {
  float amp, bright, spread, speed, fanBase, lineLen, starting, hold;
  bool done;
};
inline float smoothStep(float x) {
  x = std::max(0.0f, std::min(1.0f, x));
  return x * x * (3 - 2 * x);
}
constexpr float kPrismSettle = 1.3f, kPrismCaption = 0.6f;
inline PrismPose prismPose(float t, float handoff) {
  const float q = handoff <= 0 ? 0 : smoothStep(handoff / kPrismSettle);
  const float cap = handoff <= 0 ? 0 : smoothStep(handoff / kPrismCaption);
  const float pulse = 0.5f + 0.5f * std::sin(6.2831853f * t / 1.6f);
  const auto lerp = [](float a, float b, float k) { return a + (b - a) * k; };
  PrismPose p;
  p.amp = lerp(0.04f, 0.55f, q);
  p.bright = lerp(0.5f + 0.15f * pulse, 0.82f, q);
  p.spread = q;
  p.speed = lerp(0.6f, 1.0f, q);
  p.fanBase = 1.5f * q;
  p.lineLen = q >= 1 ? 2.0f : std::max(smoothStep(t / 1.0f), q);
  p.starting = 1 - cap;
  p.hold = cap;
  p.done = handoff >= kPrismSettle;
  return p;
}

// Draws into a native-order RGB565 framebuffer (466x466), honouring the
// canvas rotation (same mapping as Arduino_Canvas / pebble_talking::Patch).
// Writes only rows the ribbon can reach in each column; the caller clears
// the frame first (the orb already fills the canvas every frame).
class Renderer {
 public:
  // Optional cycle counter (firmware passes the CPU's) for per-stage timing.
  uint32_t (*clock)() = nullptr;
  uint32_t cyclesAccum = 0, cyclesPack = 0;
  // Logical rows [top, bottom) written by the last render (even-aligned).
  int top = kCenter, bottom = kCenter;

  // Zero logical rows [top, bottom) of a native framebuffer for this rotation
  // (the previous frame's band), instead of clearing the whole 434 KB canvas.
  static void clearRows(uint16_t *fb, int rot, int top, int bottom) {
    top = std::max(0, top); bottom = std::min(kSize, bottom);
    if (bottom <= top) return;
    rot &= 3;
    if (rot == 0 || rot == 2) {
      const int first = rot == 0 ? top : kSize - bottom;
      memset(fb + first * kSize, 0, sizeof(uint16_t) * size_t(kSize) * size_t(bottom - top));
      return;
    }
    const int first = rot == 1 ? kSize - bottom : top;
    for (int r = 0; r < kSize; ++r) memset(fb + r * kSize + first, 0, sizeof(uint16_t) * size_t(bottom - top));
  }
  Renderer() : h_(hot()) {
    for (int i = 0; i < kLut; ++i) {
      const float z = float(i) / kLutStep;
      h_.gauss[i] = std::exp(-z * z);
    }
    for (int i = 0; i < kTone; ++i) h_.tone[i] = uint8_t(255 * (1 - std::exp(-1.6f * float(i) / kToneStep)) + 0.5f);
    for (int x = 0; x < kSize; ++x) {
      const float u = (x + 0.5f - kCenter) / kRadius;
      env_[x] = 0.4f + 0.6f * std::cos(u * 1.5707963f);
      fan_[x] = std::pow(std::fabs(u), 1.5f);
      const float dx = x + 0.5f - kCenter;
      half_[x] = std::sqrt(std::max(0.0f, float(kRadius * kRadius) - dx * dx));
      // sin(a*u + p) = sin(a*u)cos(p) + cos(a*u)sin(p): no trig per column.
      for (int k = 0; k < 3; ++k) {
        sinU_[k][x] = std::sin(kFreq[k] * u);
        cosU_[k][x] = std::cos(kFreq[k] * u);
      }
    }
  }

  // reveal 0..1 fades the ribbon in after startup. running() lets the
  // caller abandon a frame (state change) between columns.
  bool render(uint16_t *fb, int rot, const Theme &t, const Motion &m, float reveal,
              bool (*running)() = nullptr) {
    const int n = std::max(kMinStrands, std::min<int>(kMaxStrands, t.n));
    const float react = t.react / 100.0f, level = m.level * react;
    const float stagger = t.stagger / 100.0f * 1.2f;
    const float wave = t.wave / 100.0f * 72 * (m.amp + level * 1.3f) * reveal;
    const float spread = t.spread / 100.0f * m.spread * 18;
    const float sigma = 1.6f + t.thickness / 100.0f * 6, glowWidth = sigma * 4.5f;
    const float glow = t.glow / 100.0f * 0.45f;
    const float weight = 0.8f + 0.4f * level;
    const float bright = (m.bright + level * 0.35f) * reveal;
    const float zSigma = kLutStep / sigma, zGlow = kLutStep / glowWidth;
    const float toneScale = bright * kToneStep;
    float col[kMaxStrands][3];
    float sp[kMaxStrands][3], cp[kMaxStrands][3], offset[kMaxStrands];
    for (int i = 0; i < n; ++i) {
      const float fi = float(i);
      for (int c = 0; c < 3; ++c) col[i][c] = t.rgb[i][c] / 255.0f * weight;
      const float p[3] = {m.phase + fi * stagger, -0.63f * m.phase + 0.5f * fi * stagger, m.ripple + 1.7f * fi};
      for (int k = 0; k < 3; ++k) { sp[i][k] = std::sin(p[k]); cp[i][k] = std::cos(p[k]); }
      offset[i] = fi - (n - 1) / 2.0f;
    }

    float centers[kMaxStrands];
    rot &= 3;
    // Core: sharp, full resolution within 2.4 sigma. Glow: wide and smooth, so
    // it is sampled every second row (shared by both) and cut at 2 widths, where
    // it is under 1/255 of the picture. Columns are computed in pairs (the
    // ribbon runs sideways, so neighbours hardly differ); each pixel still gets
    // its own dither. About 5x less work than the per-pixel gallery maths on
    // a 240 MHz chip; scripts/ribbon-parity.mjs checks it still matches.
    const float coreReach = 2.4f * sigma, glowReach = 2.0f * glowWidth;
    const float reach = glow > 0.005f ? std::max(coreReach, glowReach) : coreReach;
    const int rowStep = rot == 0 ? kSize : rot == 1 ? -1 : rot == 2 ? -kSize : 1;
    int written0 = kSize, written1 = 0;
    for (int x = 0; x < kSize; x += 2) {
      if ((x & 31) == 0 && running && !running()) return false;
      const int xc = std::min(x + 1, kSize - 1);  // pair centre
      // Startup line length: columns past it stay dark (soft 0.1 edge), per column.
      const auto lineGain = [&](int px) {
        const float u = std::fabs((px + 0.5f - kCenter) / kRadius);
        return std::max(0.0f, std::min(1.0f, (m.lineLen * 1.05f - u) / 0.1f));
      };
      const float gain0 = lineGain(x), gain1 = lineGain(xc);
      if (gain0 < 0.003f && gain1 < 0.003f) continue;
      // fw 60: the pair shares the mean of its two columns' strand centres
      // (was the right column's). Halves the worst offset on steep parts of
      // the wave, which the voice ripple makes much steeper: at a reply's
      // loudness the old way put 3.5% of lit pixels more than a step off the
      // gallery (scripts/ribbon-parity.mjs "talking"). One more centre per pair.
      const auto centerAt = [&](int col, int i) {
        const float env = env_[col];
        const float s0 = sinU_[0][col] * cp[i][0] + cosU_[0][col] * sp[i][0];
        const float s1 = sinU_[1][col] * cp[i][1] + cosU_[1][col] * sp[i][1];
        const float s2 = sinU_[2][col] * cp[i][2] + cosU_[2][col] * sp[i][2];
        return kCenter + wave * env * (0.72f * s0 + 0.28f * s1) + level * 20 * env * s2 +
               offset[i] * (m.fanBase + spread * fan_[col]);
      };
      float lo = 1e9f, hi = -1e9f;
      for (int i = 0; i < n; ++i) {
        const float c = xc == x ? centerAt(x, i) : 0.5f * (centerAt(x, i) + centerAt(xc, i));
        centers[i] = c;
        lo = std::min(lo, c); hi = std::max(hi, c);
      }
      const float half = std::max(half_[x], half_[xc]);  // union; each column clips below
      const int y0 = std::max(std::max(floorInt(lo - reach), int(kCenter - half) + 1), 0);
      const int y1 = std::min(std::min(floorInt(hi + reach) + 1, int(kCenter + half)), kSize - 1);
      if (y1 < y0) continue;
      const int rows = y1 - y0 + 1;
      float (*acc)[4] = h_.acc;
      const float *gauss = h_.gauss;
      const uint32_t t0 = clock ? clock() : 0;
      memset(acc, 0, sizeof(float) * 4 * size_t(rows + 1));
      for (int i = 0; i < n; ++i) {
        const float c0 = col[i][0], c1 = col[i][1], c2 = col[i][2], center = centers[i] - 0.5f;
        const int a = std::max(y0, floorInt(centers[i] - coreReach));
        const int b = std::min(y1, floorInt(centers[i] + coreReach) + 1);
        for (int y = a; y <= b; ++y) {
          const int z = int(std::fabs(float(y) - center) * zSigma);
          if (z >= kLut) continue;
          const float k = gauss[z];
          float *r = acc[y - y0];
          r[0] += c0 * k; r[1] += c1 * k; r[2] += c2 * k; r[3] += k;
        }
        if (glow <= 0.005f) continue;
        const float g0 = c0 * glow, g1 = c1 * glow, g2 = c2 * glow;
        int ga = std::max(y0, floorInt(centers[i] - glowReach));
        ga -= (ga - y0) & 1;  // pairs start on y0's parity so every row is covered once
        const int gb = std::min(y1, floorInt(centers[i] + glowReach) + 1);
        for (int y = ga; y <= gb; y += 2) {
          const int z = int(std::fabs(float(y) + 0.5f - center) * zGlow);
          if (z >= kLut) continue;
          const float w = gauss[z];
          float *r = acc[y - y0];
          r[0] += g0 * w; r[1] += g1 * w; r[2] += g2 * w;
          r[4] += g0 * w; r[5] += g1 * w; r[6] += g2 * w;  // row y + 1 (acc has a spare row)
        }
      }
      const uint32_t t1 = clock ? clock() : 0;
      // Both columns of the pair share the light; each pixel keeps its own
      // dither and its own circle clip.
      const int x1 = std::min(x + 1, kSize - 1);
      const int top0 = std::max(y0, int(kCenter - half_[x]) + 1), bot0 = std::min(y1, int(kCenter + half_[x]));
      const int top1 = std::max(y0, int(kCenter - half_[x1]) + 1), bot1 = std::min(y1, int(kCenter + half_[x1]));
      const int from = std::min(top0, top1), to = std::max(bot0, bot1);
      written0 = std::min(written0, from); written1 = std::max(written1, to + 1);
      int at0 = index(x, from, rot), at1 = index(x1, from, rot);
      const bool fullGain = gain0 >= 1 && gain1 >= 1;
      for (int y = from; y <= to; ++y, at0 += rowStep, at1 += rowStep) {
        const float *a = acc[y - y0];
        const int row = (y & 3) << 2;
        if (fullGain) {  // the usual case: both columns share the tone maths
          const float white = a[3] > 1 ? (a[3] - 1) * 0.7f : 0;
          const int tr = toneOf((a[0] + white) * toneScale), tg = toneOf((a[1] + white) * toneScale),
                    tb = toneOf((a[2] + white) * toneScale);
          if (y >= top0 && y <= bot0) {
            const int d = kDither[row | (x & 3)];
            fb[at0] = uint16_t((q(tr, 31, d) << 11) | (q(tg, 63, d) << 5) | q(tb, 31, d));
          }
          if (x1 != x && y >= top1 && y <= bot1) {
            const int d = kDither[row | (x1 & 3)];
            fb[at1] = uint16_t((q(tr, 31, d) << 11) | (q(tg, 63, d) << 5) | q(tb, 31, d));
          }
          continue;
        }
        for (int side = 0; side < 2; ++side) {  // startup line ends: own fade each
          const int px = side ? x1 : x;
          if (side && x1 == x) break;
          if (y < (side ? top1 : top0) || y > (side ? bot1 : bot0)) continue;
          const float g = side ? gain1 : gain0, core = a[3] * g;
          const float white = core > 1 ? (core - 1) * 0.7f : 0;
          const int d = kDither[row | (px & 3)];
          fb[side ? at1 : at0] = uint16_t((q(toneOf((a[0] * g + white) * toneScale), 31, d) << 11) |
                                          (q(toneOf((a[1] * g + white) * toneScale), 63, d) << 5) |
                                          q(toneOf((a[2] * g + white) * toneScale), 31, d));
        }
      }
      if (clock) { const uint32_t t2 = clock(); cyclesAccum += t1 - t0; cyclesPack += t2 - t1; }
    }
    // Rows this frame touched, even-aligned for the panel window.
    top = written0 < written1 ? written0 & ~1 : kCenter;
    bottom = written0 < written1 ? std::min(kSize, (written1 + 1) & ~1) : kCenter;
    return !running || running();
  }

  // Logical (x, y) to native framebuffer index for canvas rotation 0..3 CW.
  static inline int index(int x, int y, int rot) {
    switch (rot) {
      case 1: return x * kSize + (kSize - 1 - y);
      case 2: return (kSize - 1 - y) * kSize + (kSize - 1 - x);
      case 3: return (kSize - 1 - x) * kSize + y;
      default: return y * kSize + x;
    }
  }

  // RGB565 with a 4x4 ordered dither so gradients don't band:
  // floor(v * levels / 255 + threshold), threshold = (bayer + 0.5) / 16, in
  // 16-bit fixed point (v * 257 / 65536 = v / 255). Integer only, no table;
  // 255 always maps to full (31 / 63) and nothing overflows.
  static inline int q(int v, int levels, int d) { return (v * levels * 257 + d * 256) >> 16; }
  static uint16_t pack(uint8_t r, uint8_t g, uint8_t b, int bayer) {
    const int d = kDitherOf(bayer);
    return uint16_t((q(r, 31, d) << 11) | (q(g, 63, d) << 5) | q(b, 31, d));
  }

 private:
  static constexpr int kLutStep = Hot::kLutStep, kLut = Hot::kLut;
  static constexpr int kToneStep = Hot::kToneStep, kTone = Hot::kTone;
  // (bayer + 0.5) / 16 of a step in 1/256ths, i.e. (2b + 1) * 8, laid out as
  // the 4x4 Bayer matrix {0,8,2,10, 12,4,14,6, 3,11,1,9, 15,7,13,5}.
  static constexpr int kDitherOf(int bayer) { return (2 * bayer + 1) * 8; }
  static constexpr int kDither[16] = {8, 136, 40, 168, 200, 72, 232, 104, 56, 184, 24, 152, 248, 120, 216, 88};
  static constexpr float kFreq[3] = {3.1415927f * 1.1f, 3.1415927f * 2.3f, 3.1415927f * 5.2f};
  Hot &h_;
  float env_[kSize], fan_[kSize], half_[kSize];
  float sinU_[3][kSize], cosU_[3][kSize];

  static inline int floorInt(float v) { const int i = int(v); return i - (v < float(i)); }
  inline uint8_t toneOf(float scaled) const {
    const int i = int(scaled);
    return i <= 0 ? 0 : i >= kTone ? 255 : h_.tone[i];
  }
};

}  // namespace pebble_ribbon
