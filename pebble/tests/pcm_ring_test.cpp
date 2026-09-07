// Host: g++ -std=c++17 -O1 -g -pthread -fsanitize=address,undefined
//       -Ipebble/include pebble/tests/pcm_ring_test.cpp -o /tmp/pcm-ring-test
#include "pcm_ring.h"
#include <array>
#include <cassert>
#include <iostream>
#include <thread>
#include <vector>

static void wrapAndBackpressure() {
  uint8_t storage[8], out[12] = {};
  const uint8_t a[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  PcmRing<8> q(storage);
  assert(q.read(out, sizeof(out)) == 0);
  assert(q.observedAvailable() == 0);
  assert(!q.drained()); // temporary starvation is not END
  assert(q.write(a, sizeof(a)) == 8);
  assert(q.observedAvailable() == 8);
  assert(q.write(a + 8, 4) == 0); // full: do not overwrite unread samples
  assert(q.read(out, 6) == 6);
  assert(q.observedAvailable() == 2);
  assert(q.write(a + 8, 4) == 4); // wraps the allocation boundary
  q.finish();
  assert(q.finished() && !q.drained());
  assert(q.write(a, 1) == 0); // producer cannot append after END
  assert(q.read(out + 6, 6) == 6);
  for (size_t i = 0; i < sizeof(out); ++i) assert(out[i] == i);
  assert(q.drained());
}

static void shortAndEmptyEnd() {
  uint8_t storage[4096], out[4096];
  PcmRing<4096> empty(storage);
  empty.finish();
  assert(empty.drained());
  PcmRing<4096> shortReply(storage);
  uint8_t pcm[128] = {42};
  assert(shortReply.write(pcm, sizeof(pcm)) == sizeof(pcm));
  assert(shortReply.available() < 3200); // below the startup watermark
  shortReply.finish();
  assert(shortReply.finished() && !shortReply.drained());
  assert(shortReply.read(out, sizeof(out)) == sizeof(pcm));
  assert(out[0] == 42 && shortReply.drained());
}

static void concurrentStream() {
  constexpr size_t total = 8 * 1024 * 1024 + 126;
  std::vector<uint8_t> storage(65536), input(total), output(total);
  for (size_t i = 0; i < total; i++) input[i] = uint8_t((i * 37) ^ (i >> 11));
  PcmRing<65536> q(storage.data());
  size_t heard = 0;
  std::thread producer([&] {
    size_t sent = 0;
    while (sent < total) {
      const size_t packet = 2 * (1 + ((sent / 2) % 2048));
      sent += q.write(input.data() + sent, std::min(packet, total - sent));
      if ((sent & 8191) < 128) std::this_thread::yield();
    }
    q.finish();
  });
  std::thread consumer([&] {
    uint8_t chunk[512];
    while (!q.drained()) {
      const size_t n = q.read(chunk, sizeof(chunk));
      assert(heard + n <= total);
      std::memcpy(output.data() + heard, chunk, n);
      heard += n;
      if ((heard & 4095) < 512) std::this_thread::yield();
    }
  });
  std::atomic<bool> stopObserver{false};
  std::thread observer([&] {
    while (!stopObserver.load()) assert(q.observedAvailable() <= 65536);
  });
  producer.join();
  consumer.join();
  stopObserver=true;
  observer.join();
  assert(q.observedAvailable() == 0);
  assert(heard == total);
  assert(output == input); // no dropped, duplicated, reordered, or stale PCM
}

int main() {
  wrapAndBackpressure();
  shortAndEmptyEnd();
  concurrentStream();
  std::cout << "PCM ring: backpressure, wrap, END, and concurrent byte integrity passed\n";
}
