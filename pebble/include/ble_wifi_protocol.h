#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "wifi_priority.h"

// fw 57: wire format for adding a network from the iOS app over Bluetooth.
// fw 58: signed commands from a linked phone (levels, network order, forget).
// Keep in step with ios/AIPebble/Services/PebbleWifiProtocol.swift; both sides
// test the same golden bytes.
namespace pebble_ble {
constexpr char kServiceUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d01";
constexpr char kCredentialsUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d02";  // write
constexpr char kStatusUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d03";       // read, notify
constexpr char kCommandUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d04";      // write, signed
constexpr char kResultUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d05";       // read, notify
constexpr char kLinkKeyUuid[] = "7a1f0c10-5b2e-4f6a-9d3e-2c8a6e1b7d06";      // read, paired link only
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

// fw 58: pairing with the screen code hands the phone a 32-byte key, once.
// After that a phone needs no code: each command carries an HMAC over a fresh
// nonce from the puck, so nothing depends on either side keeping a Bluetooth
// bond. Values travel unencrypted but cannot be forged or replayed; passwords
// never use this path.
//
// Message: [u8 version][u8 command][body][32-byte HMAC-SHA256]
// MAC input: "pebble-phone-v1" + nonce + message without the HMAC.
// Result:  [u8 version][u8 command][u8 result][16-byte next nonce]
// Chunk:   [u8 index][u8 count][up to kMaxChunk bytes of the message]
constexpr size_t kKeyBytes = 32, kNonceBytes = 16, kMacBytes = 32;
constexpr size_t kMaxChunk = 120, kMaxChunks = 5;
constexpr size_t kMaxCommand = 2 + pebble_wifi::kMaxOrderBytes + kMacBytes;
constexpr size_t kResultBytes = 3 + kNonceBytes;
constexpr char kMacLabel[] = "pebble-phone-v1";
constexpr uint8_t kKeepLevel = 0xff;
static_assert(kMaxChunk * kMaxChunks >= kMaxCommand, "a full order must fit in its chunks");

enum class Command : uint8_t {
  Hello = 0,          // proves the phone holds the key; no body
  Levels = 1,         // [u8 brightness][u8 volume], kKeepLevel = leave alone
  Order = 2,          // the pebble_wifi priority bytes, same as the signed Convex order
  Forget = 3,         // [u8 ssidLen][ssid]
  Theme = 4,          // fw 59: ribbon theme, pebble_ribbon::decode bytes (2 + 3n + 7)
  IdlePreconnect = 5, // fw 61 / #148: [u8 0|1] experimental always-on idle TLS preconnect
};
enum class Result : uint8_t { Ok = 0, BadAuth = 1, Bad = 2, LastNetwork = 3 };

// Chunks must arrive in order; index 0 always starts a new message.
struct Assembler {
  enum class Step : uint8_t { More, Done, Bad };
  uint8_t data[kMaxCommand];
  size_t size = 0;
  uint8_t next = 0, total = 0;

  Step push(const uint8_t *chunk, size_t len) {
    if (!chunk || len < 3 || len > 2 + kMaxChunk) return fail();
    const uint8_t index = chunk[0], count = chunk[1];
    if (!count || count > kMaxChunks || index >= count) return fail();
    if (index == 0) { size = 0; next = 0; total = count; }
    if (index != next || count != total || size + len - 2 > kMaxCommand) return fail();
    memcpy(data + size, chunk + 2, len - 2);
    size += len - 2;
    return ++next == total ? Step::Done : Step::More;
  }

 private:
  Step fail() { size = 0; next = total = 0; return Step::Bad; }
};

struct CommandView {
  Command command;
  const uint8_t *body;
  size_t bodySize;
  const uint8_t *mac;
};

inline bool parseCommand(const uint8_t *data, size_t len, CommandView &out) {
  if (!data || len < 2 + kMacBytes || len > kMaxCommand || data[0] != kVersion) return false;
  if (data[1] > uint8_t(Command::IdlePreconnect)) return false;
  out = {Command(data[1]), data + 2, len - 2 - kMacBytes, data + len - kMacBytes};
  return true;
}

inline bool parseIdlePreconnect(const uint8_t *body, size_t len, bool &enabled) {
  if (!body || len != 1 || body[0] > 1) return false;
  enabled = body[0] == 1;
  return true;
}

inline bool parseLevels(const uint8_t *body, size_t len, uint8_t &brightness, uint8_t &volume) {
  if (!body || len != 2) return false;
  const uint8_t b = body[0], v = body[1];
  if (b != kKeepLevel && (b < 10 || b > 100)) return false;
  if (v != kKeepLevel && v > 100) return false;
  brightness = b;
  volume = v;
  return true;
}

inline bool parseForget(const uint8_t *body, size_t len, char (&ssid)[kMaxSsid + 1]) {
  if (!body || len < 2 || len > 1 + kMaxSsid || body[0] != len - 1) return false;
  if (!plainBytes(body + 1, len - 1)) return false;
  memcpy(ssid, body + 1, len - 1);
  ssid[len - 1] = 0;
  return true;
}

inline void encodeResult(Command command, Result result, const uint8_t *nonce, uint8_t *out) {
  out[0] = kVersion;
  out[1] = uint8_t(command);
  out[2] = uint8_t(result);
  memcpy(out + 3, nonce, kNonceBytes);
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
