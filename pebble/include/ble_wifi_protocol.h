#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// fw 57: wire format for adding a network from the iOS app over Bluetooth.
// Keep in step with ios/AIPebble/Services/PebbleWifiProtocol.swift; both sides
// test the same golden bytes.
namespace pebble_ble {
constexpr char kServiceUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d01";
constexpr char kCredentialsUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d02";  // write
constexpr char kStatusUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d03";       // read, notify
constexpr uint8_t kVersion = 1;
constexpr size_t kMinSsid = 2, kMaxSsid = 32;  // upsertWifi refuses a 1-byte name.
constexpr size_t kMinPass = 8, kMaxPass = 63;  // 0 bytes = open network.
constexpr size_t kMaxCredentials = 3 + kMaxSsid + kMaxPass;
constexpr size_t kMaxStatus = 4 + kMaxSsid;

enum class State : uint8_t {
  Ready = 1,       // paired, nothing sent yet
  Joining = 2,     // saved; trying this network now
  Connected = 3,   // saved and joined this network
  Saved = 4,       // saved; puck stays on the working network named here
  JoinFailed = 5,  // saved, but could not join; see Reason
  Rejected = 6,    // malformed or unusable; nothing saved
  Full = 7,        // all slots hold a custom order; nothing saved
};
enum class Reason : uint8_t { None = 0, NotFound = 1, Password = 2, Other = 3 };

struct Credentials {
  char ssid[kMaxSsid + 1];
  char pass[kMaxPass + 1];
};

inline bool plainBytes(const uint8_t *s, size_t n) {
  for (size_t i = 0; i < n; ++i) if (s[i] < 0x20 || s[i] == 0x7f) return false;
  return true;
}

// [u8 version][u8 ssidLen][ssid][u8 passLen][pass], nothing after it.
inline bool parseCredentials(const uint8_t *data, size_t len, Credentials &out) {
  if (!data || len < 3 || len > kMaxCredentials || data[0] != kVersion) return false;
  const size_t ssidLen = data[1];
  if (ssidLen < kMinSsid || ssidLen > kMaxSsid || 2 + ssidLen >= len) return false;
  const uint8_t *ssid = data + 2;
  const size_t passLen = data[2 + ssidLen];
  if (passLen > kMaxPass || (passLen && passLen < kMinPass)) return false;
  if (3 + ssidLen + passLen != len) return false;
  const uint8_t *pass = ssid + ssidLen + 1;
  if (!plainBytes(ssid, ssidLen) || !plainBytes(pass, passLen)) return false;
  memcpy(out.ssid, ssid, ssidLen);
  out.ssid[ssidLen] = 0;
  memcpy(out.pass, pass, passLen);
  out.pass[passLen] = 0;
  return true;
}

// [u8 version][u8 state][u8 reason][u8 ssidLen][ssid]
inline size_t encodeStatus(State state, Reason reason, const char *ssid, uint8_t *out, size_t cap) {
  size_t ssidLen = ssid ? strlen(ssid) : 0;
  if (ssidLen > kMaxSsid) ssidLen = kMaxSsid;
  if (!out || cap < 4 + ssidLen) return 0;
  out[0] = kVersion;
  out[1] = uint8_t(state);
  out[2] = uint8_t(reason);
  out[3] = uint8_t(ssidLen);
  if (ssidLen) memcpy(out + 4, ssid, ssidLen);
  return 4 + ssidLen;
}

// wifi_err_reason_t values; a plain table keeps this header host-testable.
inline Reason reasonForDisconnect(unsigned wifiReason) {
  switch (wifiReason) {
    case 201: case 210: case 211: case 212: return Reason::NotFound;
    case 2: case 14: case 15: case 202: case 204: return Reason::Password;
    default: return Reason::Other;
  }
}
}  // namespace pebble_ble
