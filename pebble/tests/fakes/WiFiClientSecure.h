#pragma once
// Host-only boundary stub; never included by PlatformIO firmware builds.
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <functional>

constexpr int MBEDTLS_ERR_SSL_WANT_READ = -1;
constexpr int MBEDTLS_ERR_SSL_WANT_WRITE = -2;
constexpr int MBEDTLS_ERR_SSL_TIMEOUT = -3;
struct FakeSsl {};
struct FakeContext {
  FakeSsl ssl_ctx;
  unsigned long handshake_timeout = 8000, socket_timeout = 30000;
  int last_error = 0;
};
inline uint32_t fakeNow = 0;
inline int fakeSteps = 0, fakeResult = MBEDTLS_ERR_SSL_WANT_READ;
inline uint32_t fakeVerifyFlags = 0;
inline bool fakeConnectOk = true;
inline bool fakeWarmHealthy = true;
inline std::atomic<bool> *fakeCancelOnConnect = nullptr;
inline std::atomic<bool> *fakeCancelOnStep = nullptr;
inline std::function<int(const uint8_t *, size_t)> fakeWrite;
inline int mbedtls_ssl_write(FakeSsl *, const uint8_t *data, size_t len) {
  return fakeWrite(data, len);
}
inline uint32_t millis() { return fakeNow; }
inline void delay(uint32_t ms) { fakeNow += ms; }
inline int mbedtls_ssl_handshake(FakeSsl *) {
  ++fakeSteps;
  if (fakeCancelOnStep) *fakeCancelOnStep = true;
  return fakeResult;
}
inline uint32_t mbedtls_ssl_get_verify_result(FakeSsl *) { return fakeVerifyFlags; }

class WiFiClientSecure {
protected:
  FakeContext context;
  FakeContext *sslclient = &context;
  bool _stillinPlainStart = false;
  bool _connected = false;
public:
  int connects = 0, stops = 0;
  uint32_t streamTimeout = 0, connectionTimeout = 30000;
  void setPlainStart() { _stillinPlainStart = true; }
  int connect(const char *, uint16_t) {
    ++connects;
    if (fakeCancelOnConnect) *fakeCancelOnConnect = true;
    _connected = fakeConnectOk;
    return fakeConnectOk;
  }
  void stop() { ++stops; _connected = false; }
  void setTimeout(uint32_t ms) { streamTimeout = ms; }
  void setConnectionTimeout(uint32_t ms) { connectionTimeout = ms; }
  bool plaintext() const { return _stillinPlainStart; }
  bool warmSocketHealthy() const { return fakeWarmHealthy; }
  uint32_t socketTimeout() const { return context.socket_timeout; }
  int error() const { return context.last_error; }
};
