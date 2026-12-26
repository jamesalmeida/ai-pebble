// Tests the real UtterTls control flow against a host-only network boundary.
// Does not exercise real DNS, TCP, mbedTLS, GPIO, or audio hardware.
#include "utter_tls.h"
#include <cassert>
#include <iostream>

static void reset() {
  fakeNow = 0;
  fakeSteps = 0;
  fakeResult = MBEDTLS_ERR_SSL_WANT_READ;
  fakeVerifyFlags = 0;
  fakeConnectOk = true;
  fakeCancelOnConnect = nullptr;
  fakeCancelOnStep = nullptr;
}

int main() {
  std::atomic<bool> cancel{true};
  UtterTls tls;
  assert(!tls.connectCancelable("example.invalid", 443, cancel));
  assert(tls.connects == 0); // never start a canceled attempt

  reset(); cancel = false;
  fakeCancelOnConnect = &cancel;
  assert(!tls.connectCancelable("example.invalid", 443, cancel));
  assert(fakeSteps == 0 && tls.stops == 1); // cancel during DNS/TCP setup

  for (int result : {MBEDTLS_ERR_SSL_WANT_READ, MBEDTLS_ERR_SSL_WANT_WRITE, 0}) {
    reset(); cancel = false;
    fakeResult = result;
    fakeCancelOnStep = &cancel;
    assert(!tls.connectCancelable("example.invalid", 443, cancel));
    assert(fakeSteps == 1 && fakeNow <= 2); // cancel even on successful final step
  }

  reset(); cancel = false;
  assert(!tls.connectCancelable("example.invalid", 443, cancel));
  assert(fakeNow == 8000); // idle handshake has a finite budget

  reset(); cancel = false;
  fakeResult = -77;
  assert(!tls.connectCancelable("example.invalid", 443, cancel));
  assert(fakeSteps == 1); // fatal TLS failure must not retry inside handshake

  reset(); fakeResult = 0; fakeVerifyFlags = 1;
  assert(!tls.connectCancelable("example.invalid", 443, cancel));

  reset(); fakeConnectOk = false;
  assert(!tls.connectCancelable("example.invalid", 443, cancel));
  assert(fakeSteps == 0);

  reset(); fakeResult = 0;
  assert(tls.connectCancelable("example.invalid", 443, cancel));
  assert(!tls.plaintext()); // only successful TLS permits caller to send HTTP
  fakeWarmHealthy = true;
  assert(tls.isWarmHealthy());
  fakeWarmHealthy = false;
  assert(!tls.isWarmHealthy());
  fakeWarmHealthy = true;
  tls.setIoTimeout(400);
  assert(tls.streamTimeout == 400 && tls.connectionTimeout == 400);
  assert(tls.socketTimeout() == 400); // hidden TLS write timeout also updated
  std::cout << "TLS control flow: cancel, timeout, failures, retry, and I/O budgets passed\n";
}
