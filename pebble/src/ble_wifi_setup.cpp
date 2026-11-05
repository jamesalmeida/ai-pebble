#include "ble_wifi_setup.h"

#include <Arduino.h>

#include <map>
#include <string>
#include <vector>

// BLEService's destructor is private and BLEDevice::deinit never calls it, so
// the only way to stop leaking a service per restart is to reach it directly.
// Access specifiers don't change the object layout. See stop().
#define private public
#include <BLEService.h>
#undef private

#include <BLEDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <esp_random.h>
#include <host/ble_hs.h>
#include <mbedtls/md.h>

#include <atomic>

namespace pebble_ble {
namespace {
// Callbacks run on the NimBLE host task: they only copy bytes and set flags.
// NVS, Wi-Fi and the panel stay on the loop task.
std::atomic<Link> gLink{Link::Advertising};
std::atomic<bool> gCredentialsReady{false}, gBadWrite{false}, gAuthFailed{false};
std::atomic<bool> gPairingOpen{false}, gKeyRead{false}, gPairingAsked{false};
std::atomic<bool> gCommandReady{false}, gCommandBad{false};
Credentials gCredentials;
Assembler gAssembler;
uint8_t gMessage[kMaxCommand];
size_t gMessageSize = 0;
uint8_t gNonce[kNonceBytes];
uint8_t gKey[kKeyBytes];
bool gHaveKey = false;
BLEServer *gServer = nullptr;
BLECharacteristic *gStatus = nullptr, *gResult = nullptr, *gLinkKey = nullptr;
// BLEDevice::deinit frees the server but nothing under it: BLEServer has no
// destructor. The radio now restarts around every question, so a leak here
// would eat the internal heap TLS needs. See stop().
BLEService *gService = nullptr;
BLECharacteristic *gOwned[5] = {};

void wipe(Credentials &c) {
  volatile char *p = reinterpret_cast<volatile char *>(&c);
  for (size_t i = 0; i < sizeof(c); ++i) p[i] = 0;
}

class ServerEvents : public BLEServerCallbacks {
  void onConnect(BLEServer *) override { gLink.store(Link::Connected); }
  void onDisconnect(BLEServer *) override {
    gPairingAsked.store(false);
    gLink.store(Link::Advertising);
  }
};

class Security : public BLESecurityCallbacks {
  // The default prints the code to serial.
  void onPassKeyNotify(uint32_t) override { gPairingAsked.store(true); }
  void onAuthenticationComplete(ble_gap_conn_desc *desc) override {
    gPairingAsked.store(false);
    if (desc->sec_state.encrypted && desc->sec_state.authenticated) gLink.store(Link::Paired);
    else gAuthFailed.store(true);
  }
};

class CredentialWrites : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *chr) override {
    const String value = chr->getValue();
    const uint8_t cleared = 0;
    chr->setValue(&cleared, 0);  // The password should not sit in the attribute.
    if (!gPairingOpen.load()) return;  // Only with the Add Wi-Fi page open.
    Credentials parsed;
    if (!parseCredentials(reinterpret_cast<const uint8_t *>(value.c_str()), value.length(), parsed)) {
      gBadWrite.store(true);
      return;
    }
    if (!gCredentialsReady.load(std::memory_order_acquire)) {
      gCredentials = parsed;
      gCredentialsReady.store(true, std::memory_order_release);
    }
    wipe(parsed);
  }
};

class CommandWrites : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *chr) override {
    switch (gAssembler.push(chr->getData(), chr->getLength())) {
      case Assembler::Step::More:
        break;
      case Assembler::Step::Bad:
        gCommandBad.store(true);
        break;
      case Assembler::Step::Done:
        // The phone waits for each result, so a second one is a misbehaving peer.
        if (gCommandReady.load(std::memory_order_acquire)) break;
        memcpy(gMessage, gAssembler.data, gAssembler.size);
        gMessageSize = gAssembler.size;
        gCommandReady.store(true, std::memory_order_release);
        break;
    }
  }
};

class KeyReads : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *) override { gKeyRead.store(true); }
};

void publishResult(Command command, Result result) {
  if (!gResult) return;
  uint8_t value[kResultBytes];
  encodeResult(command, result, gNonce, value);
  gResult->setValue(value, sizeof(value));
  gResult->notify();
}

bool macMatches(const uint8_t *message, size_t size, const uint8_t *mac) {
  uint8_t expected[kMacBytes];
  mbedtls_md_context_t context;
  mbedtls_md_init(&context);
  const bool ready =
    mbedtls_md_setup(&context, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) == 0 &&
    mbedtls_md_hmac_starts(&context, gKey, kKeyBytes) == 0 &&
    mbedtls_md_hmac_update(&context, reinterpret_cast<const uint8_t *>(kMacLabel), strlen(kMacLabel)) == 0 &&
    mbedtls_md_hmac_update(&context, gNonce, kNonceBytes) == 0 &&
    mbedtls_md_hmac_update(&context, message, size) == 0 &&
    mbedtls_md_hmac_finish(&context, expected) == 0;
  mbedtls_md_free(&context);
  if (!ready) return false;
  uint8_t difference = 0;
  for (size_t i = 0; i < kMacBytes; ++i) difference |= expected[i] ^ mac[i];
  return difference == 0;
}

ServerEvents gServerEvents;
Security gSecurity;
CredentialWrites gCredentialWrites;
CommandWrites gCommandWrites;
KeyReads gKeyReads;
}  // namespace

bool start(const char *name, uint32_t code) {
  gLink.store(Link::Advertising);
  gCredentialsReady.store(false);
  gBadWrite.store(false);
  gAuthFailed.store(false);
  gPairingOpen.store(false);
  gKeyRead.store(false);
  gPairingAsked.store(false);
  gCommandReady.store(false);
  gCommandBad.store(false);
  esp_fill_random(gNonce, sizeof(gNonce));
  if (!BLEDevice::init(name)) return false;

  // Six-digit code from the screen, LE Secure Connections only. No bond:
  // nothing is stored on either side, so the phone never holds a stale key.
  BLESecurity security;
  security.setCapability(ESP_IO_CAP_OUT);
  security.setInitEncryptionKey(0);
  security.setRespEncryptionKey(0);
  security.setPassKey(true, code);
  security.setAuthenticationMode(false, true, true);
  // The library's default pairs on every connection. A linked phone reconnects
  // on its own, and it would get a code prompt nobody can answer. Only the
  // protected characteristics, read from the Add Wi-Fi page, should ask.
  BLESecurity::setForceAuthentication(false);
  ble_hs_cfg.sm_sc_only = 1;
  BLEDevice::setSecurityCallbacks(&gSecurity);

  gServer = BLEDevice::createServer();
  gServer->setCallbacks(&gServerEvents);
  gServer->advertiseOnDisconnect(true);
  BLEService *service = gService = gServer->createService(kServiceUuid);
  BLECharacteristic *credentials = service->createCharacteristic(
    kCredentialsUuid, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_ENC |
                        BLECharacteristic::PROPERTY_WRITE_AUTHEN);
  credentials->setCallbacks(&gCredentialWrites);
  gStatus = service->createCharacteristic(
    kStatusUuid, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_READ_ENC |
                   BLECharacteristic::PROPERTY_READ_AUTHEN | BLECharacteristic::PROPERTY_NOTIFY);
  uint8_t status[kMaxStatus];
  const size_t statusLen = encodeStatus(State::Ready, Reason::None, nullptr, status, sizeof(status));
  gStatus->setValue(status, statusLen);
  gOwned[0] = credentials;
  gOwned[1] = gStatus;

  // No Bluetooth-level security on these two: each command proves itself with
  // the key, so a linked phone reconnects without a code or a stored bond.
  BLECharacteristic *command = service->createCharacteristic(kCommandUuid, BLECharacteristic::PROPERTY_WRITE);
  command->setCallbacks(&gCommandWrites);
  gResult = service->createCharacteristic(
    kResultUuid, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  uint8_t result[kResultBytes];
  encodeResult(Command::Hello, Result::Ok, gNonce, result);
  gResult->setValue(result, sizeof(result));

  gLinkKey = service->createCharacteristic(
    kLinkKeyUuid, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_READ_ENC |
                    BLECharacteristic::PROPERTY_READ_AUTHEN);
  gLinkKey->setCallbacks(&gKeyReads);
  gOwned[2] = command;
  gOwned[3] = gResult;
  gOwned[4] = gLinkKey;
  service->start();

  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(kServiceUuid);
  advertising->setScanResponse(true);  // Name goes here: the UUID fills the packet.
  BLEDevice::startAdvertising();
  return true;
}

void stop() {
  if (gServer && gServer->getConnectedCount()) {
    gServer->advertiseOnDisconnect(false);
    gServer->disconnect(gServer->getConnId());
    for (int i = 0; i < 40 && gLink.load() != Link::Advertising; ++i) delay(10);
  }
  gServer = nullptr;
  gStatus = gResult = gLinkKey = nullptr;
  gPairingOpen.store(false);
  BLEDevice::deinit(false);
  // The host task has gone, so nothing can call back into these now.
  delete gService;
  gService = nullptr;
  for (BLECharacteristic *&owned : gOwned) {
    delete owned;
    owned = nullptr;
  }
  gCredentialsReady.store(false);
  wipe(gCredentials);
}

void setCode(uint32_t code) { BLESecurity::setPassKey(true, code); }

Link link() { return gLink.load(); }

void dropLink() {
  if (gServer && gServer->getConnectedCount()) gServer->disconnect(gServer->getConnId());
}

void openPairing(uint32_t code, const uint8_t *key) {
  setCode(code);
  if (gLinkKey) gLinkKey->setValue(key, kKeyBytes);
  gKeyRead.store(false);
  gPairingOpen.store(true);
}

void closePairing(uint32_t hiddenCode) {
  gPairingOpen.store(false);
  const uint8_t cleared = 0;
  if (gLinkKey) gLinkKey->setValue(&cleared, 0);
  setCode(hiddenCode);
  gCredentialsReady.store(false);
  wipe(gCredentials);
}

bool takeKeyRead() { return gKeyRead.exchange(false); }
bool pairingAsked() { return gPairingAsked.load(); }

bool takeCredentials(Credentials &out) {
  if (!gCredentialsReady.load(std::memory_order_acquire)) return false;
  out = gCredentials;
  wipe(gCredentials);
  gCredentialsReady.store(false, std::memory_order_release);
  return true;
}

bool takeBadWrite() { return gBadWrite.exchange(false); }
bool takeAuthFailed() { return gAuthFailed.exchange(false); }

void setLinkKey(const uint8_t *key) {
  gHaveKey = key != nullptr;
  if (key) memcpy(gKey, key, kKeyBytes);
}

Take takeCommand(Incoming &out) {
  if (gCommandBad.exchange(false)) return Take::Bad;
  if (!gCommandReady.load(std::memory_order_acquire)) return Take::None;
  CommandView view;
  Take take = Take::Bad;
  if (parseCommand(gMessage, gMessageSize, view)) {
    out.command = view.command;
    take = Take::BadAuth;
    if (gHaveKey && macMatches(gMessage, gMessageSize - kMacBytes, view.mac)) {
      out.bodySize = view.bodySize;
      memcpy(out.body, view.body, view.bodySize);
      take = Take::Ok;
    }
  }
  gCommandReady.store(false, std::memory_order_release);
  return take;
}

void answer(Command command, Result result) {
  esp_fill_random(gNonce, sizeof(gNonce));
  publishResult(command, result);
}

void publish(State state, Reason reason, const char *ssid) {
  if (!gStatus) return;
  uint8_t status[kMaxStatus];
  const size_t len = encodeStatus(state, reason, ssid, status, sizeof(status));
  gStatus->setValue(status, len);
  gStatus->notify();
}
}  // namespace pebble_ble
