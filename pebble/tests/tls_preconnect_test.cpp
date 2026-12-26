#include "tls_preconnect.h"

#include <cassert>
#include <cstdio>
#include <limits>

using pebble_tls::PreconnectPolicy;

int main() {
  PreconnectPolicy p;
  assert(p.state == PreconnectPolicy::State::Empty);

  // Idle disabled never starts.
  assert(!p.shouldStartIdle(1000, true, 1, false));
  // Wi-Fi offline never starts (idle or hold).
  assert(!p.shouldStartIdle(1000, false, 1, true));
  assert(!p.shouldStartOnHold(false, 1));

  // Hold starts even when idle is disabled.
  assert(p.shouldStartOnHold(true, 1));
  p.onConnectStarted(1000, 1);
  assert(p.state == PreconnectPolicy::State::Connecting);
  assert(!p.shouldStartOnHold(true, 1));
  p.onConnectSucceeded(1750, 1);
  assert(p.state == PreconnectPolicy::State::Ready);
  assert(p.ageMs(2000) == 250);

  // Usable right up to 9999 ms, stale at exactly 10000 ms.
  assert(!p.shouldDropReady(1750 + PreconnectPolicy::kMaxAgeMs - 1, true, 1, true));
  assert(p.shouldDropReady(1750 + PreconnectPolicy::kMaxAgeMs, true, 1, true));
  assert(p.shouldDropReady(2000, true, 1, false));  // unhealthy socket
  assert(p.shouldDropReady(2000, false, 1, true));  // Wi-Fi dropped
  assert(p.shouldDropReady(2000, true, 2, true));   // network generation changed

  // Consuming a usable connection returns true and clears state.
  assert(p.takeIfUsable(4000, true, 1, true));
  assert(p.state == PreconnectPolicy::State::Empty);
  assert(!p.takeIfUsable(4001, true, 1, true));

  // Consuming an expired connection returns false and clears state.
  p.onConnectStarted(5000, 1);
  p.onConnectSucceeded(5600, 1);
  assert(!p.takeIfUsable(5600 + PreconnectPolicy::kMaxAgeMs, true, 1, true));
  assert(p.state == PreconnectPolicy::State::Empty);

  // Idle failure backs off for 5 s, but hold-to-talk bypasses idle backoff.
  assert(p.shouldStartIdle(20000, true, 1, true));
  p.onConnectStarted(20000, 1);
  p.onConnectFailed(21000);
  assert(p.state == PreconnectPolicy::State::Empty);
  assert(!p.shouldStartIdle(25999, true, 1, true));
  assert(p.shouldStartOnHold(true, 1));
  assert(p.shouldStartIdle(26000, true, 1, true));

  // Network generation change cancels backoff and rejects in-flight connect from old gen.
  p.onConnectStarted(30000, 1);
  p.onNetworkChange(2);
  p.onConnectSucceeded(30500, 1);
  assert(p.state == PreconnectPolicy::State::Empty);
  assert(p.shouldStartIdle(30501, true, 2, true));

  // Wraparound safety across uint32_t::max().
  const uint32_t nearMax = std::numeric_limits<uint32_t>::max() - 100;
  p.onConnectStarted(nearMax, 2);
  p.onConnectSucceeded(nearMax + 50, 2);
  assert(!p.shouldDropReady(static_cast<uint32_t>(nearMax + 50 + 9999), true, 2, true));
  assert(p.shouldDropReady(static_cast<uint32_t>(nearMax + 50 + 10000), true, 2, true));
  assert(p.takeIfUsable(static_cast<uint32_t>(nearMax + 50 + 500), true, 2, true));

  puts("TLS preconnect policy: idle/hold triggers, 10 s expiry, backoff, gen change, wrap passed");
}
