#pragma once
#include "ble_wifi_protocol.h"

// fw 57: Add Wi-Fi from the phone. fw 58: the radio also runs while the puck
// is awake and not talking, so a linked phone can change things at once.
// start and stop run on the phone-radio task; everything else belongs to the
// loop task. The stack is fully shut down for voice, OTA and sleep.
namespace pebble_ble {
enum class Link : uint8_t { Advertising, Connected, Paired };

// One complete write from a phone, already checked against the key and nonce.
struct Incoming {
  Command command;
  uint8_t body[kMaxCommand];
  size_t bodySize;
};
enum class Take : uint8_t { None, Ok, BadAuth, Bad };

bool start(const char *name, uint32_t code);
void stop();
void setCode(uint32_t code);
Link link();
void dropLink();

// The key and credentials are only reachable between these two calls.
void openPairing(uint32_t code, const uint8_t *key);
void closePairing(uint32_t hiddenCode);
bool takeKeyRead();
// A phone has started pairing, so its code needs to be on screen.
bool pairingAsked();

bool takeCredentials(Credentials &out);
bool takeBadWrite();
bool takeAuthFailed();
void publish(State state, Reason reason, const char *ssid);

void setLinkKey(const uint8_t *key);  // nullptr: no phone can be linked yet
Take takeCommand(Incoming &out);
void answer(Command command, Result result);  // Also moves to a new nonce.
}  // namespace pebble_ble
