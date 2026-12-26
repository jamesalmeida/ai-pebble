#pragma once

#include <WiFiClientSecure.h>
#include <atomic>
#ifdef ESP_PLATFORM
#include <cerrno>
#include <sys/socket.h>
#endif

// Arduino 3.3.11: TCP setup, DNS, and TLS are normally one blocking connect.
// Keep the library's socket/TLS setup, but drive the nonblocking handshake
// on its owning task so BOOT can cancel WANT_READ/WANT_WRITE waits safely.
// No other task touches the socket or mbedTLS context.
class UtterTls : public WiFiClientSecure {
public:
  bool connectCancelable(const char *host, uint16_t port,
                         const std::atomic<bool> &cancel) {
    if (cancel.load()) return false;
    // PlainStart postpones the handshake only. Never send HTTP until the
    // handshake below succeeds and clears _stillinPlainStart.
    setPlainStart();
    if (!WiFiClientSecure::connect(host, port)) return false;
    const uint32_t start = millis();
    int result = -1;
    while (!cancel.load() && millis() - start < sslclient->handshake_timeout) {
      result = mbedtls_ssl_handshake(&sslclient->ssl_ctx);
      if (result == 0) {
        if (cancel.load()) break;
        if (mbedtls_ssl_get_verify_result(&sslclient->ssl_ctx) != 0) {
          result = -1;
          break;
        }
        _stillinPlainStart = false;
        sslclient->last_error = 0;
        return true;
      }
      if (result != MBEDTLS_ERR_SSL_WANT_READ &&
          result != MBEDTLS_ERR_SSL_WANT_WRITE) break;
      delay(2);
    }
    sslclient->last_error = result ? result : -1;
    stop();
    return false;
  }

  // Non-blocking health check for a preconnected TLS socket before any HTTP
  // request has been written. Incoming bytes (e.g. TLS CloseNotify alert) or
  // EOF (recv == 0) mean the idle peer closed or sent unexpected data, so we
  // conservatively discard it and open a fresh connection.
  bool isWarmHealthy() {
    if (!_connected || _stillinPlainStart) return false;
#ifdef ESP_PLATFORM
    const int s = fd();
    if (s < 0) return false;
    uint8_t peek = 0;
    const int r = recv(s, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
    return false;
#else
    return WiFiClientSecure::warmSocketHealthy();
#endif
  }

  void setIoTimeout(uint32_t ms) {
    // Stream's timeout and NetworkClient's hidden _timeout are distinct;
    // send_ssl_data also uses the value copied into sslclient at connect.
    setTimeout(ms);
    setConnectionTimeout(ms);
    sslclient->socket_timeout = ms;
  }

  // Request upload only. Arduino's write() closes TLS after the shared
  // 400 ms receive budget expires, and cannot observe BOOT while waiting.
  // The socket is already nonblocking. Preserve its setup and drive writes
  // on this owner, just like the handshake. Caller tears down on false;
  // never reconnect/replay a request whose bytes may have reached the server.
  bool writeCancelable(const uint8_t *data, size_t len,
                       const std::atomic<bool> &cancel) {
    if (cancel.load() || !_connected || _stillinPlainStart) return false;
    constexpr uint32_t kUploadStallMs = 2000;
    uint32_t progressAt = millis();
    size_t sent = 0;
    while (sent < len) {
      if (cancel.load()) return false;
      const size_t chunk = (len - sent > 1024) ? 1024 : len - sent;
      const int result = mbedtls_ssl_write(&sslclient->ssl_ctx, data + sent, chunk);
      if (result > 0) {
        sent += static_cast<size_t>(result);
        progressAt = millis();
        continue;
      }
      if (result < 0 && result != MBEDTLS_ERR_SSL_WANT_READ &&
          result != MBEDTLS_ERR_SSL_WANT_WRITE) {
        sslclient->last_error = result;
        return false;
      }
      if (static_cast<uint32_t>(millis() - progressAt) >= kUploadStallMs) {
        sslclient->last_error = MBEDTLS_ERR_SSL_TIMEOUT;
        return false;
      }
      // WANT_READ/WRITE must retry with the identical pointer and length.
      // No progress means sent/chunk stay unchanged; never resend accepted bytes.
      delay(2);
    }
    return !cancel.load();
  }
};
