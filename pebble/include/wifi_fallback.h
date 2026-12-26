#pragma once
#include <cstdint>

namespace pebble_wifi {
// Pure scheduling only: caller owns Wi-Fi, only ticks while awake/off speech.
// -1: no action; -2: pass exhausted (stop reconnecting); >=0: join this index.
class Fallback {
  static constexpr uint32_t kJoinTimeoutMs = 5000;
  static constexpr uint32_t kEarlyFailMs = 1000;
  // #151: once STA associates with an AP, give DHCP its own grace window
  // before abandoning the candidate (inspired by openai-live-esp32).
  static constexpr uint32_t kDhcpGraceMs = 15000;

  int count_ = 0, index_ = 0;
  uint32_t began_ = 0, associatedAt_ = 0;
  bool active_ = false, wasConnected_ = false, hasAssociated_ = false;
public:
  bool active() const { return active_; }
  void sleep() { active_ = false; wasConnected_ = false; hasAssociated_ = false; }
  int start(int count, uint32_t now) {
    count_ = count; index_ = 0; began_ = now;
    wasConnected_ = false; hasAssociated_ = false;
    active_ = count > 0;
    return active_ ? 0 : -1;
  }
  int tick(bool connected, bool failed, int count, uint32_t now, bool associated = false) {
    if (connected) { active_ = false; wasConnected_ = true; hasAssociated_ = false; return -1; }
    if (wasConnected_) return start(count, now);
    if (!active_) return -1;
    const uint32_t elapsed = now - began_;
    if (failed && elapsed >= kEarlyFailMs) {
      hasAssociated_ = false;
      if (++index_ >= count_) { active_ = false; return -2; }
      began_ = now;
      return index_;
    }
    if (associated) {
      if (!hasAssociated_) { hasAssociated_ = true; associatedAt_ = now; }
      if (uint32_t(now - associatedAt_) < kDhcpGraceMs) return -1;
    } else {
      hasAssociated_ = false;
      if (elapsed < kJoinTimeoutMs) return -1;
    }
    hasAssociated_ = false;
    if (++index_ >= count_) { active_ = false; return -2; }
    began_ = now;
    return index_;
  }
};
}
