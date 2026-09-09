#pragma once
#include <cstdint>

namespace pebble_wifi {
// Pure scheduling only: caller owns Wi-Fi, only ticks while awake/off speech.
// -1: no action; -2: pass exhausted (stop reconnecting); >=0: join this index.
class Fallback {
  int count_ = 0, index_ = 0;
  uint32_t began_ = 0;
  bool active_ = false, wasConnected_ = false;
public:
  bool active() const { return active_; }
  void sleep() { active_ = false; wasConnected_ = false; }
  int start(int count, uint32_t now) {
    count_ = count; index_ = 0; began_ = now;
    wasConnected_ = false; active_ = count > 0;
    return active_ ? 0 : -1;
  }
  int tick(bool connected, bool failed, int count, uint32_t now) {
    if (connected) { active_ = false; wasConnected_ = true; return -1; }
    if (wasConnected_) return start(count, now);
    if (!active_) return -1;
    const uint32_t elapsed = now - began_;
    if (elapsed < 5000 && !(failed && elapsed >= 1000)) return -1;
    if (++index_ >= count_) { active_ = false; return -2; }
    began_ = now;
    return index_;
  }
};
}
