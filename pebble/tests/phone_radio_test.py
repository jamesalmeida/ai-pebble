#!/usr/bin/env python3
"""Exercise the actual firmware 58/59 Bluetooth rules with a fake radio and clock."""
from pathlib import Path
import re, subprocess, tempfile
root = Path(__file__).parents[1]
source = root.joinpath('src/main.cpp').read_text()
# A linked phone reconnects by itself: pairing on connect would prompt it every time.
assert 'BLESecurity::setForceAuthentication(false);' in root.joinpath('src/ble_wifi_setup.cpp').read_text()
state = re.search(r'^enum class PhoneRadio.*?^static std::atomic<bool> gPhoneRetired[^\n]*\n', source, re.M | re.S)
assert state
names = ['phoneRadioTask', 'phoneRadioRequest', 'phoneRadioHold', 'phoneRadioQuiesce', 'phoneRadioOffNow',
         'phoneRadioReady', 'restartWifiPassAfterEdit', 'phoneSetLevels', 'phoneSetOrder', 'phoneForgetWifi',
         'phoneSetTheme', 'phoneSetIdlePreconnect',
         'pollPhoneCommands', 'phoneRadioWanted', 'pollPhoneRadio']
functions = []
for name in names:
    m = re.search(r'^static [^\n]*\b' + name + r'\([^\n]*\)\s*\{.*?^}', source, re.M | re.S)
    assert m, name
    functions.append(m[0])

fakes = r'''
#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "ble_wifi_setup.h"
struct String : std::string {
  using std::string::string;
  String(const std::string &s) : std::string(s) {}
};
constexpr int MAX_WIFI = 16, WIFI_OFF = 0, WIFI_STA = 1, LOW = 0, HIGH = 1, BOOT_PIN = 0, pdPASS = 1;
constexpr int MALLOC_CAP_INTERNAL = 1;
struct { template <class... T> void printf(const char *, T...) {} void println(const char *) {} } Serial;
uint32_t now = 0, delays = 0;
uint32_t millis() { return now; }
void delay(int ms) { now += ms; ++delays; }
uint32_t esp_random() { return 123456; }
int bootLevel = HIGH;
int digitalRead(int) { return bootLevel; }
struct { uint64_t getEfuseMac() { return 0x1122334455ull; } } ESP;
size_t freeHeap = 200 * 1024;
size_t heap_caps_get_free_size(int) { return freeHeap; }
// fw 60 / #139: the radio task also logs DMA-capable RAM; only printed.
struct DmaHeap { uint32_t largest = 0, min = 0; };
DmaHeap dmaHeap() { return {uint32_t(freeHeap / 4), uint32_t(freeHeap / 8)}; }
struct Wifi {
  int mode = WIFI_STA;
  std::vector<bool> sleeps;
  int getMode() { return mode; }
  void setSleep(bool on) { sleeps.push_back(on); }
} WiFi;
int tasksMade = 0;
bool taskPending = false, taskFails = false;
void (*taskBody)(void *) = nullptr;
int xTaskCreatePinnedToCore(void (*body)(void *), const char *, int, void *, int, void *, int) {
  if (taskFails) return 0;
  ++tasksMade; taskPending = true; taskBody = body;
  return pdPASS;
}
void vTaskDelete(void *) {}
void runTask() { if (taskPending) { taskPending = false; taskBody(nullptr); } }

#include "ui_ribbon.h"
// fw 59: the real setRibbonTheme persists and hands over to the orb task; here
// it only checks the bytes the same way and counts what would be applied.
int themesApplied = 0;
int idlePreApplied = 0;
bool idlePreValue = false;
static void setIdlePreconnect(bool on, const char *) {
  idlePreValue = on;
  ++idlePreApplied;
}
static bool setRibbonTheme(const uint8_t *b, size_t n, const char *) {
  pebble_ribbon::Theme t;
  if (!pebble_ribbon::decode(b, n, t)) return false;
  ++themesApplied;
  return true;
}
enum class OrbMode { Off, Idle, Listening, Thinking };
enum class Screen { Idle, Reply, Settings };
enum class SetPane { Main, Device, Fw, WifiAdd };
OrbMode gOrb = OrbMode::Idle;
Screen gScreen = Screen::Idle;
SetPane gSetPane = SetPane::Main;
bool gAsleep = false, gOtaBusy = false, gBatCrit = false, gTurnLive = false, gAudioPlaying = false, gReplaying = false;
bool gLatencyPending = false, gLatencyBusy = false;  // fw 60: timing report in flight
bool gWifiAddOpen = false, hasIp = true, passActive = false, gWifiScanPending = false;
std::atomic<bool> gBleRadioOn{false};
char gWifiAddName[24] = "";
const size_t kWifiAddMinHeap = 64 * 1024;
struct WifiNet { String ssid; };
WifiNet gWifi[MAX_WIFI];
int gWifiN = 0, joins = 0, orbStops = 0, orbStarts = 0, paints = 0, idleNotes = 0;
uint32_t gWifiOrderRev = 0;
uint8_t gBrt = 70, gVol = 80;
bool wifiHasIp() { return hasIp; }
void beginMruJoin() { ++joins; }
struct { bool active() { return passActive; } } gWifiFallback;
void removeWifi(const String &ssid) {
  int at = 0;
  for (int i = 0; i < gWifiN; ++i) if (gWifi[i].ssid != ssid) gWifi[at++] = gWifi[i];
  gWifiN = at;
}
void reorderSavedWifi(const pebble_wifi::Priority &order) { gWifiOrderRev = order.revision; }
void setBrt(int v) { gBrt = v; }
void setVol(int v) { gVol = v; }
void stopOrb() { ++orbStops; gOrb = OrbMode::Off; }
void startOrb(OrbMode mode) { ++orbStarts; gOrb = mode; }
void paintSettingsMain(bool) { ++paints; }
void noteIdleActivity() { ++idleNotes; }
struct { size_t putString(const char *, const String &v) { saved = v; return putFails ? 0 : v.size(); } String saved; bool putFails = false; } prefs;
int mbedtls_base64_encode(unsigned char *out, size_t, size_t *size, const unsigned char *, size_t) { out[0] = 'x'; out[1] = 0; *size = 1; return 0; }

namespace pebble_ble {
bool startOk = true;
int starts = 0, stops = 0, drops = 0, codes = 0;
Link linkState = Link::Advertising;
Take nextTake = Take::None;
Incoming nextCommand;
bool authFailed = false;
std::vector<Result> answers;
bool start(const char *, uint32_t) { ++starts; assert(gBleRadioOn); assert(WiFi.sleeps.empty() || WiFi.sleeps.back()); return startOk; }
void stop() { ++stops; }
void setCode(uint32_t) { ++codes; }
Link link() { return linkState; }
void dropLink() { ++drops; }
bool takeAuthFailed() { const bool v = authFailed; authFailed = false; return v; }
Take takeCommand(Incoming &out) { const Take t = nextTake; nextTake = Take::None; if (t != Take::None) out = nextCommand; return t; }
void answer(Command, Result r) { answers.push_back(r); }
}  // namespace pebble_ble
'''

tests = r'''
using namespace pebble_ble;
static void reset() {
  now = 0; delays = 0; gPhoneRadio = PhoneRadio::Off; gPhoneWant = false; gPhoneTaskLive = false; gPhoneStartFailed = false;
  gPhoneHeapBase = 0; gPhoneRetired = false; gPhoneHold = true; gPhoneProven = false; gPhoneQuietUntil = 0; gPhoneLinkedAt = 0; gBleRadioOn = false;
  gAsleep = gOtaBusy = gBatCrit = gTurnLive = gAudioPlaying = gReplaying = gWifiAddOpen = false;
  gLatencyPending = gLatencyBusy = false;
  bootLevel = HIGH; tasksMade = 0; taskPending = taskFails = false; freeHeap = 200 * 1024; WiFi = Wifi();
  startOk = true; starts = stops = drops = codes = 0; linkState = Link::Advertising; nextTake = Take::None;
  answers.clear(); gOrb = OrbMode::Idle; gScreen = Screen::Idle; gSetPane = SetPane::Main; hasIp = true; passActive = false;
  gWifiN = 3; gWifi[0].ssid = "Phone"; gWifi[1].ssid = "Home"; gWifi[2].ssid = "Old"; gWifiOrderRev = 0; gBrt = 70; gVol = 80;
  joins = orbStops = orbStarts = paints = 0; prefs.putFails = false;
}
static void bringUp() {
  pollPhoneRadio();           // Consumes the hold: the quiet window starts here.
  now += kPhoneQuietMs;
  pollPhoneRadio();
  runTask();
  assert(gPhoneRadio == PhoneRadio::On);
}
static void command(Command kind, std::vector<uint8_t> body, Take take = Take::Ok) {
  nextCommand.command = kind;
  nextCommand.bodySize = body.size();
  memcpy(nextCommand.body, body.data(), body.size());
  nextTake = take;
  pollPhoneRadio();
}

int main() {
  // Stays off until the quiet window has passed, then starts off the loop task.
  reset();
  pollPhoneRadio();
  assert(tasksMade == 0);
  now += kPhoneQuietMs - 1;
  pollPhoneRadio();
  assert(tasksMade == 0);
  now += 1;
  pollPhoneRadio();
  assert(tasksMade == 1 && gPhoneRadio == PhoneRadio::Off);  // Requested, nothing blocked.
  runTask();
  assert(gPhoneRadio == PhoneRadio::On && gBleRadioOn && starts == 1 && WiFi.sleeps.back());

  // BOOT: the loop asks and carries straight on; capture never waits for it.
  const uint32_t before = now, delayed = delays;
  phoneRadioHold();
  assert(now == before && delays == delayed && tasksMade == 2);
  runTask();
  assert(gPhoneRadio == PhoneRadio::Off && !gBleRadioOn && stops == 1 && !WiFi.sleeps.back());

  // Nothing restarts while BOOT is down, and the quiet window runs from the end of the turn.
  bootLevel = LOW;
  now += 60000;
  pollPhoneRadio();
  assert(tasksMade == 2);
  bootLevel = HIGH;
  pollPhoneRadio();
  assert(tasksMade == 2);
  now += kPhoneQuietMs;
  pollPhoneRadio();
  assert(tasksMade == 3);

  // Every state that must not share the radio takes it down.
  bool *const blockers[] = {&gAsleep, &gOtaBusy, &gBatCrit, &gTurnLive, &gAudioPlaying, &gReplaying,
                            &gLatencyPending, &gLatencyBusy};
  for (bool *blocker : blockers) {
    reset();
    bringUp();
    *blocker = true;
    pollPhoneRadio();
    runTask();
    assert(gPhoneRadio == PhoneRadio::Off && stops == 1 && !gBleRadioOn);
    now += 60000;
    pollPhoneRadio();
    runTask();
    assert(gPhoneRadio == PhoneRadio::Off && starts == 1);
  }

  // The Add Wi-Fi page wins over the quiet window, but not sleep (stopWifiAdd closes it first).
  reset();
  gWifiAddOpen = true;
  pollPhoneRadio();
  runTask();
  assert(gPhoneRadio == PhoneRadio::On);

  // TLS waits for shutdown, but never without limit, and leaves Wi-Fi out of modem sleep.
  reset();
  bringUp();
  phoneRadioQuiesce();  // The fake task never runs, as if deinit hung.
  assert(now >= kPhoneQuietMs + kPhoneQuiesceMs && now < kPhoneQuietMs + kPhoneQuiesceMs + 20);
  assert(!WiFi.sleeps.back());
  reset();
  const uint32_t idleDelays = delays;
  phoneRadioQuiesce();  // Already off: no wait at all.
  assert(delays == idleDelays && now == 0);

  // A failed start, or too little memory, backs off instead of retrying every pass.
  reset();
  startOk = false;
  pollPhoneRadio();
  now += kPhoneQuietMs;
  pollPhoneRadio();
  runTask();
  assert(gPhoneRadio == PhoneRadio::Off && !gBleRadioOn && !WiFi.sleeps.back() && gPhoneStartFailed);
  pollPhoneRadio();
  now += kPhoneRetryMs - 1;
  pollPhoneRadio();
  assert(tasksMade == 1);
  now += 1;
  pollPhoneRadio();
  assert(tasksMade == 2);
  reset();
  freeHeap = kWifiAddMinHeap - 1;
  pollPhoneRadio();
  now += kPhoneQuietMs;
  pollPhoneRadio();
  runTask();
  assert(starts == 0 && gPhoneRadio == PhoneRadio::Off && gPhoneStartFailed);

  // Memory lost across restarts retires background Bluetooth before voice feels it.
  reset();
  bringUp();
  phoneRadioHold();
  runTask();                       // First stop sets the baseline.
  assert(gPhoneHeapBase == freeHeap && !gPhoneRetired);
  freeHeap -= kPhoneLeakLimit;     // Exactly at the limit: still fine.
  pollPhoneRadio();
  now += kPhoneQuietMs;
  pollPhoneRadio();
  runTask();
  phoneRadioHold();
  runTask();
  assert(!gPhoneRetired);
  freeHeap -= 1;
  pollPhoneRadio();
  now += kPhoneQuietMs;
  pollPhoneRadio();
  runTask();
  phoneRadioHold();
  runTask();
  assert(gPhoneRetired);
  const int startsWhenRetired = starts;
  pollPhoneRadio();
  now += 3600000;
  pollPhoneRadio();
  runTask();
  assert(starts == startsWhenRetired && gPhoneRadio == PhoneRadio::Off);
  gWifiAddOpen = true;             // Asking for it on the page still works.
  pollPhoneRadio();
  runTask();
  assert(starts == startsWhenRetired + 1);

  // A connection that never proves itself is dropped, unless it's pairing.
  reset();
  bringUp();
  linkState = Link::Connected;
  pollPhoneRadio();
  now += kPhoneProveMs;
  pollPhoneRadio();
  assert(drops == 1);
  reset();
  bringUp();
  gWifiAddOpen = true;
  linkState = Link::Connected;
  pollPhoneRadio();
  now += kPhoneProveMs * 2;
  pollPhoneRadio();
  assert(drops == 0);
  reset();
  bringUp();
  linkState = Link::Connected;
  command(Command::Hello, {});
  assert(answers.back() == Result::Ok && gPhoneProven);
  now += kPhoneProveMs * 2;
  pollPhoneRadio();
  assert(drops == 0);

  // Bad signature: nothing happens, and it still gets a fresh nonce.
  reset();
  bringUp();
  command(Command::Levels, {20, 20}, Take::BadAuth);
  assert(answers.back() == Result::BadAuth && gBrt == 70 && gVol == 80 && !gPhoneProven);
  command(Command::Hello, {}, Take::Bad);
  assert(answers.back() == Result::Bad);

  // Levels apply now; the panel never changes under a running orb.
  reset();
  bringUp();
  command(Command::Levels, {40, 30});
  assert(answers.back() == Result::Ok && gBrt == 40 && gVol == 30);
  assert(orbStops == 1 && orbStarts == 1 && gOrb == OrbMode::Idle);
  command(Command::Levels, {kKeepLevel, 55});
  assert(gBrt == 40 && gVol == 55 && orbStops == 1);
  command(Command::Levels, {5, 55});
  assert(answers.back() == Result::Bad && gBrt == 40);
  gScreen = Screen::Settings;
  gOrb = OrbMode::Off;
  command(Command::Levels, {60, 60});
  assert(paints == 1 && orbStops == 1);
  gSetPane = SetPane::Fw;
  command(Command::Levels, {61, 61});
  assert(paints == 1);

  // Order: applied once, stale copies accepted without effect.
  reset();
  bringUp();
  const std::vector<uint8_t> order{1, 0, 0, 0, 2, 2, 4, 'H', 'o', 'm', 'e', 5, 'P', 'h', 'o', 'n', 'e'};
  command(Command::Order, order);
  assert(answers.back() == Result::Ok && gWifiOrderRev == 2 && prefs.saved == "x");
  prefs.saved = "";
  gWifiOrderRev = 5;
  command(Command::Order, order);
  assert(answers.back() == Result::Ok && gWifiOrderRev == 5 && prefs.saved.empty());
  gWifiOrderRev = 0;
  prefs.putFails = true;
  command(Command::Order, order);
  assert(answers.back() == Result::Bad && gWifiOrderRev == 0);  // Never apply what wasn't stored.
  prefs.putFails = false;
  command(Command::Order, {1, 0});
  assert(answers.back() == Result::Bad);

  // Forget: repeatable, never the last one, and a running join pass restarts.
  reset();
  bringUp();
  command(Command::Forget, {3, 'O', 'l', 'd'});
  assert(answers.back() == Result::Ok && gWifiN == 2);
  command(Command::Forget, {3, 'O', 'l', 'd'});
  assert(answers.back() == Result::Ok && gWifiN == 2);
  assert(joins == 0);
  hasIp = false;
  passActive = true;
  command(Command::Forget, {4, 'H', 'o', 'm', 'e'});
  assert(answers.back() == Result::Ok && gWifiN == 1 && joins == 1);
  command(Command::Forget, {5, 'P', 'h', 'o', 'n', 'e'});
  assert(answers.back() == Result::LastNetwork && gWifiN == 1);
  command(Command::Forget, {9, 'x'});
  assert(answers.back() == Result::Bad);

  // Theme (fw 59): valid bytes apply, anything else is refused whole.
  reset();
  bringUp();
  command(Command::Theme, {1, 2, 255, 0, 0, 0, 0, 255, 50, 50, 50, 50, 50, 50, 50});
  assert(answers.back() == Result::Ok && themesApplied == 1);
  command(Command::Theme, {1, 1, 0, 0, 0});
  assert(answers.back() == Result::Bad && themesApplied == 1);
  command(Command::Theme, {1, 2, 255, 0, 0, 0, 0, 255, 50, 50, 50, 50, 50, 50, 101});
  assert(answers.back() == Result::Bad && themesApplied == 1);

  // Commands wait for the radio to be fully up.
  reset();
  pollPhoneRadio();
  nextCommand.command = Command::Hello;
  nextCommand.bodySize = 0;
  nextTake = Take::Ok;
  pollPhoneRadio();
  assert(answers.empty());

  puts("Actual phone radio: quiet windows, voice/OTA/sleep exclusion, bounded TLS wait, backoff, proof, levels, order, forget and theme passed");
}
'''
with tempfile.TemporaryDirectory(prefix='pebble-phone-') as tmp:
    cpp = Path(tmp, 'phone.cpp')
    cpp.write_text(fakes + state[0] + '\n'.join(functions) + tests)
    binary = str(Path(tmp, 'test'))
    subprocess.run(['clang++', '-std=c++17', '-fsanitize=address,undefined', '-I' + str(root / 'include'), str(cpp), '-o', binary], check=True)
    subprocess.run([binary], check=True)
