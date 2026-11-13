#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

// One producer and one consumer. Storage stays alive until both have joined.
// Publish bytes only after copying; release slots only after copying them out.
// Monotonic unsigned counters also work across uint32_t wraparound.
// Capacity is chosen at construction (fw 60 / #141: 512 KiB, or 64 KiB if that
// allocation fails) and must be a power of two below 2^31. A bad capacity makes
// the ring permanently empty rather than unsafe.
class PcmRing {
  uint8_t *const storage_;
  const uint32_t Capacity;
  std::atomic<uint32_t> written_{0};
  std::atomic<uint32_t> read_{0};
  std::atomic<bool> finished_{false};

public:
  static constexpr bool validCapacity(uint32_t c) { return c && !(c & (c - 1)) && c < 0x80000000u; }
  PcmRing(uint8_t *storage, uint32_t capacity)
      : storage_(storage), Capacity(validCapacity(capacity) && storage ? capacity : 0) {}
  uint32_t capacity() const { return Capacity; }

  size_t write(const uint8_t *data, size_t len) {
    if (finished_.load(std::memory_order_relaxed) || !Capacity) return 0;
    const uint32_t w = written_.load(std::memory_order_relaxed);
    const uint32_t r = read_.load(std::memory_order_acquire);
    const size_t n = std::min(len, size_t(Capacity - (w - r)));
    if (!n) return 0;
    const size_t offset = w & (Capacity - 1);
    const size_t first = std::min(n, size_t(Capacity - offset));
    std::memcpy(storage_ + offset, data, first);
    std::memcpy(storage_, data + first, n - first);
    written_.store(w + uint32_t(n), std::memory_order_release);
    return n;
  }

  size_t read(uint8_t *data, size_t len) {
    const uint32_t r = read_.load(std::memory_order_relaxed);
    const uint32_t w = written_.load(std::memory_order_acquire);
    const size_t n = Capacity ? std::min(len, size_t(w - r)) : 0;
    if (!n) return 0;
    const size_t offset = r & (Capacity - 1);
    const size_t first = std::min(n, size_t(Capacity - offset));
    std::memcpy(data, storage_ + offset, first);
    std::memcpy(data + first, storage_, n - first);
    read_.store(r + uint32_t(n), std::memory_order_release);
    return n;
  }

  // Exact on the consumer between reads; advisory for other observers.
  size_t available() const {
    const uint32_t r = read_.load(std::memory_order_acquire);
    const uint32_t w = written_.load(std::memory_order_acquire);
    return std::min(size_t(w - r), size_t(Capacity));
  }

  // Third-party display observer: read written FIRST, then consumed. Concurrent
  // consumption may overtake this older write mark: that means zero reserve,
  // never a wrapped value misread as a full queue. Existing SPSC paths unchanged.
  size_t observedAvailable() const {
    const uint32_t w = written_.load(std::memory_order_acquire);
    const uint32_t r = read_.load(std::memory_order_acquire);
    const uint32_t n = w - r;
    return n <= Capacity ? size_t(n) : 0;
  }

  // Producer only, after its final write. Consumer must re-check available
  // AFTER observing finish, rather than trusting an earlier empty read.
  void finish() { finished_.store(true, std::memory_order_release); }
  bool finished() const { return finished_.load(std::memory_order_acquire); }
  bool drained() const { return finished() && available() == 0; }
};
