#include "ble_wifi_protocol.h"

#include <algorithm>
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
  // fw 58 commands. The same golden bytes are in ios/scripts/wifi-protocol-check.
  const std::vector<uint8_t> hello{1, 0};
  std::vector<uint8_t> message = hello;
  message.insert(message.end(), kMacBytes, 0xaa);
  CommandView view;
  assert(parseCommand(message.data(), message.size(), view));
  assert(view.command == Command::Hello && view.bodySize == 0 && view.mac[0] == 0xaa);
  message[0] = 2;
  assert(!parseCommand(message.data(), message.size(), view));
  message[0] = 1;
  message[1] = 4;  // fw 59 Theme
  assert(parseCommand(message.data(), message.size(), view) && view.command == Command::Theme);
  message[1] = 5;  // fw 61 IdlePreconnect
  assert(parseCommand(message.data(), message.size(), view) && view.command == Command::IdlePreconnect);
  message[1] = 6;
  assert(!parseCommand(message.data(), message.size(), view));
  bool idlePre = false;
  const uint8_t preOn[] = {1}, preOff[] = {0}, preBad[] = {2};
  assert(parseIdlePreconnect(preOn, 1, idlePre) && idlePre);
  assert(parseIdlePreconnect(preOff, 1, idlePre) && !idlePre);
  assert(!parseIdlePreconnect(preBad, 1, idlePre));
  assert(!parseIdlePreconnect(preOn, 0, idlePre));
  assert(!parseIdlePreconnect(nullptr, 1, idlePre));
  message[1] = 0;
  assert(!parseCommand(message.data(), kMacBytes + 1, view));
  assert(!parseCommand(nullptr, 40, view));

  uint8_t brightness = 0, volume = 0;
  const uint8_t levels[] = {50, 0}, keep[] = {kKeepLevel, 100};
  assert(parseLevels(levels, 2, brightness, volume) && brightness == 50 && volume == 0);
  assert(parseLevels(keep, 2, brightness, volume) && brightness == kKeepLevel && volume == 100);
  const uint8_t dim[] = {9, 50}, bright[] = {101, 50}, loud[] = {50, 101};
  assert(!parseLevels(dim, 2, brightness, volume));
  assert(!parseLevels(bright, 2, brightness, volume));
  assert(!parseLevels(loud, 2, brightness, volume));
  assert(!parseLevels(levels, 1, brightness, volume));

  char ssid[kMaxSsid + 1];
  const uint8_t forget[] = {5, 'P', 'h', 'o', 'n', 'e'};
  assert(parseForget(forget, sizeof(forget), ssid) && std::string(ssid) == "Phone");
  assert(!parseForget(forget, 5, ssid));
  const uint8_t empty[] = {0};
  assert(!parseForget(empty, 1, ssid));
  std::vector<uint8_t> longName(34, 'a');
  longName[0] = 33;
  assert(!parseForget(longName.data(), longName.size(), ssid));
  const uint8_t control[] = {2, 'a', 0};
  assert(!parseForget(control, sizeof(control), ssid));

  uint8_t nonce[kNonceBytes], result[kResultBytes];
  memset(nonce, 7, sizeof(nonce));
  encodeResult(Command::Forget, Result::LastNetwork, nonce, result);
  assert(result[0] == 1 && result[1] == 3 && result[2] == 3 && result[3] == 7 && result[18] == 7);

  // The largest possible order, split the way the app splits it.
  std::vector<uint8_t> full(kMaxCommand);
  for (size_t i = 0; i < full.size(); ++i) full[i] = uint8_t(i);
  const uint8_t chunks = uint8_t((full.size() + kMaxChunk - 1) / kMaxChunk);
  assert(chunks <= kMaxChunks);
  Assembler assembler;
  for (uint8_t i = 0; i < chunks; ++i) {
    const size_t at = size_t(i) * kMaxChunk, size = std::min(kMaxChunk, full.size() - at);
    std::vector<uint8_t> chunk{i, chunks};
    chunk.insert(chunk.end(), full.begin() + at, full.begin() + at + size);
    const auto step = assembler.push(chunk.data(), chunk.size());
    assert(step == (i + 1 == chunks ? Assembler::Step::Done : Assembler::Step::More));
  }
  assert(assembler.size == full.size() && !memcmp(assembler.data, full.data(), full.size()));

  const uint8_t first[] = {0, 2, 1, 2}, second[] = {1, 2, 3}, again[] = {1, 2, 4}, late[] = {1, 3, 4};
  assert(assembler.push(first, sizeof(first)) == Assembler::Step::More);
  assert(assembler.push(late, sizeof(late)) == Assembler::Step::Bad);  // count changed
  assert(assembler.push(second, sizeof(second)) == Assembler::Step::Bad);  // lost its start
  assert(assembler.push(first, sizeof(first)) == Assembler::Step::More);
  assert(assembler.push(again, sizeof(again)) == Assembler::Step::Done);
  assert(assembler.size == 3 && assembler.data[2] == 4);
  const uint8_t none[] = {0, 0, 1}, past[] = {2, 2, 1}, many[] = {0, 6, 1};
  assert(assembler.push(none, 3) == Assembler::Step::Bad);
  assert(assembler.push(past, 3) == Assembler::Step::Bad);
  assert(assembler.push(many, 3) == Assembler::Step::Bad);
  assert(assembler.push(first, 2) == Assembler::Step::Bad);
  assert(assembler.push(nullptr, 3) == Assembler::Step::Bad);
  std::vector<uint8_t> oversized(2 + kMaxChunk + 1, 0);
  oversized[1] = 1;
  assert(assembler.push(oversized.data(), oversized.size()) == Assembler::Step::Bad);

  puts("BLE Wi-Fi protocol: framing, bounds, truncation and golden bytes passed");
}
