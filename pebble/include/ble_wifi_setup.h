#pragma once
#include "ble_wifi_protocol.h"

// fw 57: Bluetooth runs only while the Add Wi-Fi page is open, and every
// function here belongs to the loop task. The stack is fully shut down
// otherwise, so voice, sleep and idle never see it.
namespace pebble_ble {
enum class Link : uint8_t { Advertising, Connected, Paired };

bool start(const char *name, uint32_t code);
void stop();
void setCode(uint32_t code);
Link link();
bool takeCredentials(Credentials &out);
bool takeBadWrite();
bool takeAuthFailed();
void publish(State state, Reason reason, const char *ssid);
}  // namespace pebble_ble
