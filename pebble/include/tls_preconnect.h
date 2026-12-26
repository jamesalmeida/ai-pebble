#pragma once
#include <cstdint>

namespace pebble_tls {

// Single-owner TLS preconnect state machine (#104 hold-to-talk, #148 optional
// idle preconnect). Inspired by openai-live-esp32's preconnect.hpp.
//
// Idle servers can drop an open TLS socket around ~15 s after handshake, so
// connections are retired at kMaxAgeMs (10 s) before a POST can race a peer
// FIN. All timestamps use 32-bit millis() wraparound-safe subtraction.
struct PreconnectPolicy {
  enum class State : uint8_t { Empty = 0, Connecting = 1, Ready = 2 };

  static constexpr uint32_t kMaxAgeMs = 10000;
  static constexpr uint32_t kRetryBackoffMs = 5000;

  State state = State::Empty;
  uint32_t networkGen = 0;
  uint32_t startedAt = 0;
  uint32_t readyAt = 0;
  uint32_t retryAt = 0;
  bool retryArmed = false;

  void clear() {
    state = State::Empty;
  }

  void onNetworkChange(uint32_t newGen) {
    if (newGen != networkGen) {
      networkGen = newGen;
      state = State::Empty;
      retryArmed = false;
    }
  }

  // Returns true if an existing Ready connection should be discarded (expired,
  // wrong network, Wi-Fi down, or socket unhealthy).
  bool shouldDropReady(uint32_t now, bool wifiReady, uint32_t currentGen,
                       bool socketHealthy) const {
    if (state != State::Ready) return false;
    if (!wifiReady || currentGen != networkGen || !socketHealthy) return true;
    return uint32_t(now - readyAt) >= kMaxAgeMs;
  }

  // True if idle maintenance should start a fresh background handshake now.
  bool shouldStartIdle(uint32_t now, bool wifiReady, uint32_t currentGen,
                       bool idleAllowed) {
    onNetworkChange(currentGen);
    if (!idleAllowed || !wifiReady) {
      retryArmed = false;
      return false;
    }
    if (state != State::Empty) return false;
    if (retryArmed && int32_t(now - retryAt) < 0) return false;
    retryArmed = false;
    return true;
  }

  // True if hold-to-talk should start a background handshake now (ignores idle
  // retry backoff because the user explicitly pressed BOOT).
  bool shouldStartOnHold(bool wifiReady, uint32_t currentGen) {
    onNetworkChange(currentGen);
    if (!wifiReady) return false;
    return state == State::Empty;
  }

  void onConnectStarted(uint32_t now, uint32_t currentGen) {
    networkGen = currentGen;
    startedAt = now;
    state = State::Connecting;
  }

  void onConnectSucceeded(uint32_t now, uint32_t currentGen) {
    if (currentGen != networkGen) {
      state = State::Empty;
      return;
    }
    readyAt = now;
    state = State::Ready;
    retryArmed = false;
  }

  void onConnectFailed(uint32_t now) {
    state = State::Empty;
    retryAt = now + kRetryBackoffMs;
    retryArmed = true;
  }

  // Validate and consume a Ready connection right before sending POST /v1/utter.
  bool takeIfUsable(uint32_t now, bool wifiReady, uint32_t currentGen,
                    bool socketHealthy) {
    if (state != State::Ready) return false;
    const bool ok = !shouldDropReady(now, wifiReady, currentGen, socketHealthy);
    state = State::Empty;
    return ok;
  }

  uint32_t ageMs(uint32_t now) const {
    return state == State::Ready ? uint32_t(now - readyAt) : 0;
  }
};

}  // namespace pebble_tls
