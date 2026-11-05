#include "ble_wifi_protocol.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace pebble_ble;
static std::vector<uint8_t> frame(const std::string &ssid, const std::string &pass) {
  std::vector<uint8_t> out{kVersion, uint8_t(ssid.size())};
  out.insert(out.end(), ssid.begin(), ssid.end());
  out.push_back(uint8_t(pass.size()));
  out.insert(out.end(), pass.begin(), pass.end());
  return out;
}
static bool parses(const std::vector<uint8_t> &bytes) {
  Credentials c;
  return parseCredentials(bytes.data(), bytes.size(), c);
}

int main() {
  // Golden bytes shared with ios/scripts/wifi-protocol-check/main.swift.
  const std::vector<uint8_t> golden{1, 5, 'P', 'h', 'o', 'n', 'e', 8, 's', 'e', 'c', 'r', 'e', 't', '1', '2'};
  assert(frame("Phone", "secret12") == golden);
  Credentials c;
  assert(parseCredentials(golden.data(), golden.size(), c));
  assert(std::string(c.ssid) == "Phone" && std::string(c.pass) == "secret12");

  assert(parses(frame("Open", "")));
  assert(parses(frame(std::string(32, 'a'), std::string(63, 'b'))));
  assert(parses(frame("James\xE2\x80\x99s iPhone", "password")));  // Curly apostrophe stays intact.
  assert(!parses(frame("A", "password")));
  assert(!parses(frame(std::string(33, 'a'), "password")));
  assert(!parses(frame("Phone", "short")));
  assert(!parses(frame("Phone", std::string(64, 'b'))));
  assert(!parses(frame("Ph\tone", "password")));
  assert(!parses(frame("Phone", std::string("pass\0word", 9))));

  auto bad = golden; bad[0] = 2; assert(!parses(bad));
  bad = golden; bad.push_back(0); assert(!parses(bad));
  for (size_t n = 0; n < golden.size(); ++n) assert(!parseCredentials(golden.data(), n, c));
  bad = golden; bad[1] = 200; assert(!parses(bad));
  bad = golden; bad[7] = 200; assert(!parses(bad));
  assert(!parseCredentials(nullptr, 10, c));

  uint8_t out[kMaxStatus];
  const size_t n = encodeStatus(State::Connected, Reason::None, "Phone", out, sizeof(out));
  const std::vector<uint8_t> status{1, 3, 0, 5, 'P', 'h', 'o', 'n', 'e'};
  assert(std::vector<uint8_t>(out, out + n) == status);
  assert(encodeStatus(State::Ready, Reason::None, nullptr, out, sizeof(out)) == 4);
  assert(encodeStatus(State::Saved, Reason::None, std::string(40, 'x').c_str(), out, sizeof(out)) == kMaxStatus);
  assert(encodeStatus(State::Saved, Reason::None, "Phone", out, 4) == 0);

  assert(reasonForDisconnect(201) == Reason::NotFound);
  assert(reasonForDisconnect(15) == Reason::Password);
  assert(reasonForDisconnect(8) == Reason::Other);
  puts("BLE Wi-Fi protocol: framing, bounds, truncation and golden bytes passed");
}
