// c++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Ipebble/include pebble/tests/ribbon_test.cpp -o /tmp/ribbon-test && /tmp/ribbon-test [out.rgb565]
// Ribbon orb (fw 59): theme bytes, rotation, round-glass bounds, and a frame
// dump that scripts/ribbon-parity.mjs compares with the gallery's renderer.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "ui_ribbon.h"
namespace rb = pebble_ribbon;

static std::vector<uint16_t> frame(const rb::Theme &t, const rb::Motion &m, int rot, rb::Renderer &r) {
  std::vector<uint16_t> fb(466 * 466, 0);
  assert(r.render(fb.data(), rot, t, m, 1.0f));
  return fb;
}

int main(int argc, char **argv) {
  // Golden bytes: the gallery's encode(PRESETS.clip), the iOS app's Prism.
  const uint8_t prism[] = {1, 5, 0x2f, 0x6b, 0xff, 0x38, 0xd6, 0xff, 0xff, 0xf1, 0xb8, 0xff, 0x9a, 0x2e,
                           0xff, 0x3b, 0x4e, 55, 35, 30, 55, 25, 55, 70};
  rb::Theme t;
  assert(rb::decode(prism, sizeof prism, t) && t == rb::prism());
  uint8_t out[rb::kMaxBytes];
  assert(rb::encode(t, out) == sizeof prism && memcmp(out, prism, sizeof prism) == 0);
  // Refusals leave the theme untouched.
  rb::Theme keep = t;
  uint8_t bad[sizeof prism];
  memcpy(bad, prism, sizeof bad); bad[0] = 2; assert(!rb::decode(bad, sizeof bad, keep));
  memcpy(bad, prism, sizeof bad); bad[1] = 1; assert(!rb::decode(bad, sizeof bad, keep));
  memcpy(bad, prism, sizeof bad); bad[1] = 7; assert(!rb::decode(bad, sizeof bad, keep));
  memcpy(bad, prism, sizeof bad); bad[sizeof bad - 1] = 101; assert(!rb::decode(bad, sizeof bad, keep));
  assert(!rb::decode(prism, sizeof prism - 1, keep) && !rb::decode(nullptr, 0, keep));
  assert(keep == rb::prism());
  const uint8_t two[] = {1, 2, 255, 0, 0, 0, 0, 255, 0, 100, 0, 100, 0, 100, 0};
  assert(rb::decode(two, sizeof two, keep) && keep.n == 2 && keep.rgb[1][2] == 255 && keep.speed == 100);

  auto renderer = std::make_unique<rb::Renderer>();
  // Every state, extreme sliders: nothing lit outside the round glass.
  rb::Theme wild = t; wild.wave = wild.spread = wild.glow = wild.thickness = wild.react = 100; wild.n = 6;
  for (rb::State s : {rb::State::Idle, rb::State::Listening, rb::State::Thinking}) {
    rb::Motion m;
    for (int i = 0; i < 90; ++i) m.advance(33, s, wild, 1.0f);
    auto fb = frame(wild, m, 0, *renderer);
    int lit = 0;
    for (int y = 0; y < 466; ++y) for (int x = 0; x < 466; ++x) {
      if (!fb[y * 466 + x]) continue;
      ++lit;
      const float dx = x + 0.5f - 233, dy = y + 0.5f - 233;
      assert(dx * dx + dy * dy <= 234.0f * 234.0f);
    }
    assert(lit > 10000);
  }
  // Rotation: each rotation is the rot-0 image turned clockwise.
  rb::Motion m;
  for (int i = 0; i < 40; ++i) m.advance(33, rb::State::Idle, t, 0);
  const auto r0 = frame(t, m, 0, *renderer);
  for (int rot = 1; rot < 4; ++rot) {
    const auto rr = frame(t, m, rot, *renderer);
    for (int y = 0; y < 466; y += 3) for (int x = 0; x < 466; x += 3)
      assert(rr[rb::Renderer::index(x, y, rot)] == r0[y * 466 + x]);
  }
  // Partial frames: every lit pixel is inside the reported rows, and clearing
  // the previous band then drawing equals a full clear then draw.
  for (int rot = 0; rot < 4; ++rot) {
    rb::Motion mm;
    std::vector<uint16_t> partial(466 * 466, 0);
    int prevTop = 233, prevBottom = 233;
    for (int i = 0; i < 25; ++i) {
      mm.advance(70, i < 12 ? rb::State::Listening : rb::State::Thinking, wild, (i % 3) / 2.0f);
      rb::Renderer::clearRows(partial.data(), rot, prevTop, prevBottom);
      assert(renderer->render(partial.data(), rot, wild, mm, 1.0f));
      prevTop = renderer->top; prevBottom = renderer->bottom;
      assert(prevTop % 2 == 0 && prevBottom % 2 == 0);
      const auto full = frame(wild, mm, rot, *renderer);
      assert(full == partial);
      for (int y = 0; y < 466; ++y) for (int x = 0; x < 466; ++x)
        if (full[rb::Renderer::index(x, y, rot)]) assert(y >= prevTop && y < prevBottom);
    }
  }
  // Voice only matters while listening; a state change eases, never jumps.
  rb::Motion quiet, loud;
  for (int i = 0; i < 30; ++i) { quiet.advance(33, rb::State::Thinking, t, 0); loud.advance(33, rb::State::Thinking, t, 1); }
  assert(quiet.level == 0 && loud.level == 0);
  for (int i = 0; i < 10; ++i) loud.advance(33, rb::State::Listening, t, 1);
  assert(loud.level > 0.8f);
  rb::Motion ease;
  ease.advance(33, rb::State::Thinking, t, 0);
  assert(ease.speed > 1 && ease.speed < 1.3f);
  assert(rb::levelFromRms(0) == 0 && rb::levelFromRms(1) == 1);
  // Dither table is the Bayer matrix, and never overflows a channel.
  const int bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  for (int i = 0; i < 16; ++i) assert(rb::Renderer::pack(0, 0, 0, bayer[i]) == 0);
  for (int b = 0; b < 16; ++b) assert(rb::Renderer::pack(255, 255, 255, b) == 0xffff && rb::Renderer::pack(0, 0, 0, b) == 0);

  // Prism startup: a white line (all strands on one row) that grows from the
  // centre, then splits; ends exactly on the Idle values.
  {
    const rb::PrismPose waiting = rb::prismPose(0.5f, -1);
    assert(waiting.fanBase == 0 && waiting.spread == 0 && waiting.hold == 0 && waiting.starting == 1);
    assert(waiting.lineLen > 0.4f && waiting.lineLen < 0.6f && !waiting.done);
    const rb::PrismPose end = rb::prismPose(9, rb::kPrismSettle);
    assert(end.done && end.amp == 0.55f && end.fanBase == 1.5f && end.spread == 1 && end.hold == 1);
    assert(std::fabs(end.bright - 0.82f) < 1e-6f && end.lineLen >= 1);
    rb::Motion pm; pm.fanBase = 0; pm.spread = 0; pm.amp = 0.04f; pm.lineLen = 0.3f;
    auto fb = frame(t, pm, 0, *renderer);
    for (int y = 0; y < 466; ++y) for (int x = 0; x < 466; ++x)
      if (fb[y * 466 + x]) assert(std::fabs((x + 0.5f - 233) / 233) <= 0.3f * 1.05f + 0.01f);
  }

  {
    // fw 60 / #142: Talking eases to the gallery's targets and follows the voice
    // like Listening; Thinking and Idle ignore it.
    rb::Motion m;
    for (int i = 0; i < 200; ++i) m.advance(40, rb::State::Talking, t, 0.8f);
    assert(std::fabs(m.speed - 0.9f) < 1e-3f && std::fabs(m.amp - 0.42f) < 1e-3f);
    assert(std::fabs(m.bright - 0.86f) < 1e-3f && std::fabs(m.spread - 1.1f) < 1e-3f);
    assert(std::fabs(m.level - 0.8f) < 1e-3f);
    for (int i = 0; i < 200; ++i) m.advance(40, rb::State::Thinking, t, 0.8f);
    assert(m.level < 1e-3f);
  }

  if (argc > 1) {
    // Parity frame: Prism, Idle motion settled, phase 1.234, ripple 0, no voice.
    rb::Motion p; p.phase = 1.234f; p.ripple = 0;
    auto fb = frame(t, p, 0, *renderer);
    FILE *f = fopen(argv[1], "wb");
    fwrite(fb.data(), 2, fb.size(), f);
    // Prism startup frames: still waiting at 0.5 s, and 0.6 s into the split.
    for (float handoff : {-1.0f, 0.6f}) {
      const float tt = handoff < 0 ? 0.5f : 3.0f + handoff;
      const rb::PrismPose pose = rb::prismPose(tt, handoff);
      rb::Motion q; q.phase = 1.234f; q.ripple = 0;
      q.amp = pose.amp; q.bright = pose.bright; q.spread = pose.spread; q.speed = pose.speed;
      q.fanBase = pose.fanBase; q.lineLen = pose.lineLen;
      auto pf = frame(t, q, 0, *renderer);
      fwrite(pf.data(), 2, pf.size(), f);
    }
    // fw 60: Talking at a reply's loudness (ripple 0.7), so the voiced shape is checked too.
    rb::Motion k; k.phase = 1.234f; k.ripple = 0.7f; k.level = 0.85f;
    k.speed = 0.9f; k.amp = 0.42f; k.bright = 0.86f; k.spread = 1.1f;
    auto kf = frame(t, k, 0, *renderer);
    fwrite(kf.data(), 2, kf.size(), f);
    fclose(f);
  }
  puts("ribbon test passed");
  return 0;
}
