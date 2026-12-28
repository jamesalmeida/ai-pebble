#pragma once
// 2D even-aligned dirty-tile scheduler and CO5300 partial-update panel
// simulator. Pure C++17 (no Arduino/IDF deps) so host tests, the simulator,
// and ESP32-S3 firmware share the exact same partial-redraw math.
//
// CO5300 requires even-aligned CASET (x, w) and PASET (y, h). With kTile = 16
// and kSize = 466, every tile edge (0, 16, ..., 448, 466) is even in both
// logical and rotated native coordinates across all 4 rotations (0..3).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace pebble_dirty {

constexpr int kSize = 466;
constexpr int kCenter = 233;
constexpr int kRadius = 233;
constexpr int kTile = 16;
constexpr int kGrid = (kSize + kTile - 1) / kTile;  // 30

struct Rect {
  int x, y, w, h;
};

struct FrameStats {
  int dirtyTiles = 0;
  int circleTiles = 0;
  int spans = 0;
  int dirtyPixels = 0;
  uint32_t bytes = 0;
  float dirtyPct = 0.0f;       // % of circular screen pixels
  float estQspiMs40 = 0.0f;    // estimated wire + command time at 40 MHz QSPI
  float estQspiMs80 = 0.0f;    // estimated wire + command time at 80 MHz QSPI
};

// Map logical rect (x, y, w, h) to CO5300 native panel rect for rotation 0..3 CW.
// Matches Arduino_Canvas / pebble_talking::Patch.
inline Rect toNative(const Rect &r, int rot) {
  rot &= 3;
  switch (rot) {
    case 1: return {kSize - r.y - r.h, r.x, r.h, r.w};
    case 2: return {kSize - r.x - r.w, kSize - r.y - r.h, r.w, r.h};
    case 3: return {r.y, kSize - r.x - r.w, r.h, r.w};
    default: return r;
  }
}

inline int tileStart(int t) { return t * kTile; }
inline int tileEnd(int t) { return std::min((t + 1) * kTile, kSize); }

// Compact 120-byte bitmask for the 30x30 tile grid.
struct TileMask {
  uint32_t rows[kGrid] = {};

  void clear() { std::memset(rows, 0, sizeof(rows)); }
  bool empty() const {
    for (int y = 0; y < kGrid; ++y) if (rows[y]) return false;
    return true;
  }
  bool get(int tx, int ty) const { return (rows[ty] >> tx) & 1u; }
  void set(int tx, int ty) { rows[ty] |= (1u << tx); }
  void merge(const TileMask &o) {
    for (int y = 0; y < kGrid; ++y) rows[y] |= o.rows[y];
  }
  void intersect(const TileMask &o) {
    for (int y = 0; y < kGrid; ++y) rows[y] &= o.rows[y];
  }
};

// Precomputed per-tile radial distance bounds for instant circular/annulus culling.
class GridGeometry {
 public:
  TileMask circleMask;
  int circleTileCount = 0;
  int circlePixelCount = 0;

  GridGeometry() {
    circleMask.clear();
    for (int ty = 0; ty < kGrid; ++ty) {
      const int y0 = tileStart(ty), y1 = tileEnd(ty) - 1;
      for (int tx = 0; tx < kGrid; ++tx) {
        const int x0 = tileStart(tx), x1 = tileEnd(tx) - 1;
        // Nearest and farthest pixel centers from (233.0, 233.0).
        const float cx = clampf(float(kCenter), x0 + 0.5f, x1 + 0.5f) - kCenter;
        const float cy = clampf(float(kCenter), y0 + 0.5f, y1 + 0.5f) - kCenter;
        const float fx = std::max(std::fabs(x0 + 0.5f - kCenter), std::fabs(x1 + 0.5f - kCenter));
        const float fy = std::max(std::fabs(y0 + 0.5f - kCenter), std::fabs(y1 + 0.5f - kCenter));
        const float rMin = std::sqrt(cx * cx + cy * cy);
        const float rMax = std::sqrt(fx * fx + fy * fy);
        minR_[ty][tx] = uint16_t(std::floor(rMin));
        maxR_[ty][tx] = uint16_t(std::ceil(rMax));
        // Allow 1 px margin so antialiased bezel rim at r=233 is never clipped.
        if (rMin <= float(kRadius + 1)) {
          circleMask.set(tx, ty);
          ++circleTileCount;
          circlePixelCount += (tileEnd(tx) - x0) * (tileEnd(ty) - y0);
        }
      }
    }
  }

  uint16_t minR(int tx, int ty) const { return minR_[ty][tx]; }
  uint16_t maxR(int tx, int ty) const { return maxR_[ty][tx]; }

 private:
  uint16_t minR_[kGrid][kGrid] = {};
  uint16_t maxR_[kGrid][kGrid] = {};
  static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
};

inline const GridGeometry &gridGeometry() {
  static const GridGeometry g;
  return g;
}

// Tracks dynamic (animated) and one-shot dirty regions across frames.
// Dynamic marks automatically dirty the same tiles on the next frame too so
// moving ripples/waves leave zero trails when they move on.
class DirtyTracker {
 public:
  void reset() {
    prevDynamic_.clear();
    currDynamic_.clear();
    currOnce_.clear();
    flushMask_.clear();
    invalidateAll_ = true;
  }

  void beginFrame() {
    currDynamic_.clear();
    currOnce_.clear();
    if (invalidateAll_) {
      currOnce_ = gridGeometry().circleMask;
      invalidateAll_ = false;
    }
  }

  // Mark an animated region (will also be restored on the next frame).
  void markDynamicRect(int x0, int y0, int x1, int y1) {
    markRectInto(currDynamic_, x0, y0, x1, y1);
  }
  void markDynamicAnnulus(int rLo, int rHi) {
    markAnnulusInto(currDynamic_, rLo, rHi);
  }
  void markDynamicCircle(int rMax) {
    markAnnulusInto(currDynamic_, 0, rMax);
  }

  // Mark a one-shot change (e.g., new static text drawn into background).
  void markOnceRect(int x0, int y0, int x1, int y1) {
    markRectInto(currOnce_, x0, y0, x1, y1);
  }
  void markOnceFull() {
    currOnce_.merge(gridGeometry().circleMask);
  }

  // Finalize the frame's flush set = currDynamic | prevDynamic | currOnce,
  // clipped strictly to tiles intersecting the circular panel.
  void finalize() {
    flushMask_ = currDynamic_;
    flushMask_.merge(prevDynamic_);
    flushMask_.merge(currOnce_);
    flushMask_.intersect(gridGeometry().circleMask);
    prevDynamic_ = currDynamic_;
  }

  const TileMask &flushMask() const { return flushMask_; }

  // Emit merged spans oriented along the native panel scanline axis (`rot`):
  //   - rot 0 / 2: merge horizontally along tile rows (x), then vertically (y)
  //   - rot 1 / 3: merge vertically along tile columns (y), then horizontally (x)
  // On rot 1 / 3 this turns narrow 8x466 native vertical strips into wide
  // native horizontal bands (e.g. 16x120), slashing outer-loop & wave-column
  // setup overhead by ~15-20x!
  template <typename Fn>
  FrameStats forEachSpan(Fn &&fn, int maxSpanPixels = 4096, int rot = 0) const {
    FrameStats s;
    s.circleTiles = gridGeometry().circleTileCount;

    if ((rot & 1) != 0) {
      // Build column bitmasks (30 uint32_t, bit ty = tile (tx, ty) dirty) and
      // greedily merge identical vertical runs across adjacent columns into
      // wide 2D rectangles (cuts ~80 small spans down to ~28 large DMA bursts!).
      uint32_t cols[kGrid] = {};
      for (int ty = 0; ty < kGrid; ++ty) {
        uint32_t rowBits = flushMask_.rows[ty];
        while (rowBits) {
          const int tx = __builtin_ctz(rowBits);
          cols[tx] |= (1u << ty);
          rowBits &= rowBits - 1u;
        }
      }

      auto emitColChunked = [&](int rx, int ry, int rw, int rh, int tilesInSpan) {
        if (rw * rh <= maxSpanPixels) {
          fn(Rect{rx, ry, rw, rh});
          s.spans += 1;
          s.dirtyTiles += tilesInSpan;
          s.dirtyPixels += rw * rh;
          return;
        }
        const int stepW = std::max(2, (maxSpanPixels / rh) & ~1);
        for (int x = rx; x < rx + rw; x += stepW) {
          const int w = std::min(stepW, rx + rw - x);
          fn(Rect{x, ry, w, rh});
          s.spans += 1;
          s.dirtyPixels += w * rh;
        }
        s.dirtyTiles += tilesInSpan;
      };

      for (int tx = 0; tx < kGrid; ++tx) {
        while (cols[tx]) {
          const int ty0 = __builtin_ctz(cols[tx]);
          int ty1 = ty0 + 1;
          while (ty1 < kGrid && ((cols[tx] >> ty1) & 1u)) ++ty1;
          const uint32_t runMask = ((ty1 - ty0) >= 32) ? ~0u : (((1u << (ty1 - ty0)) - 1u) << ty0);
          const int y0 = tileStart(ty0), y1 = tileEnd(ty1 - 1);
          const int h = y1 - y0;
          const int x0 = tileStart(tx);
          int txEnd = tx + 1;
          while (txEnd < kGrid && (cols[txEnd] & runMask) == runMask) {
            const int nextW = tileEnd(txEnd) - x0;
            if (nextW * h > maxSpanPixels) break;
            ++txEnd;
          }
          for (int cx = tx; cx < txEnd; ++cx) cols[cx] &= ~runMask;
          const int x1 = tileEnd(txEnd - 1);
          emitColChunked(x0, y0, x1 - x0, h, (ty1 - ty0) * (txEnd - tx));
        }
      }
    } else {
      // Row-major greedy 2D rectangle merger for rot 0 / 2.
      uint32_t rows[kGrid];
      std::memcpy(rows, flushMask_.rows, sizeof(rows));

      auto emitChunked = [&](int rx, int ry, int rw, int rh, int tilesInSpan) {
        if (rw * rh <= maxSpanPixels) {
          fn(Rect{rx, ry, rw, rh});
          s.spans += 1;
          s.dirtyTiles += tilesInSpan;
          s.dirtyPixels += rw * rh;
          return;
        }
        const int stepH = std::max(2, (maxSpanPixels / rw) & ~1);
        for (int y = ry; y < ry + rh; y += stepH) {
          const int h = std::min(stepH, ry + rh - y);
          fn(Rect{rx, y, rw, h});
          s.spans += 1;
          s.dirtyPixels += rw * h;
        }
        s.dirtyTiles += tilesInSpan;
      };

      for (int ty = 0; ty < kGrid; ++ty) {
        while (rows[ty]) {
          const int tx0 = __builtin_ctz(rows[ty]);
          int tx1 = tx0 + 1;
          while (tx1 < kGrid && ((rows[ty] >> tx1) & 1u)) ++tx1;
          const uint32_t runMask = ((tx1 - tx0) >= 32) ? ~0u : (((1u << (tx1 - tx0)) - 1u) << tx0);
          const int x0 = tileStart(tx0), x1 = tileEnd(tx1 - 1);
          const int w = x1 - x0;
          const int y0 = tileStart(ty);
          int tyEnd = ty + 1;
          while (tyEnd < kGrid && (rows[tyEnd] & runMask) == runMask) {
            const int nextH = tileEnd(tyEnd) - y0;
            if (w * nextH > maxSpanPixels) break;
            ++tyEnd;
          }
          for (int cy = ty; cy < tyEnd; ++cy) rows[cy] &= ~runMask;
          const int y1 = tileEnd(tyEnd - 1);
          emitChunked(x0, y0, w, y1 - y0, (tx1 - tx0) * (tyEnd - ty));
        }
      }
    }

    s.bytes = uint32_t(s.dirtyPixels) * 2u;
    const float circleArea = 3.14159265f * float(kRadius) * float(kRadius);
    s.dirtyPct = 100.0f * float(s.dirtyPixels) / circleArea;
    // QSPI 4-lane wire rate: 40 MHz = 20 MB/s, 80 MHz = 40 MB/s.
    // Add ~12 us per CASET/PASET/RAMWR span setup overhead.
    const float cmdMs = float(s.spans) * 0.012f;
    s.estQspiMs40 = float(s.bytes) / 20000.0f + cmdMs;
    s.estQspiMs80 = float(s.bytes) / 40000.0f + cmdMs;
    return s;
  }

 private:
  TileMask prevDynamic_, currDynamic_, currOnce_, flushMask_;
  bool invalidateAll_ = true;

  static void markRectInto(TileMask &m, int x0, int y0, int x1, int y1) {
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(kSize, x1);
    y1 = std::min(kSize, y1);
    if (x1 <= x0 || y1 <= y0) return;
    const int tx0 = x0 / kTile, tx1 = (x1 - 1) / kTile;
    const int ty0 = y0 / kTile, ty1 = (y1 - 1) / kTile;
    const uint32_t rowMask = ((tx1 - tx0 + 1) >= 32) ? ~0u : (((1u << (tx1 - tx0 + 1)) - 1u) << tx0);
    for (int ty = ty0; ty <= ty1; ++ty) m.rows[ty] |= rowMask;
  }

  static void markAnnulusInto(TileMask &m, int rLo, int rHi) {
    rLo = std::max(0, rLo);
    rHi = std::min(kRadius + 2, rHi);
    if (rHi < rLo) return;
    const auto &g = gridGeometry();
    for (int ty = 0; ty < kGrid; ++ty) {
      const uint32_t cm = g.circleMask.rows[ty];
      if (!cm) continue;
      uint32_t bits = 0;
      for (int tx = 0; tx < kGrid; ++tx) {
        if (!((cm >> tx) & 1u)) continue;
        if (g.maxR(tx, ty) >= uint16_t(rLo) && g.minR(tx, ty) <= uint16_t(rHi)) {
          bits |= (1u << tx);
        }
      }
      m.rows[ty] |= bits;
    }
  }
};

// Host CO5300 panel GRAM simulator: ONLY pixels inside submitted even-aligned
// CASET/PASET rects are written into gram[], proving partial updates never
// leave stale pixels or violate CO5300 alignment constraints.
class PanelSim {
 public:
  uint16_t gram[kSize * kSize] = {};

  void clear(uint16_t c = 0) {
    for (int i = 0; i < kSize * kSize; ++i) gram[i] = c;
  }

  // Copy native-panel rect `nr` from native-oriented framebuffer `fb` into GRAM.
  // Returns false on any CO5300 alignment or bounds violation.
  bool submitNativeRect(const Rect &nr, const uint16_t *fb) {
    if (nr.x < 0 || nr.y < 0 || nr.w <= 0 || nr.h <= 0) return false;
    if (nr.x + nr.w > kSize || nr.y + nr.h > kSize) return false;
    if ((nr.x & 1) || (nr.y & 1) || (nr.w & 1) || (nr.h & 1)) return false;
    for (int y = nr.y; y < nr.y + nr.h; ++y) {
      std::memcpy(gram + y * kSize + nr.x, fb + y * kSize + nr.x, size_t(nr.w) * sizeof(uint16_t));
    }
    return true;
  }

  // Copy native-panel rect `nr` from a compact big-endian RGB565 DMA tile
  // buffer (nw * nh pixels in native scanline order) into GRAM (host-endian).
  bool submitNativeTileBE(const Rect &nr, const uint16_t *tileBE) {
    if (nr.x < 0 || nr.y < 0 || nr.w <= 0 || nr.h <= 0) return false;
    if (nr.x + nr.w > kSize || nr.y + nr.h > kSize) return false;
    if ((nr.x & 1) || (nr.y & 1) || (nr.w & 1) || (nr.h & 1)) return false;
    const uint16_t *src = tileBE;
    for (int y = nr.y; y < nr.y + nr.h; ++y) {
      uint16_t *dst = gram + y * kSize + nr.x;
      for (int x = 0; x < nr.w; ++x) {
        const uint16_t v = *src++;
        dst[x] = uint16_t((v >> 8) | (v << 8));
      }
    }
    return true;
  }

  // Count pixels inside the circular display that differ from reference `ref`.
  int mismatchCount(const uint16_t *ref, int rot = 0) const {
    (void)rot;
    int bad = 0;
    for (int y = 0; y < kSize; ++y) {
      const float dy = y + 0.5f - kCenter;
      const float dy2 = dy * dy;
      for (int x = 0; x < kSize; ++x) {
        const float dx = x + 0.5f - kCenter;
        if (dx * dx + dy2 > float(kRadius * kRadius)) continue;
        if (gram[y * kSize + x] != ref[y * kSize + x]) ++bad;
      }
    }
    return bad;
  }
};

}  // namespace pebble_dirty
