#pragma once

#include <WiFiClientSecure.h>
#include <atomic>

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

  void setIoTimeout(uint32_t ms) {
    // Stream's timeout and NetworkClient's hidden _timeout are distinct;
    // send_ssl_data also uses the value copied into sslclient at connect.
    setTimeout(ms);
    setConnectionTimeout(ms);
    sslclient->socket_timeout = ms;
  }
};
