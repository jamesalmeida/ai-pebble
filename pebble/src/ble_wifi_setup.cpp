#include "ble_wifi_setup.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <host/ble_hs.h>

#include <atomic>

namespace pebble_ble {
namespace {
// Callbacks run on the NimBLE host task: they only copy bytes and set flags.
// NVS, Wi-Fi and the panel stay on the loop task.
std::atomic<Link> gLink{Link::Advertising};
std::atomic<bool> gCredentialsReady{false}, gBadWrite{false}, gAuthFailed{false};
Credentials gCredentials;
BLEServer *gServer = nullptr;
BLECharacteristic *gStatus = nullptr;

void wipe(Credentials &c) {
  volatile char *p = reinterpret_cast<volatile char *>(&c);
  for (size_t i = 0; i < sizeof(c); ++i) p[i] = 0;
}

class ServerEvents : public BLEServerCallbacks {
  void onConnect(BLEServer *) override { gLink.store(Link::Connected); }
  void onDisconnect(BLEServer *) override { gLink.store(Link::Advertising); }
};

class Security : public BLESecurityCallbacks {
  void onAuthenticationComplete(ble_gap_conn_desc *desc) override {
    if (desc->sec_state.encrypted && desc->sec_state.authenticated) gLink.store(Link::Paired);
    else gAuthFailed.store(true);
  }
};

class CredentialWrites : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *chr) override {
    const String value = chr->getValue();
    const uint8_t cleared = 0;
    chr->setValue(&cleared, 0);  // The password should not sit in the attribute.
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

ServerEvents gServerEvents;
Security gSecurity;
CredentialWrites gCredentialWrites;
}  // namespace

bool start(const char *name, uint32_t code) {
  gLink.store(Link::Advertising);
  gCredentialsReady.store(false);
  gBadWrite.store(false);
  gAuthFailed.store(false);
  if (!BLEDevice::init(name)) return false;

  // Six-digit code from the screen, LE Secure Connections only. No bond:
  // nothing is stored on either side, so the phone never holds a stale key.
  BLESecurity security;
  security.setCapability(ESP_IO_CAP_OUT);
  security.setInitEncryptionKey(0);
  security.setRespEncryptionKey(0);
  security.setPassKey(true, code);
  security.setAuthenticationMode(false, true, true);
  ble_hs_cfg.sm_sc_only = 1;
  BLEDevice::setSecurityCallbacks(&gSecurity);

  gServer = BLEDevice::createServer();
  gServer->setCallbacks(&gServerEvents);
  gServer->advertiseOnDisconnect(true);
  BLEService *service = gServer->createService(kServiceUuid);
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
  gStatus = nullptr;
  BLEDevice::deinit(false);
  gCredentialsReady.store(false);
  wipe(gCredentials);
}

void setCode(uint32_t code) { BLESecurity::setPassKey(true, code); }

Link link() { return gLink.load(); }

bool takeCredentials(Credentials &out) {
  if (!gCredentialsReady.load(std::memory_order_acquire)) return false;
  out = gCredentials;
  wipe(gCredentials);
  gCredentialsReady.store(false, std::memory_order_release);
  return true;
}

bool takeBadWrite() { return gBadWrite.exchange(false); }
bool takeAuthFailed() { return gAuthFailed.exchange(false); }

void publish(State state, Reason reason, const char *ssid) {
  if (!gStatus) return;
  uint8_t status[kMaxStatus];
  const size_t len = encodeStatus(state, reason, ssid, status, sizeof(status));
  gStatus->setValue(status, len);
  gStatus->notify();
}
}  // namespace pebble_ble
