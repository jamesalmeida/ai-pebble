// Host CO5300 partial-update simulator & verification harness for ui_glass.h.
// Compile: c++ -std=c++17 -O2 -Wall -Wextra -Werror -Ipebble/include pebble/tests/glass_sim.cpp -o /tmp/glass-sim
// Usage:
//   /tmp/glass-sim --test                      (verify bit-exact partial updates across rot 0..3)
//   /tmp/glass-sim --stream-rgb <fps> <rot>    (write raw 960x480 RGB24 frames to stdout: clean + dirty-tile heatmap)
//   /tmp/glass-sim --contact <out.ppm>         (write 4x2 contact sheet of key states)
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "ui_dirty.h"
#include "ui_glass.h"

namespace gd = pebble_dirty;
namespace gl = pebble_glass;

static inline float smoothstep(float a, float b, float x) {
  float t = (x - a) / (b - a);
  t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
  return t * t * (3.0f - 2.0f * t);
}

static inline float easeOutCubic(float t) {
  t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
  float u = 1.0f - t;
  return 1.0f - u * u * u;
}

// Convert native RGB565 pixel at logical (x, y) from native framebuffer `fb` to RGB888.
static inline void unpackNative(const uint16_t *fb, int rot, int x, int y, uint8_t &r, uint8_t &g, uint8_t &b) {
  const uint16_t c = fb[pebble_ribbon::Renderer::index(x, y, rot & 3)];
  r = uint8_t(((c >> 11) * 255 + 15) / 31);
  g = uint8_t((((c >> 5) & 63) * 255 + 31) / 63);
  b = uint8_t(((c & 31) * 255 + 15) / 31);
}

// Scripted 14.5-second showcase mirroring every moment in the reference video:
//   0.0 - 1.5s: Listening voice wave (silky Prism wave pulsing in glowing bezel)
//   1.5 - 4.8s: Refractive ripple reveal + progressive text ("Let's move the review to Thursday, and bring the new prototype.")
//   4.8 - 6.8s: Mid-text liquid-glass refractive shockwave sweeping over text -> rim surge!
//   6.8 - 8.4s: Emerald Confirm (glowing green bezel + crisp SDF checkmark)
//   8.4 - 9.8s: Calm Idle bezel -> second Listening wave
//   9.8 - 11.4s: Second Reply ("Actually, make it Friday morning") with ripple reveal
//  11.4 - 13.4s: Cancel hold gesture (rising crimson bottom glow + dimmed text + X) -> abort arrow
//  13.4 - 14.5s: Confirm emerald check -> calm idle
struct Timeline {
  int lastWordStage = -1;

  void updateBg(float t, uint16_t *bgFb, gd::DirtyTracker &dirty, gl::GlassRenderer &renderer) {
    int stage = 0;
    const char *text = nullptr;
    if (t >= 1.50f && t < 6.90f) {
      if (t < 1.85f) { stage = 1; text = "Let's"; }
      else if (t < 2.25f) { stage = 2; text = "Let's move the"; }
      else if (t < 2.75f) { stage = 3; text = "Let's move the review"; }
      else if (t < 3.30f) { stage = 4; text = "Let's move the review to Thursday, and"; }
      else if (t < 3.85f) { stage = 5; text = "Let's move the review to Thursday, and bring the new"; }
      else { stage = 6; text = "Let's move the review to Thursday, and bring the new prototype."; }
    } else if (t >= 9.95f && t < 13.45f) {
      if (t < 10.30f) { stage = 11; text = "Actually,"; }
      else if (t < 10.70f) { stage = 12; text = "Actually, make it"; }
      else { stage = 13; text = "Actually, make it Friday morning"; }
    }

    if (stage != lastWordStage) {
      std::memset(bgFb, 0, sizeof(uint16_t) * gl::kSize * gl::kSize);
      if (text) {
        gl::drawCenteredBlock4(bgFb, text, gl::fontBody, 286, 228);
      }
      renderer.rebuildBgMask(bgFb);
      dirty.markOnceRect(48, 56, gl::kSize - 48, gl::kSize - 56);
      lastWordStage = stage;
    }
  }

  gl::FrameState stateAt(float t) const {
    gl::FrameState st;
    st.timeSec = t;
    st.theme = pebble_ribbon::prism();
    st.bezelAlpha = 1.0f;
    st.bezelIntensity = 1.0f;
    st.bezelSpeed = 1.0f;
    st.bezelWidth = 1.0f;
    st.textOpacity = 0.0f;

    // 0.0 - 1.5s: Listening voice wave
    if (t < 1.50f) {
      st.mode = gl::Mode::Listening;
      const float envIn = smoothstep(0.0f, 0.25f, t);
      const float envOut = 1.0f - smoothstep(1.18f, 1.50f, t);
      st.waveAlpha = envIn * envOut;
      st.voiceLevel = 0.25f + 0.65f * std::pow(0.5f + 0.5f * std::sin(t * 5.8f - 0.8f), 1.4f);
      st.wavePhase = t * 2.4f;
      st.waveRipple = t * 7.5f;
      st.bezelIntensity = 0.92f + 0.25f * st.voiceLevel;
      st.bezelWidth = 0.95f + 0.15f * st.voiceLevel;
    }
    // 1.5 - 6.9s: Reply text + mid-text refractive glass ripple at 4.85s
    else if (t < 6.90f) {
      st.mode = gl::Mode::Reply;
      st.textOpacity = smoothstep(1.50f, 1.75f, t) * (1.0f - smoothstep(6.72f, 6.90f, t));
      st.bezelIntensity = 1.05f;
      st.bezelWidth = 1.05f;
      // Subtle opening ripple at 1.42..2.05s
      if (t >= 1.45f && t < 2.10f) {
        const float u = (t - 1.45f) / 0.65f;
        st.rippleActive = true;
        st.rippleRadius = easeOutCubic(u) * 246.0f;
        st.rippleWidth = 34.0f;
        st.rippleStrength = 18.0f * (1.0f - 0.45f * u);
        st.rippleCaustic = 0.85f * (1.0f - 0.5f * u);
      }
      // Hero refractive shockwave across the full paragraph at 4.85..5.65s!
      if (t >= 4.85f && t < 5.70f) {
        const float u = (t - 4.85f) / 0.85f;
        st.rippleActive = true;
        st.rippleRadius = easeOutCubic(u) * 248.0f;
        st.rippleWidth = 36.0f;
        st.rippleStrength = 17.0f * (1.0f - 0.25f * u);
        st.rippleCaustic = 1.15f * (1.0f - 0.35f * u);
      }
    }
    // 6.9 - 8.4s: Emerald Confirm
    else if (t < 8.40f) {
      st.mode = gl::Mode::Confirm;
      const float in = smoothstep(6.90f, 7.18f, t);
      const float out = 1.0f - smoothstep(8.05f, 8.38f, t);
      st.confirmMix = in * out;
      st.bezelIntensity = 0.85f + 0.45f * st.confirmMix;
      st.bezelWidth = 0.90f + 0.30f * st.confirmMix;
    }
    // 8.4 - 9.95s: Brief calm bezel -> second Listening wave
    else if (t < 9.95f) {
      st.mode = gl::Mode::Listening;
      const float wIn = smoothstep(8.75f, 9.05f, t);
      const float wOut = 1.0f - smoothstep(9.65f, 9.95f, t);
      st.waveAlpha = wIn * wOut;
      st.voiceLevel = 0.35f + 0.62f * std::pow(0.5f + 0.5f * std::sin((t - 8.75f) * 6.5f), 1.2f);
      st.wavePhase = t * 2.6f;
      st.waveRipple = t * 8.2f;
      st.bezelIntensity = 0.72f + 0.42f * st.waveAlpha;
      st.bezelWidth = 0.72f + 0.35f * st.waveAlpha;
    }
    // 9.95 - 13.45s: Second Reply + Cancel hold gesture (11.35 - 12.95s) + abort arrow + confirm ripple
    else if (t < 13.45f) {
      st.mode = gl::Mode::Reply;
      st.textOpacity = smoothstep(9.95f, 10.18f, t) * (1.0f - smoothstep(13.28f, 13.45f, t));
      if (t >= 9.90f && t < 10.55f) {
        const float u = (t - 9.90f) / 0.65f;
        st.rippleActive = true;
        st.rippleRadius = easeOutCubic(u) * 246.0f;
        st.rippleWidth = 36.0f;
        st.rippleStrength = 22.0f * (1.0f - 0.4f * u);
        st.rippleCaustic = 1.0f * (1.0f - 0.45f * u);
      }
      if (t >= 11.35f && t < 12.75f) {
        st.mode = gl::Mode::Cancel;
        st.cancelMix = smoothstep(11.35f, 11.75f, t) * (1.0f - smoothstep(12.40f, 12.75f, t));
      }
      if (t >= 12.55f && t < 13.05f) {
        st.cancelArrowMix = smoothstep(12.55f, 12.72f, t) * (1.0f - smoothstep(12.90f, 13.05f, t));
      }
      if (t >= 12.90f && t < 13.45f) {
        const float u = (t - 12.90f) / 0.55f;
        st.rippleActive = true;
        st.rippleRadius = easeOutCubic(u) * 246.0f;
        st.rippleWidth = 36.0f;
        st.rippleStrength = 24.0f * (1.0f - 0.35f * u);
        st.rippleCaustic = 1.1f * (1.0f - 0.4f * u);
      }
    }
    // 13.45 - 14.5s: Final emerald confirm
    else {
      st.mode = gl::Mode::Confirm;
      st.confirmMix = smoothstep(13.45f, 13.70f, t) * (1.0f - smoothstep(14.20f, 14.50f, t));
      st.bezelIntensity = 0.85f + 0.45f * st.confirmMix;
    }

    return st;
  }
};

// Render a 960x480 side-by-side RGB24 frame: left = clean glass display, right = dirty-tile overlay.
static void composePreviewFrame(std::vector<uint8_t> &rgb, const uint16_t *gram, int rot,
                                const gd::TileMask &dirtyMask) {
  constexpr int W = 960, H = 480;
  rgb.assign(W * H * 3, 10);
  const int offY = (H - gl::kSize) / 2;  // 7
  const int leftX = 7;
  const int rightX = 487;

  for (int y = 0; y < gl::kSize; ++y) {
    const float dy = y + 0.5f - gl::kCenter;
    const float dy2 = dy * dy;
    const int ty = y / gd::kTile;
    for (int x = 0; x < gl::kSize; ++x) {
      const float dx = x + 0.5f - gl::kCenter;
      const float r2 = dx * dx + dy2;
      // Subtle metallic puck bezel outside r=233..238.
      if (r2 > float(gl::kRadius * gl::kRadius)) {
        if (r2 <= 238.0f * 238.0f) {
          const uint8_t rim = uint8_t(56 + int(18.0f * (1.0f - (dy + 238.0f) / 476.0f)));
          for (int ox : {leftX, rightX}) {
            const size_t p = (size_t(y + offY) * W + size_t(x + ox)) * 3;
            rgb[p] = rim; rgb[p + 1] = rim; rgb[p + 2] = uint8_t(rim + 4);
          }
        }
        continue;
      }
      uint8_t r, g, b;
      unpackNative(gram, rot, x, y, r, g, b);
      // Left panel: exact simulated CO5300 OLED output.
      {
        const size_t p = (size_t(y + offY) * W + size_t(x + leftX)) * 3;
        rgb[p] = r; rgb[p + 1] = g; rgb[p + 2] = b;
      }
      // Right panel: same output + translucent cyan/orange dirty-tile overlay.
      {
        const int tx = x / gd::kTile;
        const bool dirty = dirtyMask.get(tx, ty);
        const bool edge = dirty && ((x % gd::kTile) == 0 || (y % gd::kTile) == 0);
        uint8_t rr = r, gg = g, bb = b;
        if (edge) {
          rr = uint8_t(std::min(255, int(r) / 2 + 125));
          gg = uint8_t(std::min(255, int(g) / 2 + 55));
          bb = uint8_t(std::min(255, int(b) / 2 + 15));
        } else if (dirty) {
          rr = uint8_t(std::min(255, int(r) + 26));
          gg = uint8_t(std::min(255, int(g) + 8));
          bb = uint8_t(std::min(255, int(b) + 4));
        }
        const size_t p = (size_t(y + offY) * W + size_t(x + rightX)) * 3;
        rgb[p] = rr; rgb[p + 1] = gg; rgb[p + 2] = bb;
      }
    }
  }
}

static int runVerifyTests() {
  auto renderer = std::make_unique<gl::GlassRenderer>();
  std::vector<uint16_t> bgFb(gl::kSize * gl::kSize, 0);
  std::vector<uint16_t> tileBE(8192, 0);
  std::vector<uint16_t> fullFb(gl::kSize * gl::kSize, 0);

  for (int rot = 0; rot < 4; ++rot) {
    gd::DirtyTracker dirty;
    dirty.reset();
    gd::PanelSim sim;
    sim.clear(0);
    Timeline tl;

    double sumPct = 0, maxPct = 0;
    double sumMs40 = 0, maxMs40 = 0;
    double sumMs80 = 0, maxMs80 = 0;
    double replyBezelPctSum = 0;
    int replyBezelFrames = 0;
    double ripplePctSum = 0;
    int rippleFrames = 0;

    constexpr int kFps = 30;
    constexpr int kTotalFrames = 14 * kFps + 15;
    const auto t0 = std::chrono::steady_clock::now();

    for (int f = 0; f < kTotalFrames; ++f) {
      const float t = float(f) / float(kFps);
      dirty.beginFrame();
      tl.updateBg(t, bgFb.data(), dirty, *renderer);
      const gl::FrameState st = tl.stateAt(t);
      renderer->prepareFrame(st, dirty);
      dirty.finalize();

      const gd::FrameStats stats = dirty.forEachSpan([&](const gd::Rect &lr) {
        assert(lr.w * lr.h <= 4096);
        renderer->renderNativeTileBE(tileBE.data(), rot, bgFb.data(), lr);
        const bool ok = sim.submitNativeTileBE(gd::toNative(lr, rot), tileBE.data());
        assert(ok && "CO5300 alignment/bounds violation!");
      }, 4096, rot);

      // Verify bit-for-bit against full-frame render on every 5th frame (and all of rot 1).
      if (rot == 1 || (f % 5) == 0) {
        renderer->renderTile(fullFb.data(), rot, bgFb.data(), {0, 0, gl::kSize, gl::kSize});
        const int mismatches = sim.mismatchCount(fullFb.data(), rot);
        if (mismatches != 0) {
          std::fprintf(stderr, "FAIL rot=%d frame=%d t=%.2f mismatches=%d\n", rot, f, t, mismatches);
          return 1;
        }
      }

      if (f > 0) {
        sumPct += stats.dirtyPct;
        maxPct = std::max(maxPct, double(stats.dirtyPct));
        sumMs40 += stats.estQspiMs40;
        maxMs40 = std::max(maxMs40, double(stats.estQspiMs40));
        sumMs80 += stats.estQspiMs80;
        maxMs80 = std::max(maxMs80, double(stats.estQspiMs80));
        if (t >= 4.0f && t < 4.80f) {
          replyBezelPctSum += stats.dirtyPct;
          ++replyBezelFrames;
        }
        if (t >= 4.90f && t < 5.65f) {
          ripplePctSum += stats.dirtyPct;
          ++rippleFrames;
        }
      }
    }

    const double wallMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const int n = kTotalFrames - 1;
    std::printf(
        "rot=%d PASS (0 pixel mismatches) | host %.2f ms/frame | avg dirty %.1f%% (max %.1f%%) | "
        "bezel-only %.1f%% | ripple %.1f%% | QSPI40 avg %.1fms (max %.1fms) | QSPI80 avg %.1fms (max %.1fms)\n",
        rot, wallMs / kTotalFrames, sumPct / n, maxPct,
        replyBezelFrames ? replyBezelPctSum / replyBezelFrames : 0.0,
        rippleFrames ? ripplePctSum / rippleFrames : 0.0,
        sumMs40 / n, maxMs40, sumMs80 / n, maxMs80);
  }
  return 0;
}

static int runContactSheet(const char *outPath) {
  auto renderer = std::make_unique<gl::GlassRenderer>();
  std::vector<uint16_t> bgFb(gl::kSize * gl::kSize, 0);
  std::vector<uint16_t> tileBE(8192, 0);
  gd::DirtyTracker dirty;
  gd::PanelSim sim;
  Timeline tl;

  const float times[8] = {0.62f, 2.40f, 4.30f, 4.96f, 5.10f, 7.55f, 10.12f, 12.05f};
  constexpr int cols = 4, rows = 2;
  constexpr int cell = 480;
  constexpr int W = cols * cell, H = rows * cell;
  std::vector<uint8_t> img(W * H * 3, 12);

  for (int idx = 0; idx < 8; ++idx) {
    dirty.reset();
    sim.clear(0);
    tl.lastWordStage = -1;
    dirty.beginFrame();
    tl.updateBg(times[idx], bgFb.data(), dirty, *renderer);
    renderer->prepareFrame(tl.stateAt(times[idx]), dirty);
    dirty.finalize();
    dirty.forEachSpan([&](const gd::Rect &lr) {
      renderer->renderNativeTileBE(tileBE.data(), 0, bgFb.data(), lr);
      sim.submitNativeTileBE(gd::toNative(lr, 0), tileBE.data());
    }, 8192);

    const int ox = (idx % cols) * cell + 7;
    const int oy = (idx / cols) * cell + 7;
    for (int y = 0; y < gl::kSize; ++y) {
      const float dy = y + 0.5f - gl::kCenter;
      for (int x = 0; x < gl::kSize; ++x) {
        const float dx = x + 0.5f - gl::kCenter;
        const float r2 = dx * dx + dy * dy;
        if (r2 > float(gl::kRadius * gl::kRadius)) {
          if (r2 <= 238.0f * 238.0f) {
            const uint8_t rim = 62;
            const size_t p = (size_t(oy + y) * W + size_t(ox + x)) * 3;
            img[p] = rim; img[p + 1] = rim; img[p + 2] = uint8_t(rim + 4);
          }
          continue;
        }
        uint8_t r, g, b;
        unpackNative(sim.gram, 0, x, y, r, g, b);
        const size_t p = (size_t(oy + y) * W + size_t(ox + x)) * 3;
        img[p] = r; img[p + 1] = g; img[p + 2] = b;
      }
    }
  }

  FILE *f = std::fopen(outPath, "wb");
  if (!f) return 1;
  std::fprintf(f, "P6\n%d %d\n255\n", W, H);
  std::fwrite(img.data(), 1, img.size(), f);
  std::fclose(f);
  return 0;
}

static int runStreamRgb(int fps, int rot) {
  auto renderer = std::make_unique<gl::GlassRenderer>();
  std::vector<uint16_t> bgFb(gl::kSize * gl::kSize, 0);
  std::vector<uint16_t> tileBE(8192, 0);
  gd::DirtyTracker dirty;
  dirty.reset();
  gd::PanelSim sim;
  sim.clear(0);
  Timeline tl;
  std::vector<uint8_t> rgb;

  const int totalFrames = int(14.5f * float(fps));
  for (int i = 0; i < totalFrames; ++i) {
    const float t = float(i) / float(fps);
    dirty.beginFrame();
    tl.updateBg(t, bgFb.data(), dirty, *renderer);
    renderer->prepareFrame(tl.stateAt(t), dirty);
    dirty.finalize();
    dirty.forEachSpan([&](const gd::Rect &lr) {
      renderer->renderNativeTileBE(tileBE.data(), rot, bgFb.data(), lr);
      const bool ok = sim.submitNativeTileBE(gd::toNative(lr, rot), tileBE.data());
      assert(ok);
    }, 8192);
    composePreviewFrame(rgb, sim.gram, rot, dirty.flushMask());
    std::fwrite(rgb.data(), 1, rgb.size(), stdout);
  }
  return 0;
}

int main(int argc, char **argv) {
  if (argc >= 2 && std::string(argv[1]) == "--test") {
    return runVerifyTests();
  }
  if (argc >= 3 && std::string(argv[1]) == "--contact") {
    return runContactSheet(argv[2]);
  }
  if (argc >= 2 && std::string(argv[1]) == "--stream-rgb") {
    const int fps = argc >= 3 ? std::stoi(argv[2]) : 60;
    const int rot = argc >= 4 ? std::stoi(argv[3]) : 1;
    return runStreamRgb(fps, rot);
  }
  std::fprintf(stderr, "Usage: glass_sim --test | --contact <out.ppm> | --stream-rgb <fps> <rot>\n");
  return 2;
}
