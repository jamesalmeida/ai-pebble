// Actual upload loop, fake nonblocking TLS boundary. No radio/timing claims.
#include "utter_tls.h"
#include <cassert>
#include <iostream>
#include <vector>
#include <limits>

int main() {
  std::atomic<bool> cancel{false};
  UtterTls tls;
  std::vector<uint8_t> data(9001), accepted;
  for (size_t i = 0; i < data.size(); ++i) data[i] = i % 251;
  int calls = 0;
  fakeWrite = [&](const uint8_t *, size_t) { ++calls; return 1; };
  assert(!tls.writeCancelable(data.data(), data.size(), cancel));
  assert(calls == 0); // no disconnected/plaintext send
  tls.setPlainStart();
  tls.connect("example.invalid", 443);
  assert(!tls.writeCancelable(data.data(), data.size(), cancel));
  assert(calls == 0);
  fakeResult = 0;
  assert(tls.connectCancelable("example.invalid", 443, cancel));
  tls.setIoTimeout(400);

  // Exact byte integrity with partial writes and alternating WANTs. Assert
  // identical arguments on retry, including waits beyond the old 400 ms cap.
  const uint8_t *pending = nullptr;
  size_t pendingLen = 0;
  uint32_t readyAt = 0;
  fakeWrite = [&](const uint8_t *p, size_t n) {
    ++calls;
    assert(n > 0 && n <= 1024);
    if (!pending) { pending = p; pendingLen = n; readyAt = fakeNow + 600; }
    assert(p == pending && n == pendingLen);
    if (fakeNow < readyAt) return calls % 2 ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_SSL_WANT_WRITE;
    const size_t count = n > 137 ? 137 : n;
    accepted.insert(accepted.end(), p, p + count);
    pending = nullptr;
    return static_cast<int>(count);
  };
  assert(tls.writeCancelable(data.data(), data.size(), cancel));
  assert(accepted == data); // never duplicate acknowledged bytes
  assert(tls.socketTimeout() == 400); // receive settings untouched

  // Healthy upload adds no waits and preserves existing maximum chunk size.
  const uint32_t started = fakeNow;
  fakeWrite = [](const uint8_t *, size_t n) { assert(n <= 1024); return static_cast<int>(n); };
  assert(tls.writeCancelable(data.data(), data.size(), cancel));
  assert(fakeNow == started);

  for (int result : {0, MBEDTLS_ERR_SSL_WANT_READ, MBEDTLS_ERR_SSL_WANT_WRITE}) {
    fakeNow = std::numeric_limits<uint32_t>::max() - 100; // wraps during stall
    const uint32_t at = fakeNow;
    fakeWrite = [result](const uint8_t *, size_t) { return result; };
    assert(!tls.writeCancelable(data.data(), data.size(), cancel));
    assert(static_cast<uint32_t>(fakeNow - at) == 2000);
    assert(tls.error() == MBEDTLS_ERR_SSL_TIMEOUT);
  }

  // Cancel before a write, during WANT waits, and on the final accepted write.
  cancel = true; calls = 0;
  fakeWrite = [&](const uint8_t *, size_t) { ++calls; return 1; };
  assert(!tls.writeCancelable(data.data(), data.size(), cancel));
  assert(calls == 0);
  for (int result : {MBEDTLS_ERR_SSL_WANT_READ, MBEDTLS_ERR_SSL_WANT_WRITE, 1}) {
    cancel = false; calls = 0; fakeNow = 0;
    fakeWrite = [&](const uint8_t *, size_t) { ++calls; cancel = true; return result; };
    assert(!tls.writeCancelable(data.data(), 1, cancel));
    assert(calls == 1 && fakeNow <= 2);
  }
  cancel = false; calls = 0;
  fakeWrite = [&](const uint8_t *, size_t) { ++calls; return -77; };
  const int connects = tls.connects;
  assert(!tls.writeCancelable(data.data(), data.size(), cancel));
  assert(calls == 1 && tls.error() == -77 && tls.connects == connects);
  assert(tls.writeCancelable(data.data(), 0, cancel)); // empty input emits no record
  assert(calls == 1);
  std::cout << "Upload: partial-byte integrity, WANT retries, stall recovery/timeout, wrap, cancel, fatal error passed\n";
}
