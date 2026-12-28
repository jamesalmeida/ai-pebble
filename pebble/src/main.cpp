#include <Arduino.h>
#include "volume_curve.h"
#include "ima_adpcm.h"
#include <atomic>
#include <memory>
#include <new>
#include "pcm_ring.h"
#include "ui_draw.h"
#include "ui_startup.h"
#include "ui_update.h"
#include "ui_talking.h"
#include "ui_ribbon.h"
#include "ui_dirty.h"
#include "ui_glass.h"
#include "mic_level.h"
#include "session_view.h"
namespace ui = pebble_ui;
#include "utter_tls.h"
#include "tls_preconnect.h"
#include "wifi_fallback.h"
#include "wifi_priority.h"
#include "ble_wifi_setup.h"
#include "mbedtls/base64.h"
#include <base64.h>
#include <math.h>
#include <sys/time.h>
#include <time.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <esp_app_desc.h>
#include <esp_ota_ops.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <driver/gpio.h>
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include <Wire.h>
#include <ESP_I2S.h>
#include "Arduino_GFX_Library.h"
#include "pebble_qspi.h"
#include "pin_config.h"
#include "XPowersLib.h"
#include "TouchDrvCSTXXX.hpp"
#include "SensorQMI8658.hpp"
#include "es7210.h"
#include "es8311.h"
#include "audio_hal.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

#ifndef FW_VERSION
#define FW_VERSION 1
#endif
#ifndef FIRMWARE_HMAC_KEY
#define FIRMWARE_HMAC_KEY ""
#endif

static const int SAMPLE_RATE = 16000;
static const int MAX_SECONDS = 12;
static const size_t MAX_SAMPLES = SAMPLE_RATE * MAX_SECONDS;

PebbleQSPI *qspiBus = new PebbleQSPI(
    LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_DataBus *bus = qspiBus;
// CO5300 MADCTL has MX/MY only — no 90° hardware rotate. Draw into a
// PSRAM canvas (logical 0°) and blit; gRot 0–3 is 0/90/180/270 CW.
Arduino_CO5300 *panel = new Arduino_CO5300(
    bus, LCD_RESET, 0, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);
Arduino_Canvas *gfx = new Arduino_Canvas(
    LCD_WIDTH, LCD_HEIGHT, panel, 0, 0, 0);

static uint8_t gRot = 1; // live canvas/touch 0–3 (0/90/180/270 CW)
static const uint8_t kRotAuto = 4;
static uint8_t gRotPref = 1; // NVS `rot`: 0–3 fixed, 4 = Auto
static bool gMute = false; // NVS `mute`; skip I2S after a successful utter
// fw 39: no live unmuted drawing; show text after playback.
// Scoped by postUtterance, including failure/cancel. No NVS or protocol change.
static bool gHoldStreamDisplay = false;
// fw 59 (James: "we never really get to see the thinking animation"): the
// stream starts well before the reply is audible, so Thinking keeps moving
// until the first successful I2S write, then the Talking text takes over.
// False only from stream start to first audio; set by the PCM worker.
static std::atomic<bool> gReplyAudible{true};
// #57 — NVS `brt` 10–100 → CO5300 0–255. `vol` 0–100 → ES8311 DAC.
// Independent of mute. Defaults match the old hardcoded awake ~180 /
// speaker 80. Apply at boot, settings/serial, and once from utter
// META extras (#58). Never write NVS or I2C volume from playPcm /
// first AUDIO.
static const uint8_t kBrtMin = 10;
static const uint8_t kBrtMax = 100;
static const uint8_t kBrtDefault = 70;
static const uint8_t kVolMax = 100;
static const uint8_t kVolDefault = 80;
static const uint8_t kLevelStep = 10;
static uint8_t gBrt = kBrtDefault;
static uint8_t gVol = kVolDefault;
// #60 / fw 29 — NVS `idleSec` uint16 seconds. 0 = off.
// Discrete presets only (not a 0–60 min ±5 stepper):
//   30s, 1m, 2m, 5m, 10m, 15m, off
// Default 300 (5m) matches the old default-minutes intent.
// Old NVS `idle` was uint8 minutes 0–60 — migrate once to nearest
// preset (0 stays off). Same enterSleep as short PWR. Reset gIdleAt
// on real user activity only (touch / BOOT / PWR / settings / Replay
// / last-reply after play) — not bat / Wi-Fi / IMU. Do not
// enterSleep when playback ends.
static const uint16_t kIdlePresets[] = {30, 60, 120, 300, 600, 900};
static const uint8_t kIdlePresetN = 6;
static const uint16_t kIdleDefaultSec = 300;
static uint16_t gIdleSec = kIdleDefaultSec;
static uint32_t gIdleAt = 0;
static es8311_handle_t gEs = nullptr;
static bool gAsleep = false;

static void noteIdleActivity() { gIdleAt = millis(); }

// fw 60 / #144 (James: worth it, it costs nothing in use). The prebuilt
// Arduino libraries have no automatic frequency scaling (CONFIG_PM_ENABLE is
// off), so the loop switches explicitly: 240 MHz for anything the user is
// waiting on and for 3 s after any touch / button / settings activity, 160 MHz
// when the awake puck just sits on a still face (last reply, settings). Any
// animation keeps 240: on hardware a 5-colour theme's idle ribbon took ~70 ms
// a frame at 160 (9 fps, visibly choppier) vs ~50 ms at 240, and while it
// draws the CPU is busy anyway, so 160 saved little. 160 and 240 share the 480 MHz PLL and
// the APB stays at 80 MHz, so the switch is a divider change: Wi-Fi, I2S, the
// panel's QSPI and serial are unaffected. Loop task only.
static const uint32_t kCpuFullMhz = 240, kCpuIdleMhz = 160, kCpuBusyHoldMs = 3000;
static uint32_t gCpuMhz = kCpuFullMhz, gCpuSwitches = 0;
static void setCpuMhz(uint32_t mhz) {
  if (gCpuMhz == mhz) return;
  if (setCpuFrequencyMhz(mhz)) { gCpuMhz = mhz; ++gCpuSwitches; }
}
static void cpuFull() { setCpuMhz(kCpuFullMhz); }

static void present() { gfx->flush(); }

static uint8_t panelBright() {
  const uint16_t v = ((uint16_t)gBrt * 255u + 50u) / 100u;
  return v > 255 ? 255 : (uint8_t)v;
}

static TaskHandle_t gOrbTask = nullptr;
static std::atomic<bool> gBrightPending{false};

// Awake faces only. Sleep-off and #52 charge chrome set their own
// levels. Serial BRT while asleep still persists NVS.
// The orb task owns the panel bus while it runs: a write from any other task
// lands inside its frame flush and panics in spi_master, so hand the change over.
static void applyBright() {
  if (gAsleep) return;
  if (gOrbTask != nullptr && xTaskGetCurrentTaskHandle() != gOrbTask) {
    gBrightPending = true;
    return;
  }
  panel->setBrightness(panelBright());
}

I2SClass i2s;
Preferences prefs;
int16_t *pcm = nullptr;

XPowersPMU gPmu;
static bool gPmuOk = false;
TouchDrvCST92xx gTouch;
static bool gTouchOk = false;
SensorQMI8658 gImu;
static bool gImuOk = false;

String gToken, gSite;

static const int MAX_WIFI = 16;
struct WifiNet {
  String ssid;
  String pass;
};
static WifiNet gWifi[MAX_WIFI];
static int gWifiN = 0;
static uint32_t gWifiOrderRev = 0;

enum class Face { Idle, Listening, Thinking, Talking, Error, Setup };

void show(Face face, const char *label) {
  uint16_t color = RGB565_NAVY;
  switch (face) {
    case Face::Idle:
      color = RGB565_NAVY;
      break;
    case Face::Listening:
      color = RGB565_RED;
      break;
    case Face::Thinking:
      color = RGB565_ORANGE;
      break;
    case Face::Talking:
      color = RGB565_DARKGREEN;
      break;
    case Face::Error:
      color = RGB565_MAROON;
      break;
    case Face::Setup:
      color = RGB565_PURPLE;
      break;
  }
  // Round AMOLED already clips to a circle. fillCircle() uses odd windows;
  // CO5300 ignores/shifts those and the face looks torn.
  gfx->fillScreen(color);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setTextSize(4);
  int16_t x1, y1;
  uint16_t tw, th;
  gfx->getTextBounds(label, 0, 0, &x1, &y1, &tw, &th);
  int16_t x = ((LCD_WIDTH - (int16_t)tw) / 2) & ~1;
  int16_t y = ((LCD_HEIGHT - (int16_t)th) / 2) & ~1;
  gfx->setCursor(x, y);
  gfx->print(label);
  present();
}

// CO5300: x, y, w, h must all be even or the panel tears.
static void fillEven(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
  x &= ~1;
  y &= ~1;
  w &= ~1;
  h &= ~1;
  if (w < 2) w = 2;
  if (h < 2) h = 2;
  gfx->fillRect(x, y, w, h, c);
}

// Filled disc via even 2 px scanlines. fillCircle() uses odd windows
// and tears the CO5300 — never call it. r and the center are forced
// even; each span is [cx-hw, cx+hw) × [cy+dy, cy+dy+2) with even hw.
static void fillEvenDisc(int16_t cx, int16_t cy, int16_t r, uint16_t color) {
  cx &= ~1;
  cy &= ~1;
  r &= ~1;
  if (r < 4) r = 4;
  const int32_t r2 = (int32_t)r * r;
  for (int16_t dy = -r; dy < r; dy += 2) {
    const int16_t yMid = dy + 1;
    const int32_t rem = r2 - (int32_t)yMid * yMid;
    if (rem <= 0) continue;
    int16_t hw = (int16_t)sqrtf((float)rem);
    hw &= ~1;
    if (hw < 2) continue;
    fillEven(cx - hw, cy + dy, hw * 2, 2, color);
  }
}

// Capsule: even end-caps via fillEvenDisc + even mid rect. Never fillCircle.
static void fillEvenPill(int16_t x, int16_t y, int16_t w, int16_t h,
                         uint16_t color) {
  x &= ~1;
  y &= ~1;
  w &= ~1;
  h &= ~1;
  if (w < 8 || h < 8) return;
  const int16_t r = (h / 2) & ~1;
  fillEvenDisc(x + r, y + r, r, color);
  fillEvenDisc(x + w - r, y + r, r, color);
  const int16_t midW = w - 2 * r;
  if (midW >= 2) fillEven(x + r, y, midW, h, color);
}

// #59 — low-battery warn (≤15%) + critical sleep (≤5%). Charging
// clears. Sticky flags with a little hysteresis so a coarse AXP
// gauge does not flicker the chrome.
static const int8_t kBatWarnPct = 15;
static const int8_t kBatCritPct = 5;
static const int8_t kBatWarnClearPct = 18;
static const int8_t kBatCritClearPct = 8;
static const uint32_t kCritGraceMs = 20000;
static const size_t kCritStoryBytes = (size_t)16000 * 2 * 8;
static volatile bool gOtaBusy = false;
static volatile bool gBatWarn = false;
static volatile bool gBatCrit = false;
static uint32_t gCritGraceUntil = 0;
static void drawLowWarnChrome();
// #89 puck — META `rtt` 1 paints an on-glass timer from
// PTT release (end of hold-to-talk / utter send begins)
// until the first successful I2S write (playPcm / to-ear).
// fw 35: not button-down / hold start. 0 / absent = off.
// Not first AUDIO TCP enqueue and not server META. Cached
// from the last META so think of the next turn can paint
// before this turn's META. No NVS. App owns the desk toggle.
// fw 31/33: when THIS utter's META had rtt:1 and playPcm set
// gRttLastMs, POST /v1/latency after stream END (off the hot path).
// fw 34: optional META `tid` (opaque ≤32) echoed on that POST.
static const size_t kTidMax = 32;
static volatile bool gRtt = false;
static volatile bool gRttThisUtter = false;
static volatile bool gRttHaveMs = false;
static volatile bool gLatencyPending = false;
// fw 60: the report runs on its own short task so BOOT answers at once after a
// reply. True from spawn until the task's last line; finishLatencyReport() joins.
static std::atomic<bool> gLatencyBusy{false};
static void finishLatencyReport();
static volatile uint32_t gRttStartMs = 0;
static volatile uint32_t gRttHoldMs = 0;
static volatile uint32_t gRttLastMs = 0;
static volatile uint32_t gLatencyPendingMs = 0;
static char gRttTid[kTidMax + 1];
static char gLatencyPendingTid[kTidMax + 1];
static void drawRttChrome();
static void startRttClock();
static void stopRttClock();
static void pollLatencyReport();
static void applyMetaTid(const String &json, bool rttOn);

enum class OrbMode : uint8_t { Off, Idle, Listening, Thinking, Startup, Talking, Reply };
static volatile OrbMode gOrb = OrbMode::Off;

// Motion and last-presented state have one owner: the existing core0 orb task.
// No main-task animation waits; Idle→Listening→Thinking preserves phase/speed.
static pebble_motion::Motion gOrbMotion, gPresentedMotion;
static bool gOrbMotionInitialized=false, gPresentedOrb=false;
static OrbMode gRenderingMode=OrbMode::Off;
// fw 60 / #142 (James): the ribbon keeps moving while the reply plays and the
// finished text shows when it ends; if that ever starves the speaker, the turn
// falls back to the fw 59 live text. Orb task owns everything here except
// gTalkRibbonPref (loop: NVS talkRib, serial TALKRIB) and the summary, which
// the loop reads only after stopOrb() has joined the orb task.
static bool gTalkRibbonPref = true;
static bool gTalkRibbonOn = false, gTalkRibbonStarted = false;
static uint32_t gTalkRibbonId = 0;
static const char *gTalkRibbonEnd = nullptr;  // static literal: why it stopped
static uint32_t gTalkRibbonFrames = 0, gTalkRibbonMaxUs = 0, gTalkRibbonHolds = 0, gTalkRibbonLastUs = 0;
// Underruns already counted when the ribbon drew its first Talking frame: a
// network gap at the very start of the reply is not the ribbon's doing.
static uint32_t gTalkRibbonUnderBase = 0;
static const uint32_t kTalkRibbonFrameMs = 20;  // ~50 fps liquid-glass talking, drawing included
// Reply loudness (0..1000) from the PCM worker, one store per 16 ms chunk.
static std::atomic<uint16_t> gReplyLevel{0};
static bool orbitalFrameActive() {
  if (gHoldStreamDisplay) {
    if (gRenderingMode==OrbMode::Talking)
      return gOrb==OrbMode::Talking && gReplyAudible.load() && gTalkRibbonOn;
    return gRenderingMode==OrbMode::Thinking && (gOrb==OrbMode::Thinking || gOrb==OrbMode::Talking) &&
           !gReplyAudible.load();
  }
  return gOrb==gRenderingMode;
}

// fw 59 ribbon orb (James: the look from his reference video, themed from the
// app). Only the orb task reads gRibbonTheme/gRibbonMotion. The loop task (BLE,
// META, NVS) hands over a new theme through gRibbonNext under a tiny critical
// section; the orb picks it up at the start of its next frame. The capture
// loop publishes one loudness number (gMicLevel, 0..1000) and never waits.
static pebble_ribbon::Theme gRibbonTheme, gRibbonNext, gRibbonSaved;
static std::atomic<bool> gRibbonPending{false};
static portMUX_TYPE gRibbonMux = portMUX_INITIALIZER_UNLOCKED;
static pebble_ribbon::Renderer *gRibbonRenderer = nullptr;
static bool gRibbonUnavailable = false;
static pebble_ribbon::Motion gRibbonMotion;
static std::atomic<uint16_t> gMicLevel{0};
static std::atomic<uint32_t> gRibbonMaxUs{0}, gRibbonSumMs{0}, gRibbonFrames{0};

static void queueRibbonTheme(const pebble_ribbon::Theme &t) {
  portENTER_CRITICAL(&gRibbonMux);
  gRibbonNext = t;
  portEXIT_CRITICAL(&gRibbonMux);
  gRibbonPending.store(true);
}
static void takeRibbonTheme() {
  if (!gRibbonPending.exchange(false)) return;
  portENTER_CRITICAL(&gRibbonMux);
  gRibbonTheme = gRibbonNext;
  portEXIT_CRITICAL(&gRibbonMux);
}
// ~15 KB of tables and one column of scratch, kept in PSRAM so internal RAM
// stays free for TLS and Bluetooth. Allocation failure falls back to the orbit.
static pebble_ribbon::Renderer *ribbonRenderer() {
  if (gRibbonRenderer || gRibbonUnavailable) return gRibbonRenderer;
  void *mem = heap_caps_malloc(sizeof(pebble_ribbon::Renderer), MALLOC_CAP_SPIRAM);
  if (!mem) {
    gRibbonUnavailable = true;
    Serial.println("ribbon renderer alloc failed; orbit instead");
    return nullptr;
  }
  gRibbonRenderer = new (mem) pebble_ribbon::Renderer();
  gRibbonRenderer->clock = [] { return (uint32_t)esp_cpu_get_cycle_count(); };
  return gRibbonRenderer;
}
static pebble_motion::State visualState(OrbMode mode) {
  using S=pebble_motion::State;
  return mode==OrbMode::Startup?S::Startup:mode==OrbMode::Listening?S::Listening:
         mode==OrbMode::Thinking?S::Thinking:mode==OrbMode::Talking?S::Talking:S::Idle;
}
static int orbChromeKey(OrbMode mode);
static bool gPrismActive = false;
static uint32_t gPrismMs = 0;
static int32_t gPrismHandoffMs = -1;

// fw 62 liquid-glass engine (PSRAM renderer + 434 KB static bgFb; hot polar &
// bezel LUTs live in internal SRAM via pebble_glass::glassHot()).
static pebble_glass::GlassRenderer *gGlassRenderer = nullptr;
static uint16_t *gGlassBgFb = nullptr;
static bool gGlassUnavailable = false;
static pebble_dirty::DirtyTracker gGlassDirty;
static std::atomic<bool> gGlassForceFull{true};
static std::atomic<bool> gGlassRippleReq{false};
static std::atomic<uint32_t> gGlassCancelAtMs{0};
static std::atomic<uint32_t> gGlassConfirmAtMs{0};
static float gGlassTimeSec = 0.0f;
static bool gGlassRippleActive = false;
static float gGlassRippleStartSec = 0.0f;
static int gGlassCaptionKey = -999;
static std::atomic<uint32_t> gGlassFrames{0}, gGlassMaxUs{0};
static std::atomic<uint64_t> gGlassPrepUsSum{0}, gGlassRenderUsSum{0}, gGlassFlushUsSum{0}, gGlassDirtyPctSum{0};
static std::atomic<uint32_t> gGlassWindowStartMs{0};

static pebble_glass::GlassRenderer *glassRenderer() {
  if (gGlassRenderer || gGlassUnavailable) return gGlassRenderer;
  void *rmem = heap_caps_malloc(sizeof(pebble_glass::GlassRenderer), MALLOC_CAP_SPIRAM);
  uint16_t *bg = static_cast<uint16_t *>(
      heap_caps_calloc(size_t(LCD_WIDTH) * size_t(LCD_HEIGHT), sizeof(uint16_t), MALLOC_CAP_SPIRAM));
  if (!rmem || !bg) {
    if (rmem) heap_caps_free(rmem);
    if (bg) heap_caps_free(bg);
    gGlassUnavailable = true;
    Serial.println("glass renderer alloc failed; ribbon fallback");
    return nullptr;
  }
  gGlassRenderer = new (rmem) pebble_glass::GlassRenderer();
  gGlassBgFb = bg;
  gGlassDirty.reset();
  return gGlassRenderer;
}

static void flushNativeRect(const pebble_dirty::Rect &nr) {
  uint16_t *fb = gfx->getFramebuffer();
  panel->startWrite();
  panel->writeAddrWindow(nr.x, nr.y, nr.w, nr.h);
  qspiBus->writeNativeRectPixels(fb, LCD_WIDTH, nr.x, nr.y, nr.w, nr.h);
  panel->endWrite();
}

// Send only logical rows [top, bottom) of the canvas to the panel using async
// ping-pong DMA + PIE SIMD byte-swapping (eliminates 466-call rot 90 penalty).
static void flushRows(int top, int bottom) {
  top = std::max(0, top) & ~1;
  bottom = std::min<int>(LCD_HEIGHT, (bottom + 1) & ~1);
  if (bottom <= top) return;
  const pebble_talking::Patch r(nullptr, 0, top, LCD_WIDTH, bottom - top, gRot);
  flushNativeRect({r.nx, r.ny, r.nw, r.nh});
}

// Draw a filled circle into logical 0-deg RGB565 bgFb (for Reply transport disc).
static void bgFillDisc(uint16_t *bg, int cx, int cy, int rad, uint16_t color) {
  const int r2 = rad * rad;
  for (int dy = -rad; dy <= rad; ++dy) {
    const int y = cy + dy;
    if (y < 0 || y >= LCD_HEIGHT) continue;
    uint16_t *row = bg + y * LCD_WIDTH;
    for (int dx = -rad; dx <= rad; ++dx) {
      const int x = cx + dx;
      if (x < 0 || x >= LCD_WIDTH) continue;
      if (dx * dx + dy * dy <= r2) row[x] = color;
    }
  }
}

static void bgFillRect(uint16_t *bg, int x0, int y0, int w, int h, uint16_t color) {
  for (int y = std::max(0, y0); y < std::min<int>(LCD_HEIGHT, y0 + h); ++y) {
    uint16_t *row = bg + y * LCD_WIDTH;
    for (int x = std::max(0, x0); x < std::min<int>(LCD_WIDTH, x0 + w); ++x) row[x] = color;
  }
}

static void bgDrawPlayTriangle(uint16_t *bg, int cx, int cy, uint16_t color) {
  for (int dy = -11; dy <= 11; ++dy) {
    const int span = (20 * (12 - std::abs(dy))) / 12;
    bgFillRect(bg, cx - 7, cy + dy, std::max(2, span), 1, color);
  }
}

static void updateGlassOrbCaption(OrbMode mode, const pebble_ribbon::PrismPose *prism, int chromeKey) {
  if (!gGlassBgFb || !gGlassRenderer || mode == OrbMode::Reply) return;
  const int capKey = (int(mode) << 16) ^ (chromeKey & 0x7FFF) ^
                     (prism ? (prism->hold > 0.5f ? 0x8000 : 0x4000) : 0);
  if (capKey == gGlassCaptionKey && !gGlassForceFull.load()) return;

  // Fast path: only the RTT timer ticked (same mode) — repaint only the tiny top pill!
  const bool rttOnly = ((capKey >> 16) == (gGlassCaptionKey >> 16)) && (chromeKey >= 1000) &&
                       !gGlassForceFull.load() && !prism;
  gGlassCaptionKey = capKey;
  if (rttOnly) {
    for (int y = 52; y < 96; ++y) {
      std::memset(gGlassBgFb + y * LCD_WIDTH + 150, 0, size_t(166) * sizeof(uint16_t));
    }
    const uint32_t ms = gRttStartMs ? (millis() - gRttStartMs) : gRttHoldMs;
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1fs", ms / 1000.0f);
    const int rw = pebble_glass::textWidth4(buf, pebble_glass::fontCaption);
    pebble_glass::drawText4(gGlassBgFb, buf, (LCD_WIDTH - rw) / 2, 62,
                            pebble_glass::fontCaption, 145, 170, 185, 220);
    gGlassRenderer->rebuildBgMask(gGlassBgFb);
    gGlassDirty.markOnceRect(150, 52, 316, 96);
    return;
  }

  std::memset(gGlassBgFb, 0, size_t(LCD_WIDTH) * size_t(LCD_HEIGHT) * sizeof(uint16_t));

  const char *caption = nullptr;
  const char *sub = nullptr;
  if (prism) {
    caption = prism->hold > 0.5f ? "Hold to talk" : "Starting up";
  } else if (mode == OrbMode::Startup) {
    caption = "Starting up";
  } else if (mode == OrbMode::Idle) {
    caption = "Hold to talk";
  } else if (mode == OrbMode::Listening) {
    caption = "Listening";
    sub = "Release to send";
  } else if (mode == OrbMode::Thinking) {
    caption = "Let's find out";
  } else if (mode == OrbMode::Talking) {
    caption = "Speaking";
  }
  if (caption) {
    const int tw = pebble_glass::textWidth4(caption, pebble_glass::fontCaption);
    pebble_glass::drawText4(gGlassBgFb, caption, (LCD_WIDTH - tw) / 2, 356,
                            pebble_glass::fontCaption, 175, 194, 206, 225);
  }
  if (sub) {
    const int sw = pebble_glass::textWidth4(sub, pebble_glass::fontCaption);
    pebble_glass::drawText4(gGlassBgFb, sub, (LCD_WIDTH - sw) / 2, 386,
                            pebble_glass::fontCaption, 130, 148, 160, 190);
  }
  if (mode == OrbMode::Idle && gBatWarn) {
    const char *low = "Low battery";
    const int lw = pebble_glass::textWidth4(low, pebble_glass::fontCaption);
    pebble_glass::drawText4(gGlassBgFb, low, (LCD_WIDTH - lw) / 2, 62,
                            pebble_glass::fontCaption, 240, 185, 105, 235);
  } else if (mode != OrbMode::Idle && mode != OrbMode::Talking && gRtt &&
             (gRttStartMs || gRttHoldMs)) {
    const uint32_t ms = gRttStartMs ? (millis() - gRttStartMs) : gRttHoldMs;
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1fs", ms / 1000.0f);
    const int rw = pebble_glass::textWidth4(buf, pebble_glass::fontCaption);
    pebble_glass::drawText4(gGlassBgFb, buf, (LCD_WIDTH - rw) / 2, 62,
                            pebble_glass::fontCaption, 145, 170, 185, 220);
  }
  gGlassRenderer->rebuildBgMask(gGlassBgFb);
  gGlassDirty.markOnceRect(60, 48, LCD_WIDTH - 60, LCD_HEIGHT - 48);
}

static bool drawGlassOrbFrame(OrbMode mode, uint32_t elapsedMs) {
  pebble_glass::GlassRenderer *glass = glassRenderer();
  if (!glass) return false;
  if (!orbitalFrameActive()) return true;

  const uint32_t stepMs = std::min<uint32_t>(elapsedMs, 100u);
  const float dt = float(stepMs) / 1000.0f;
  gGlassTimeSec += dt;
  if (gGlassTimeSec > 3600.0f) gGlassTimeSec -= 3600.0f;

  // Prism startup handoff state (kept compatible with existing setup readiness).
  if (mode == OrbMode::Startup) {
    if (!gPrismActive) { gPrismActive = true; gPrismMs = 0; gPrismHandoffMs = -1; }
    else gPrismMs += stepMs;
  } else if (gPrismActive) {
    if (mode != OrbMode::Idle) gPrismActive = false;
    else { gPrismMs += stepMs; gPrismHandoffMs = gPrismHandoffMs < 0 ? 0 : gPrismHandoffMs + int32_t(stepMs); }
  }
  pebble_ribbon::PrismPose prism{};
  if (gPrismActive) {
    prism = pebble_ribbon::prismPose(gPrismMs / 1000.0f, gPrismHandoffMs < 0 ? -1.0f : gPrismHandoffMs / 1000.0f);
    if (prism.done) gPrismActive = false;
  }

  using RS = pebble_ribbon::State;
  const RS rs = mode == OrbMode::Listening ? RS::Listening
              : mode == OrbMode::Thinking  ? RS::Thinking
              : mode == OrbMode::Talking   ? RS::Talking
                                           : RS::Idle;
  const uint16_t voice = mode == OrbMode::Talking ? gReplyLevel.load()
                       : mode == OrbMode::Listening ? gMicLevel.load()
                                                    : 0;
  gRibbonMotion.advance(stepMs, rs, gRibbonTheme, voice / 1000.0f);

  const bool forceFull = !gPresentedOrb || gGlassForceFull.exchange(false);
  if (forceFull) {
    gGlassDirty.reset();
    gGlassCaptionKey = -999;
  }
  gGlassDirty.beginFrame();

  const int chromeKey = orbChromeKey(mode);
  if (mode != OrbMode::Reply) {
    updateGlassOrbCaption(mode, gPrismActive ? &prism : nullptr, chromeKey);
  }

  // Trigger radial refractive shockwave when requested (e.g. Reply reveal).
  if (gGlassRippleReq.exchange(false)) {
    gGlassRippleActive = true;
    gGlassRippleStartSec = gGlassTimeSec;
  }

  pebble_glass::FrameState st;
  st.timeSec = gGlassTimeSec;
  st.theme = gRibbonTheme;
  st.bezelAlpha = 1.0f;
  st.bezelIntensity = 1.0f;
  st.bezelSpeed = 1.0f;
  st.bezelWidth = 1.0f;
  st.textOpacity = 1.0f;
  st.wavePhase = gRibbonMotion.phase;
  st.waveRipple = gRibbonMotion.ripple;
  st.voiceLevel = gRibbonMotion.level;

  switch (mode) {
    case OrbMode::Startup:
      st.mode = pebble_glass::Mode::Idle;
      st.waveAlpha = 0.65f + 0.25f * prism.bright;
      st.bezelAlpha = 0.45f + 0.55f * prism.spread;
      st.bezelIntensity = 0.85f;
      st.bezelWidth = 0.82f;
      break;
    case OrbMode::Idle:
      st.mode = pebble_glass::Mode::Idle;
      st.waveAlpha = gPrismActive ? (0.65f + 0.35f * prism.spread) : 0.78f;
      st.voiceLevel = 0.08f + 0.06f * std::sin(gGlassTimeSec * 1.4f);
      st.bezelIntensity = 0.86f;
      st.bezelWidth = 0.88f;
      break;
    case OrbMode::Listening:
      st.mode = pebble_glass::Mode::Listening;
      st.waveAlpha = 1.0f;
      st.bezelIntensity = 0.96f + 0.35f * gRibbonMotion.level;
      st.bezelWidth = 0.95f + 0.22f * gRibbonMotion.level;
      st.bezelSpeed = 1.15f;
      break;
    case OrbMode::Thinking:
      st.mode = pebble_glass::Mode::Thinking;
      st.waveAlpha = 0.92f;
      st.voiceLevel = 0.30f + 0.22f * std::sin(gGlassTimeSec * 4.2f);
      st.bezelIntensity = 1.15f;
      st.bezelSpeed = 2.4f;
      st.bezelWidth = 1.08f;
      break;
    case OrbMode::Talking:
      st.mode = pebble_glass::Mode::Listening;
      st.waveAlpha = 1.0f;
      st.bezelIntensity = 0.95f + 0.32f * gRibbonMotion.level;
      st.bezelWidth = 0.92f + 0.20f * gRibbonMotion.level;
      st.bezelSpeed = 1.05f;
      break;
    case OrbMode::Reply:
      st.mode = pebble_glass::Mode::Reply;
      st.waveAlpha = 0.0f;
      st.bezelIntensity = 0.98f;
      st.bezelWidth = 0.98f;
      st.bezelSpeed = 0.95f;
      break;
    default:
      break;
  }

  // Active radial RGB-dispersed refractive shockwave (0.72 s ease-out sweep).
  if (gGlassRippleActive) {
    const float u = (gGlassTimeSec - gGlassRippleStartSec) / 0.72f;
    if (u >= 1.0f || u < 0.0f) {
      gGlassRippleActive = false;
    } else {
      const float inv = 1.0f - u;
      const float eased = 1.0f - inv * inv * inv;
      st.rippleActive = true;
      st.rippleRadius = eased * 246.0f;
      st.rippleWidth = 34.0f;
      st.rippleStrength = 17.0f * (1.0f - 0.28f * u);
      st.rippleCaustic = 1.10f * (1.0f - 0.35f * u);
    }
  }

  // Transient crimson cancel cue (0.65 s smooth rise + fade).
  const uint32_t cancelAt = gGlassCancelAtMs.load();
  if (cancelAt) {
    const uint32_t age = millis() - cancelAt;
    if (age < 650u) {
      const float u = float(age) / 650.0f;
      st.cancelMix = u < 0.25f ? (u / 0.25f) : (1.0f - (u - 0.25f) / 0.75f);
    } else {
      gGlassCancelAtMs.store(0);
    }
  }
  // Transient emerald confirm cue (0.75 s smooth rise + fade).
  const uint32_t confirmAt = gGlassConfirmAtMs.load();
  if (confirmAt) {
    const uint32_t age = millis() - confirmAt;
    if (age < 750u) {
      const float u = float(age) / 750.0f;
      st.confirmMix = u < 0.22f ? (u / 0.22f) : (1.0f - (u - 0.22f) / 0.78f);
    } else {
      gGlassConfirmAtMs.store(0);
    }
  }

  const uint32_t t0 = micros();
  glass->prepareFrame(st, gGlassDirty);
  gGlassDirty.finalize();
  const uint32_t prepUs = micros() - t0;

  // Zero-PSRAM-write overlapped async DMA pipeline: render span N directly into
  // internal-SRAM big-endian DMA buffer `_buf[slot]` while QSPI DMA transmits
  // span N-1 out of `_buf[slot ^ 1]` in parallel!
  uint32_t renderUs = 0, flushUs = 0;
  bool aborted = false;
  panel->startWrite();
  const pebble_dirty::FrameStats stats = gGlassDirty.forEachSpan([&](const pebble_dirty::Rect &lr) {
    if (aborted) return;
    if (!orbitalFrameActive()) { aborted = true; return; }
    const uint32_t r0 = micros();
    uint16_t *tileBuf = qspiBus->acquireTileBuffer();
    glass->renderNativeTileBE(tileBuf, gRot, gGlassBgFb, lr);
    const uint32_t r1 = micros();
    renderUs += (r1 - r0);
    if (!orbitalFrameActive()) { aborted = true; return; }
    const pebble_dirty::Rect nr = pebble_dirty::toNative(lr, gRot);
    qspiBus->submitTileAsync(panel, nr.x, nr.y, nr.w, nr.h);
    flushUs += (micros() - r1);
  }, int(PebbleQSPI::kChunkPixels), gRot);
  const uint32_t f0 = micros();
  qspiBus->finishAsync();
  panel->endWrite();
  flushUs += (micros() - f0);

  if (aborted) {
    gPresentedOrb = false;
    gGlassForceFull.store(true);
    return true;
  }

  const uint32_t totalUs = micros() - t0;
  if (gGlassWindowStartMs.load() == 0) gGlassWindowStartMs.store(millis());
  gGlassFrames.fetch_add(1);
  gGlassPrepUsSum.fetch_add(prepUs);
  gGlassRenderUsSum.fetch_add(renderUs);
  gGlassFlushUsSum.fetch_add(flushUs);
  gGlassDirtyPctSum.fetch_add(uint32_t(stats.dirtyPct + 0.5f));
  uint32_t prevMax = gGlassMaxUs.load();
  if (totalUs > prevMax) gGlassMaxUs.store(totalUs);

  // Keep existing ribbon telemetry populated so VER / PLAYTEST stay familiar.
  if (renderUs > gRibbonMaxUs.load()) gRibbonMaxUs.store(renderUs);
  gRibbonSumMs.fetch_add(renderUs / 1000);
  gRibbonFrames.fetch_add(1);

  gPresentedMotion = gOrbMotion;
  gPresentedOrb = true;
  return true;
}

// fw 59: the ribbon covers a band of rows. When nothing else on the face is
// changing, clear and resend just last frame's band plus this one's (about a
// third of the screen) instead of all 434 KB, which took 58 ms per frame over
// QSPI. Fades, the startup reveal, the debug timer, a battery-pill change or
// a fresh face (anything drew over the canvas) take the full path.
static int gRibbonPrevTop = 0, gRibbonPrevBottom = 0, gRibbonChromeKey = -2;

static bool drawRibbonCaptions(const pebble_ribbon::PrismPose *prism) {
  if (!prism) return ui::orbitalCaptions(*gfx,gOrbMotion,orbitalFrameActive);
  if (prism->starting > 0.005f) ui::center(*gfx,"Starting up",372,ui::label,ui::fade(ui::muted,prism->starting));
  if (prism->hold > 0.005f) ui::center(*gfx,"Hold to talk",372,ui::label,ui::fade(ui::muted,prism->hold));
  return orbitalFrameActive();
}
static void drawOrbitalFrame(OrbMode mode, uint32_t elapsedMs) {
  gRenderingMode=mode;
  if(!orbitalFrameActive()) return;
  if (drawGlassOrbFrame(mode, elapsedMs)) return;
  pebble_ribbon::Renderer *ribbon=ribbonRenderer();
  if(!ribbon) {
    if(!ui::orbital(*gfx,gOrbMotion,orbitalFrameActive)) return;
    if(mode==OrbMode::Idle) drawLowWarnChrome(); else drawRttChrome();
    if(orbitalFrameActive()) { present(); gPresentedMotion=gOrbMotion; gPresentedOrb=true; }
    return;
  }
  using RS=pebble_ribbon::State;
  const RS rs=mode==OrbMode::Listening?RS::Listening:mode==OrbMode::Thinking?RS::Thinking:
              mode==OrbMode::Talking?RS::Talking:RS::Idle;
  // Prism startup clock: waiting while Startup, then the hand-off in Idle.
  const uint32_t step=std::min<uint32_t>(elapsedMs,200);
  if(mode==OrbMode::Startup) {
    if(!gPrismActive) { gPrismActive=true; gPrismMs=0; gPrismHandoffMs=-1; }
    else gPrismMs+=step;
  } else if(gPrismActive) {
    if(mode!=OrbMode::Idle) gPrismActive=false;  // a question started: no waiting on looks
    else { gPrismMs+=step; gPrismHandoffMs=gPrismHandoffMs<0?0:gPrismHandoffMs+int32_t(step); }
  }
  pebble_ribbon::PrismPose prism{};
  if(gPrismActive) {
    prism=pebble_ribbon::prismPose(gPrismMs/1000.0f,gPrismHandoffMs<0?-1.0f:gPrismHandoffMs/1000.0f);
    if(prism.done) gPrismActive=false;
  }
  const uint16_t voice=mode==OrbMode::Talking?gReplyLevel.load():gMicLevel.load();
  gRibbonMotion.advance(elapsedMs,rs,gRibbonTheme,voice/1000.0f);
  if(gPrismActive) {
    gRibbonMotion.amp=prism.amp; gRibbonMotion.bright=prism.bright; gRibbonMotion.spread=prism.spread;
    gRibbonMotion.speed=prism.speed; gRibbonMotion.fanBase=prism.fanBase; gRibbonMotion.lineLen=prism.lineLen;
  } else {
    gRibbonMotion.fanBase=1.5f; gRibbonMotion.lineLen=2.0f;
  }
  const pebble_ribbon::PrismPose *captions=gPrismActive?&prism:nullptr;
  bool settled=gOrbMotion.reveal()>0.999f && !(captions && captions->starting>0.001f && captions->hold>0.001f);
  for(float w:gOrbMotion.labels) settled=settled && (w<0.002f || w>0.998f);
  const int chromeKey=orbChromeKey(mode);
  const bool full=!gPresentedOrb || !settled || chromeKey!=gRibbonChromeKey || chromeKey>=1000;
  uint16_t *fb=gfx->getFramebuffer();
  if(full) gfx->fillScreen(RGB565_BLACK);
  else pebble_ribbon::Renderer::clearRows(fb,gRot,gRibbonPrevTop,gRibbonPrevBottom);
  const uint32_t started=micros();
  if(!ribbon->render(fb,gRot,gRibbonTheme,gRibbonMotion,gOrbMotion.reveal(),orbitalFrameActive)) {
    gPresentedOrb=false;  // canvas is half-drawn; next frame starts clean
    return;
  }
  const uint32_t us=micros()-started;
  if(us>gRibbonMaxUs.load()) gRibbonMaxUs.store(us);
  gRibbonSumMs.fetch_add(us/1000); gRibbonFrames.fetch_add(1);
  // Captions and chrome sit over the ribbon; redraw them every frame (they are
  // identical when settled, and the band clear may have cut into them).
  if(!drawRibbonCaptions(captions)) { gPresentedOrb=false; return; }
  // No debug timer while Talking: it has stopped, and it would force full frames.
  if(mode==OrbMode::Idle) drawLowWarnChrome(); else if(mode!=OrbMode::Talking) drawRttChrome();
  if(!orbitalFrameActive()) { gPresentedOrb=false; return; }
  if(full) present();
  else flushRows(std::min(gRibbonPrevTop,ribbon->top),std::max(gRibbonPrevBottom,ribbon->bottom));
  gRibbonPrevTop=ribbon->top; gRibbonPrevBottom=ribbon->bottom; gRibbonChromeKey=chromeKey;
  gPresentedMotion=gOrbMotion; gPresentedOrb=true;
}
// Initial boot fallback before task creation; no animation wait or readiness timer.
static void drawStartupFrame(uint32_t) {
  // fw 59: the Prism startup begins as an empty glass with its caption.
  gfx->fillScreen(RGB565_BLACK);
  ui::center(*gfx,"Starting up",372,ui::label,ui::muted);
  present();
}
static uint32_t drawTalkingTurn(uint32_t elapsedMs);
static void orbTask(void *) {
  uint32_t previous=millis();
  if(!gOrbMotionInitialized) {
    gOrbMotion.settle(visualState(gOrb)); gOrbMotionInitialized=true;
  }
  while(gOrb!=OrbMode::Off) {
    if(gBrightPending.exchange(false)) applyBright();
    takeRibbonTheme();
    const uint32_t frameStart=millis(),elapsedMs=frameStart-previous;
    previous=frameStart;
    const OrbMode mode=gOrb;
    if(mode==OrbMode::Off) break;
    uint32_t talkingPause=125;
    // Until the reply is audible, a Talking turn still shows Thinking.
    const bool talking=mode==OrbMode::Talking && gReplyAudible.load();
    const OrbMode visual=mode==OrbMode::Talking && !talking?OrbMode::Thinking:mode;
    if(talking) {
      talkingPause=drawTalkingTurn(elapsedMs); // ribbon, or the fw 59 text as fallback
    } else {
      const bool modern = glassRenderer() != nullptr || ribbonRenderer() != nullptr;
      // Glass/ribbon has its own Prism hand-off; skip the orbit's contract/expand.
      if(modern && gOrbMotion.state==pebble_motion::State::Startup && visual!=OrbMode::Startup) {
        gOrbMotion.settle(visualState(visual));
      }
      gOrbMotion.request(visualState(visual));
      gOrbMotion.advance(elapsedMs);
      if(!modern && gOrbMotion.state==pebble_motion::State::Startup) {
        pebble_startup::ignition(*gfx,uint32_t(gOrbMotion.age*1000),false,
            gOrbMotion.scale,gOrbMotion.reveal(),int(gOrbMotion.phase));
        if(gOrb==mode && !gHoldStreamDisplay) { present(); gPresentedOrb=false; }
      } else drawOrbitalFrame(visual,elapsedMs);
    }
    // fw 63 liquid-glass cadence: 60 fps (16 ms) across Idle/Listen/Think/Reply,
    // ~50 fps (20 ms) while Talking with core 1 I2S audio.
    const uint32_t budgetMs=talking?kTalkRibbonFrameMs:16;
    const uint32_t elapsed=millis()-frameStart;
    const uint32_t pauseMs=gOrb!=mode?1:talking?talkingPause:(elapsed<budgetMs?budgetMs-elapsed:1);
    const TickType_t ticks=pdMS_TO_TICKS(pauseMs);
    vTaskDelay(ticks?ticks:1);
  }
  gOrbTask=nullptr;
  vTaskDelete(nullptr);
}

// #52 — charge chrome is up while asleep (panel on + dim). Distinct from
// gAsleep: unplug hides the chrome and displayOff()s without waking.
static bool gSleepChg = false;
static uint32_t gSleepBatMs = 0;
static const uint8_t kSleepChgBright = 28;
// VBUS insert/remove while light-sleeping (#72). PEK INTSTS still latches;
// this only refreshes charge chrome, it does not wake the UI.
static bool gSleepVbusEdge = false;
// fw 29: always WIFI_OFF for light sleep. fw 24–28 left STA up in
// modem sleep when `esp_light_sleep_start` accepted it; the Wi-Fi
// MAC then missed beacons across the 200 ms timer cycle and the S3
// reset around 40–60 s (James). Wake begins the MRU join
// (non-blocking, off the utter path).
static bool gWifiSleeping = false;
// fw 57: Wi-Fi and BLE share one radio, and IDF requires modem sleep while both
// run. fw 58: Bluetooth stays up while the puck is awake and not talking, so
// this changes on the phone-radio task.
static std::atomic<bool> gBleRadioOn{false};
static bool gWifiAddOpen = false;
static pebble_wifi::Fallback gWifiFallback;
static bool gWifiPromotePending = false;
static bool gWifiScanPending = false, gWifiUseScanOrder = false;
static uint32_t gWifiScanStarted = 0;
static int gWifiScanMatched = -1, gWifiTrying = -1;
static int gWifiCandidates[MAX_WIFI];
static std::atomic<unsigned> gWifiDisconnectReason{0};
static void pollWifiSearch();
static void installWifiDiagnostics() {
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    gWifiDisconnectReason.store(info.wifi_sta_disconnected.reason, std::memory_order_relaxed);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}
static void cancelWifiSearch() {
  if (gWifiScanPending) { esp_wifi_scan_stop(); WiFi.scanDelete(); }
  gWifiScanPending = false;
  gWifiUseScanOrder = false;
}


// #94: WL_CONNECTED can land before DHCP. TLS then fails → red net?.
static bool wifiHasIp() {
  return WiFi.status() == WL_CONNECTED && (uint32_t)WiFi.localIP() != 0;
}

static void rememberConnectedWifi();

static void sleepWifiOff() {
  cancelWifiSearch();
  rememberConnectedWifi();
  if (WiFi.getMode() != WIFI_OFF) {
    // Drop STA before the CPU gates. Leaving modem-sleep associated
    // through the 200 ms PEK poll is what rebooted the puck (~40–60 s).
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
  }
  // Always latch this, even if the radio was already off — otherwise
  // wakeWifiOn no-ops and the first hold has to start the join cold.
  gWifiSleeping = true;
  gWifiFallback.sleep();
  gWifiPromotePending = false;
}

static void beginSavedJoin(int index) {
  if (index < 0 || index >= gWifiN) return;
  if (gWifiUseScanOrder) index = gWifiCandidates[index];
  gWifiTrying = index;
  gWifiDisconnectReason.store(0, std::memory_order_relaxed);
  WiFi.setSleep(gBleRadioOn);
  WiFi.setAutoReconnect(false);
  if (WiFi.getMode() == WIFI_OFF) {
    WiFi.mode(WIFI_STA);
    delay(40);
  } else {
    // STA-not-connected after WIFI_OFF+light sleep: first begin()
    // often stalls. disconnect + begin again (same as boot tryJoin).
    WiFi.disconnect(false, false);
    delay(40);
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(gWifi[index].ssid.c_str(), gWifi[index].pass.c_str());
  gWifiPromotePending = true;
  gWifiSleeping = false;
  Serial.printf("wifi begin saved %d\n", index + 1);
}

static void beginMruJoin() {
  cancelWifiSearch();
  gWifiScanMatched = -1;
  beginSavedJoin(gWifiFallback.start(gWifiN, millis()));
}

// No scan or loop of joins here. Each pass is finite, resumes only while
// awake, and never interrupts a working network just to prefer another SSID.
static void advanceWifiJoin() {
  if (gAsleep) return;
  if (gWifiScanPending) { pollWifiSearch(); return; }
  const bool ready = wifiHasIp();
  const wl_status_t st = WiFi.status();
  const bool failed = st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL ||
                      st == WL_CONNECTION_LOST;
  const bool wasJoining = gWifiFallback.active();
  const int next = gWifiFallback.tick(ready, failed, gWifiN, millis(), st == WL_CONNECTED);
  if (wasJoining && (next >= 0 || next == -2)) {
    Serial.printf("wifi attempt saved %d status %d reason %u\n", gWifiTrying + 1,
      int(st), gWifiDisconnectReason.load(std::memory_order_relaxed));
  }
  if (ready) {
    gWifiUseScanOrder = false;
    if (wasJoining) { WiFi.setAutoReconnect(true); Serial.println("wifi connected"); }
  } else if (next >= 0) beginSavedJoin(next);
  else if (next == -2) {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    Serial.println("wifi saved pass exhausted");
  }
}

static void wakeWifiOn() {
  WiFi.setSleep(gBleRadioOn);
  if (wifiHasIp()) { gWifiSleeping = false; return; }
  if (gWifiN <= 0) { gWifiSleeping = false; return; }
  beginMruJoin();
}

static void kickWifiJoin() {
  if (gWifiScanPending) cancelWifiSearch(); // Never wait for a scan on hold-to-talk.
  if (wifiHasIp() || gWifiN <= 0) return;
  if (gWifiSleeping || WiFi.getMode() == WIFI_OFF || !gWifiFallback.active()) {
    beginMruJoin();
  } else {
    advanceWifiJoin();
  }
}

static void ensureAwake() {
  if (!gAsleep) return;
  gAsleep = false;
  gSleepChg = false;
  gSleepVbusEdge = false;
  digitalWrite(PA, HIGH);
  wakeWifiOn();
  panel->displayOn();
  applyBright();
}

static void startOrb(OrbMode mode) {
  ensureAwake();
  gOrb = mode;
  if (gOrbTask == nullptr) {
    xTaskCreatePinnedToCore(orbTask, "orb", 12288, nullptr, 1, &gOrbTask, 0);
  }
}

static void stopOrb() {
  gOrb = OrbMode::Off;
  uint32_t t0 = millis();
  while (gOrbTask != nullptr && millis() - t0 < 400) {
    delay(10);
  }
  gOrbTask = nullptr;
  gPresentedOrb = false; // subsequent reply/settings/OTA may replace the whole face
  if (!gAsleep) applyBright();
}

static String urlDecode(const String &in) {
  String out;
  out.reserve(in.length());
  for (unsigned i = 0; i < in.length(); i++) {
    if (in[i] == '%' && i + 2 < in.length()) {
      const char hex[3] = {in[i + 1], in[i + 2], 0};
      out += (char)strtol(hex, nullptr, 16);
      i += 2;
    } else if (in[i] == '+') {
      out += ' ';
    } else {
      out += in[i];
    }
  }
  return out;
}

static void showSpeech(const String &eyebrow, const String &body);
static void wrapSpeech(const String &eyebrow, const String &body);
static void paintSpeech(bool followEnd, bool showRepeat);
static void resetReplyTouch();
static void pollReplyTouch();
static void playKeptPcm();
static void primeI2sTx();
static void freeLastPcm();
static void freePendPcm();
static void commitPendPcm();
static bool appendPendPcm(const uint8_t *d, size_t n);
static bool canReplay();
static void endTurnAudio();

static String gLastReply;

// #1 — last spoken PCM in PSRAM for local replay. 16 kHz s16le mono
// is 32 KB/s; 60 s = 1,920,000 bytes. Dual buffer (pending + last)
// so a failed/canceled turn does not wipe the previous keep.
static const size_t kReplayMaxSec = 60;
static const size_t kReplayMaxBytes = (size_t)SAMPLE_RATE * 2 * kReplayMaxSec;
static const size_t kWavKeepMax = 1024 * 1024 + 44; // Convex v.bytes() ~1 MB
static const uint32_t kPcmIdleMs = 10ul * 60ul * 1000ul;
static uint8_t *gLastPcm = nullptr;
static size_t gLastPcmLen = 0;
static uint32_t gLastPcmMs = 0;
static uint8_t *gPendPcm = nullptr;
static size_t gPendPcmLen = 0;
static size_t gPendPcmCap = 0;
static bool gReplaying = false;
// #95: BOOT during Replay stops I2S and must stay on last-reply.
// The same press must not fall through loop() as tap-from-Reply → idle.
static bool gReplayBootStop = false;
static bool gPendKeepFull = false;
// Same hit target: Stop while I2S is live, Replay when idle with a keep.
// gTurnLive hides Replay during an in-flight utter so we never play the
// previous turn's audio over the new story.
static bool gAudioPlaying = false;
static std::atomic<bool> gStopPlay{false};
// fw 60 (James): BOOT while a reply is audible stops the speaker like the Stop
// disc, keeping the reply: the rest still downloads, then the full text shows
// and Replay plays all of it. Before the first sound BOOT still cancels.
// gReplySpeaking: a live stream has written its first PCM (worker sets it,
// readUtterStream clears it). gBootStoppedReply: the cancel watcher stopped it.
static std::atomic<bool> gReplySpeaking{false};
static std::atomic<bool> gBootStoppedReply{false};
static bool gTurnLive = false;

// Full wrapped line list (not the old 12-line clip). Swipe while Reply.
static const int16_t kSpeechLeft = 78;
static const int16_t kSpeechMaxW = 310;
static const int16_t kSpeechLineH = 20;
static const int16_t kSpeechTop = 72;
static const int16_t kSpeechBot = 348;
static const int kSpeechVis = (kSpeechBot - kSpeechTop) / kSpeechLineH;
static const int kSpeechMaxLines = 240;
// Round Stop/Replay disc. Bounding box is even (64×64) so every blit
// stays even. Hit test is the disc plus a 4 px pad, not the old square.
static const int16_t kBtnCx = 232;
static const int16_t kBtnCy = 396;
static const int16_t kBtnR = 32;
static_assert((kBtnCx & 1) == 0 && (kBtnCy & 1) == 0 && (kBtnR & 1) == 0,
              "Stop/Replay disc origin and radius must be even");
static const int16_t kRepeatX = kBtnCx - kBtnR;
static const int16_t kRepeatY = kBtnCy - kBtnR;
static const int16_t kRepeatW = kBtnR * 2;
static const int16_t kRepeatH = kBtnR * 2;
static String gSpeechLines[kSpeechMaxLines];
static int gSpeechN = 0;
static int gSpeechScroll = 0;
static String gSpeechBody;
static bool gSpeechEyebrow = false;

enum class Screen : uint8_t { Idle, Reply, Settings };
enum class SetPane : uint8_t { Main, Sound, Display, Sleep, Device, Fw, WifiAdd };
static Screen gScreen = Screen::Idle;
static Screen gSettingsFrom = Screen::Idle;
static SetPane gSetPane = SetPane::Main;
static const uint32_t TAP_MS = 280;

// Firmware detail (#47). Idle = version + check pill. Newer shows
// Cancel / Yes discs. Errors stay on this pane (do not close settings).
enum class FwUi : uint8_t {
  Idle,
  Checking,
  Current,
  Newer,
  ErrWifi,
  ErrNet,
  ErrAuth,
  ErrHmac,
  ErrNone,
  ErrBad,
};
static FwUi gFwUi = FwUi::Idle;
static long gFwRemote = 0;

// fw 40: retained RAM-only diagnostics, read on the firmware settings pane.
// A successful retry must not erase the failure James is trying to inspect.
// Stage strings are static literals; no allocation, NVS, or network work.
// fw 60 / #139: TLS (the AES accelerator's bounce buffer) and Bluetooth draw
// on internal RAM the hardware can DMA from, a strict subset of internal RAM
// that can run out while plain internal still looks fine. Largest block is
// what an allocation can get; min is the lowest free total since boot.
struct DmaHeap { uint32_t largest = 0, min = 0; };
static DmaHeap dmaHeap() {
  const uint32_t caps = MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL;
  return {(uint32_t)heap_caps_get_largest_free_block(caps),
          (uint32_t)heap_caps_get_minimum_free_size(caps)};
}
struct RequestFailure {
  const char *stage = nullptr;
  int wifi = -1, tls1 = -1, tls2 = -1, upload = -1, headers = -1;
  int http = 0;
  uint32_t total = 0;
  DmaHeap dma;  // just before that attempt's TLS connect
};
static RequestFailure gLastRequestFailure;
struct PlaybackDiagnostic {
  bool valid = false;
  uint32_t wait = 0, high = 0, zero = 0, under = 0;
};
static PlaybackDiagnostic gLastPlaybackDiagnostic;
// fw 60 / #143: mic gain (NVS micGain = ES7210 step index) and the last
// recording's peak / clipped samples. Serial MICGAIN changes it for testing.
static uint8_t gMicGain = pebble_mic::kGainDefault;
static pebble_mic::Stats gLastMicStats;
static bool gLastMicValid = false;

// fw 60 / #140: real speaker underruns. IDF calls on_send_q_ovf from the TX
// DMA interrupt when every DMA buffer has been sent and nothing new was
// written; with auto_clear (the Arduino default) that is an audible gap.
// Between turns it fires constantly, so players count only between their
// first and last successful write. IRAM: CONFIG_I2S_ISR_IRAM_SAFE is on.
static volatile uint32_t gI2sUnderruns = 0;
static bool gI2sUnderrunWatch = false;
static bool IRAM_ATTR onI2sTxUnderrun(i2s_chan_handle_t, i2s_event_data_t *, void *) {
  gI2sUnderruns = gI2sUnderruns + 1;
  return false;
}
// Counts underruns inside one playback: arm at the first written chunk, then
// mark after every write. Reads one volatile word per write; nothing else.
struct UnderrunWindow {
  uint32_t first = 0, last = 0;
  bool armed = false;
  void mark() {
    const uint32_t now = gI2sUnderruns;
    if (!armed) { first = now; armed = true; }
    last = now;
  }
  uint32_t count() const { return armed ? last - first : 0; }
};

static void showLastReply();
static void goIdle();
static void resetSettingsTouch();
static void waitBootReleased();
static bool readRawTouch(int16_t *nx, int16_t *ny);
static void drawFwPane();
static void drawWifiAddPane();
static void startWifiAdd();
static void stopWifiAdd(bool rejoin);
static void dropTlsPreconnect();
static void setIdlePreconnect(bool on, const char *src);
static void pollTlsPreconnect();
static void maybeStartHoldPreconnect();
static void printPreconnectStatus();
static void dumpScreenshotSerial();
static void runLocalPlaytest(bool burst);
static bool gIdlePreconnect = false;
static std::atomic<bool> gPreBusy{false};
static void phoneRadioHold();
static bool phoneConnected();
static void phoneRadioQuiesce();
static void phoneRadioOffNow();
static void checkFwUpdate();
static void confirmFwOta();
static bool runOta(bool force);
static const char *rotPrefLabel();
static bool rotIsAuto();
static void persistRotPref();
static void persistRotSnap();
static void cycleRotPref();
static bool setRotPref(int n);
static void applyLiveRot(uint8_t r);
static void pollAutoRot();
static bool initImu();

static Screen baseScreen() {
  return gScreen == Screen::Settings ? gSettingsFrom : gScreen;
}

static void drawCentered(const char *s, int16_t y, uint8_t size, uint16_t color) {
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  int16_t x1, y1;
  uint16_t tw, th;
  gfx->getTextBounds(s, 0, 0, &x1, &y1, &tw, &th);
  gfx->setCursor(((LCD_WIDTH - (int16_t)tw) / 2) & ~1, y & ~1);
  gfx->print(s);
}

// #89 — think after release (core 0 orb). Flag check is free when off.
// Above the artwork: never covers Listening / Release to send.
static const int16_t kRttLabelY = 48;

static void drawRttChrome() {
  if (!gRtt || !gRttStartMs) return;
  uint32_t elapsed = gRttHoldMs;
  if (!elapsed) {
    const uint32_t now = millis();
    elapsed = now >= gRttStartMs ? now - gRttStartMs : 0;
  }
  char buf[12];
  const uint32_t tenths = elapsed / 100;
  snprintf(buf, sizeof(buf), "%lu.%lus", (unsigned long)(tenths / 10),
           (unsigned long)(tenths % 10));
  ui::center(*gfx, buf, kRttLabelY, ui::small, ui::muted);
}

// fw 35: start at PTT release (capture ended / send begins),
// not button-down. Stop is still first successful i2s.write.
static void startRttClock() {
  gRttStartMs = millis();
  gRttHoldMs = 0;
  gRttHaveMs = false;
}

static void stopRttClockAt(uint32_t now) {
  if (!gRttStartMs) return;
  if (!gRttHoldMs) {
    gRttHoldMs = now >= gRttStartMs ? now - gRttStartMs : 0;
    gRttLastMs = gRttHoldMs;
    gRttHaveMs = true;
    if (gRtt) Serial.printf("utter rtt %lu\n", (unsigned long)gRttLastMs);
  }
  gRttStartMs = 0;
}

static void stopRttClock() { stopRttClockAt(millis()); }

static void clearRttClock() {
  gRttStartMs = 0;
  gRttHoldMs = 0;
}

static void drawCenteredAt(const char *s, int16_t cx, int16_t y, uint8_t size,
                           uint16_t color) {
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  int16_t x1, y1;
  uint16_t tw, th;
  gfx->getTextBounds(s, 0, 0, &x1, &y1, &tw, &th);
  gfx->setCursor((cx - (int16_t)tw / 2) & ~1, y & ~1);
  gfx->print(s);
}

// Firmware detail pane keeps its OTA confirmation and retained diagnostics.
static const int16_t kFwTitleY = 56;
static const int16_t kFwVerY = 96;
static const int16_t kFwPillX = 80;
static const int16_t kFwPillY = 220;
static const int16_t kFwPillW = 306;
static const int16_t kFwPillH = 48;
static const int16_t kFwStatY = 284;
static const int16_t kFwNoCx = 148;
static const int16_t kFwYesCx = 318;
static const int16_t kFwYesCy = 380;
static const int16_t kFwYesR = 36;
static_assert((kFwPillX & 1) == 0 && (kFwPillY & 1) == 0 &&
                  (kFwPillW & 1) == 0 && (kFwPillH & 1) == 0,
              "fw check pill must be even");
static_assert((kFwNoCx & 1) == 0 && (kFwYesCx & 1) == 0 &&
                  (kFwYesCy & 1) == 0 && (kFwYesR & 1) == 0,
              "fw Cancel/Yes discs must be even");
static const int16_t kBatBodyW = 48;
static const int16_t kBatBodyH = 20;
static const int16_t kBatNubW = 4;
static const int16_t kBatNubH = 8;
static const uint32_t kBatPollMs = 500;

// AXP2101 STATUS1/2 + BAT_PERCENT_DATA. pct is -1 when no cell / PMU.
struct BatSnap {
  bool ok;
  bool chg;
  bool vbus;
  int8_t pct;
};

static BatSnap gBat{};
static uint32_t gBatMs = 0;

// #69 — displayed % is filtered. Not a chem model: EMA + slew so a
// coarse AXP gauge (100% on USB → ~60% in a pocket) does not snap
// the chrome. Voltage is a soft rail only.
// fw 28 — AXP charge-% and the 3.30–4.20 V rail both lie toward 100
// on VBUS (James: ~59 raced +1%/s to 100; unplug slammed to 85).
// While VBUS/charging: ignore AXP % and charge voltage; hold the
// last estimate and allow only 1%/2 min physical rise (200 mA CC).
// Off VBUS: trust voltage-weighted EMA, not the charge gauge.
// Time-slew toward that target. A large rest disagreement (unplug
// 59→85, pocket 100→60) walks at 1%/2 s, 1 pt per read — no snap.
// Brief !ok / −1 on a VBUS edge keeps the last shown (do not reset).
static bool gBatFiltOn = false;
static float gBatFilt = 0;
static int8_t gBatShown = -1;
static uint32_t gBatFiltMs = 0;
static uint32_t gBatSlewCarry = 0;
static int8_t gBatSlewDir = 0; // -1 fall, 0 hold, +1 rise
static const uint32_t kBatRiseChgMs = 120000; // 1% / 2 min on VBUS
static const uint32_t kBatRiseMs = 180000;    // 1% / 3 min other rise
static const uint32_t kBatFallMs = 90000;     // 1% / 1.5 min normal fall
static const uint32_t kBatSettleMs = 2000;    // 1% / 2 s rest catch-up
static const uint32_t kBatDtCapMs = 8ul * 3600ul * 1000ul;
static const int kBatSettlePts = 8;

static int8_t voltageToPct(uint16_t mv) {
  if (mv < 3000 || mv > 4400) return -1;
  int p = ((int)mv - 3300) * 100 / 900;
  if (p < 0) p = 0;
  if (p > 100) p = 100;
  return (int8_t)p;
}

static void resetBatFilt() {
  gBatFiltOn = false;
  gBatShown = -1;
  gBatSlewCarry = 0;
  gBatSlewDir = 0;
}

// Off-charger: prefer voltage when AXP disagrees. Not a chem model.
static int restTarget(int raw, int vEst) {
  int t = raw;
  if (vEst >= 0) {
    const int d = raw - vEst;
    if (d > 15) t = (raw + 2 * vEst) / 3;
    else if (d < -15) t = (2 * raw + vEst) / 3;
  }
  if (t < 0) t = 0;
  if (t > 100) t = 100;
  return t;
}

static int8_t smoothPct(int raw, int vEst, bool onWire, uint32_t dtMs) {
  if (raw < 0) {
    // VBUS insert/remove can drop BAT_PERCENT for a sample.
    if (gBatFiltOn && gBatShown >= 0) return gBatShown;
    resetBatFilt();
    return -1;
  }

  int target;
  if (onWire && gBatFiltOn && gBatShown >= 0) {
    // Hold. AXP % / Vchg both optimistic on VBUS. One-step-ahead
    // so the 1%/2 min slew can tick up; never chase raw 100.
    target = (int)gBatShown;
    if (target < 100) target += 1;
  } else if (onWire) {
    // First sample already on USB — take the less optimistic of
    // AXP vs voltage once, then hold on later polls.
    if (vEst >= 0 && vEst < raw) target = vEst;
    else target = raw;
  } else {
    target = restTarget(raw, vEst);
  }

  if (!gBatFiltOn) {
    gBatFiltOn = true;
    gBatFilt = (float)target;
    gBatShown = (int8_t)target;
    gBatSlewCarry = 0;
    gBatSlewDir = 0;
    return gBatShown;
  }

  if (onWire) {
    gBatFilt = (float)gBatShown;
  } else {
    gBatFilt = 0.72f * gBatFilt + 0.28f * (float)target;
  }
  // Large rest gap (unplug 59→85): walk to restTarget, not the
  // first EMA step, or settle would never arm (gap stays < 8).
  int want;
  const int shown = (int)gBatShown;
  const int restGap = target > shown ? target - shown : shown - target;
  if (onWire) {
    want = target;
  } else if (restGap >= kBatSettlePts) {
    want = target;
  } else {
    want = (int)(gBatFilt + 0.5f);
  }
  if (want < 0) want = 0;
  if (want > 100) want = 100;

  const int8_t dir = want > shown ? 1 : want < shown ? -1 : 0;
  if (dir == 0) {
    gBatSlewCarry = 0;
    gBatSlewDir = 0;
    return gBatShown;
  }
  if (dir != gBatSlewDir) {
    gBatSlewCarry = 0;
    gBatSlewDir = dir;
  }
  if (dtMs > kBatDtCapMs) dtMs = kBatDtCapMs;
  gBatSlewCarry += dtMs;

  const int gap = want > shown ? want - shown : shown - want;
  uint32_t period;
  if (!onWire && gap >= kBatSettlePts) {
    period = kBatSettleMs;
  } else if (dir > 0) {
    period = onWire ? kBatRiseChgMs : kBatRiseMs;
  } else {
    period = kBatFallMs;
  }
  if (period < 1) period = 1;
  int steps = (int)(gBatSlewCarry / period);
  if (steps <= 0) return gBatShown;
  gBatSlewCarry %= period;
  // Settle is 1%/2 s — a long dt (sleep / closed settings) must
  // not apply the whole gap in one read (unplug slam to 85).
  if (period <= kBatSettleMs && steps > 1) steps = 1;
  int next = shown + dir * steps;
  if (dir > 0 && next > want) next = want;
  if (dir < 0 && next < want) next = want;
  if (next < 0) next = 0;
  if (next > 100) next = 100;
  gBatShown = (int8_t)next;
  return gBatShown;
}

static BatSnap readBattery() {
  BatSnap s{};
  if (!gPmuOk) {
    resetBatFilt();
    s.pct = -1;
    return s;
  }
  s.ok = gPmu.isBatteryConnect();
  s.chg = gPmu.isCharging();
  s.vbus = gPmu.isVbusIn();
  const int p = gPmu.getBatteryPercent();
  const uint32_t now = millis();
  const uint32_t dt = gBatFiltMs ? now - gBatFiltMs : 0;
  gBatFiltMs = now;
  const bool onWire = s.vbus || s.chg;
  if (!s.ok || p < 0) {
    if (gBatFiltOn && gBatShown >= 0) {
      s.ok = true;
      s.pct = gBatShown;
      return s;
    }
    s.pct = smoothPct(-1, -1, onWire, dt);
    return s;
  }
  const int raw = p > 100 ? 100 : p;
  const uint16_t mv = gPmu.getBattVoltage();
  s.pct = smoothPct(raw, (int)voltageToPct(mv), onWire, dt);
  return s;
}

static bool batSame(const BatSnap &a, const BatSnap &b) {
  return a.ok == b.ok && a.chg == b.chg && a.vbus == b.vbus && a.pct == b.pct;
}

static bool batHasPct(const BatSnap &s) {
  return gPmuOk && s.ok && s.pct >= 0;
}

// Charging (or no cell) clears warn + crit. Else latch at the
// thresholds and drop only after hysteresis.
static void applyBatFlags(const BatSnap &s) {
  if (!batHasPct(s) || s.chg) {
    gBatWarn = false;
    gBatCrit = false;
    return;
  }
  if (s.pct <= kBatWarnPct) gBatWarn = true;
  else if (s.pct >= kBatWarnClearPct) gBatWarn = false;
  if (s.pct <= kBatCritPct) gBatCrit = true;
  else if (s.pct >= kBatCritClearPct) gBatCrit = false;
}

static uint8_t batLowLevel() {
  if (gBatCrit) return 2;
  if (gBatWarn) return 1;
  return 0;
}

static const int16_t kLowPillX = 186;
static const int16_t kLowPillY = 44;
static const int16_t kLowPillW = 94;
static const int16_t kLowPillH = 24;
static_assert((kLowPillX & 1) == 0 && (kLowPillY & 1) == 0 &&
                  (kLowPillW & 1) == 0 && (kLowPillH & 1) == 0,
              "low-battery warn chrome must be even");

// Compact even pill on idle + last-reply. Settings already paints
// the meter red at ≤15%. Core 0 (orb) only reads the flag.
// What the chrome over the ribbon currently shows: 0 nothing, 1 the low pill,
// 1000+ the debug response timer (changes every frame, so always full).
static int orbChromeKey(OrbMode mode) {
  if (mode == OrbMode::Idle) return gBatWarn ? 1 : 0;
  if (mode == OrbMode::Talking) return 0;  // no chrome over the Talking ribbon
  return (gRtt && gRttStartMs) ? 1000 : 0;
}

static void drawLowWarnChrome() {
  if (!gBatWarn) return;
  fillEvenPill(kLowPillX, kLowPillY, kLowPillW, kLowPillH,
               gfx->color565(90, 20, 20));
  drawCentered("low", (kLowPillY + 4) & ~1, 2, gfx->color565(255, 160, 150));
}

static void drawLowFace() {
  stopOrb();
  applyBright();
  gfx->fillScreen(gfx->color565(28, 8, 8));
  fillEvenDisc(232, 200, 40, gfx->color565(120, 32, 32));
  drawCentered("low", 248, 3, gfx->color565(255, 180, 170));
  present();
}

// Mid-play: stop a long story if crit was already latched (idle poll).
// No AXP / I2C here — record / stream / play stay off the battery path.
static void noteCritPlay(size_t played) {
  if (gOtaBusy || !gBatCrit || played < kCritStoryBytes) return;
  Serial.println("bat crit stop story");
  gStopPlay = true;
}

static void batLabel(const BatSnap &s, char *out, size_t n) {
  if (!gPmuOk) {
    snprintf(out, n, "pmu?");
  } else if (!s.ok || s.pct < 0) {
    snprintf(out, n, "--");
  } else if (s.chg) {
    snprintf(out, n, "%d%% chg", (int)s.pct);
  } else {
    snprintf(out, n, "%d%%", (int)s.pct);
  }
}

// Even-rect body + right nub + fill. scale 1 is the settings icon
// (48×20); sleep chrome uses 2× so it reads at dim brightness.
// x,y is body top-left. Never fillCircle.
static void drawBatteryIcon(int16_t x, int16_t y, int16_t scale,
                            const BatSnap &s, uint16_t bg, uint16_t outline) {
  if (scale < 1) scale = 1;
  x &= ~1;
  y &= ~1;
  const int16_t bw = (int16_t)(kBatBodyW * scale) & ~1;
  const int16_t bh = (int16_t)(kBatBodyH * scale) & ~1;
  const int16_t nw = (int16_t)(kBatNubW * scale) & ~1;
  const int16_t nh = (int16_t)(kBatNubH * scale) & ~1;
  const int16_t ny = (y + (bh - nh) / 2) & ~1;
  const int16_t inset = (4 * scale) & ~1;
  fillEven(x, y, bw, bh, outline);
  fillEven(x + 2 * scale, y + 2 * scale, bw - 4 * scale, bh - 4 * scale, bg);
  fillEven(x + bw, ny, nw < 2 ? 2 : nw, nh < 2 ? 2 : nh, outline);
  if (s.ok && s.pct > 0) {
    const int innerW = bw - 2 * inset;
    int fw = ((int)s.pct * innerW) / 100;
    fw &= ~1;
    if (fw < 2) fw = 2;
    if (fw > innerW) fw = innerW;
    const uint16_t fill = s.pct <= kBatWarnPct ? gfx->color565(220, 70, 70)
                        : s.chg                ? gfx->color565(80, 210, 140)
                                               : gfx->color565(90, 180, 255);
    fillEven(x + inset, y + inset, (int16_t)fw, bh - 2 * inset, fill);
  }
}

// Settings strip: label + icon + percent. Not a row — redraw this
// alone when the snap changes so settings does not flash.
static bool gHeaderWifi = false, gHeaderPhone = false;  // As painted.
static void drawBatteryMeter(const BatSnap &s) {
  char value[12];
  batLabel(s, value, sizeof(value));
  gHeaderWifi = wifiHasIp();
  gHeaderPhone = phoneConnected();
  ui::batteryHeader(*gfx, s.pct, s.chg, value, gHeaderWifi, gHeaderPhone);
}

static bool settingsShowsBattery() {
  return gScreen == Screen::Settings && gSetPane != SetPane::Fw && gSetPane != SetPane::WifiAdd;
}

static void presentSettingsBat(const BatSnap &s) {
  if (!settingsShowsBattery()) return;
  if (batSame(s, gBat) && gHeaderWifi == wifiHasIp() && gHeaderPhone == phoneConnected()) return;
  gBat = s;
  drawBatteryMeter(s);
  present();
}

static void idleLabel(char *out, size_t n) {
  if (!gIdleSec) {
    snprintf(out, n, "off");
    return;
  }
  if (gIdleSec < 60) {
    snprintf(out, n, "%us", (unsigned)gIdleSec);
    return;
  }
  snprintf(out, n, "%um", (unsigned)(gIdleSec / 60u));
}

static bool idleCanDown() { return gIdleSec != 0; }

static bool idleCanUp() {
  return gIdleSec != kIdlePresets[kIdlePresetN - 1];
}

// Explicit retry only: asynchronous scan, then one finite saved-network pass.
// Visible candidates go first for this attempt; persisted priority is untouched.
static bool startWifiSearch() {
  if (gAsleep || gOtaBusy || gTurnLive || gAudioPlaying || gReplaying ||
      gOrb == OrbMode::Listening || gOrb == OrbMode::Thinking) return false;
  if (wifiHasIp() || gWifiScanPending) return true;
  gWifiFallback.sleep();
  cancelWifiSearch();
  gWifiScanMatched = -1;
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(gBleRadioOn);
  WiFi.disconnect(false, false);
  WiFi.scanDelete();
  gWifiSleeping = false;
  gWifiScanPending = true;
  gWifiScanStarted = millis();
  const int result = WiFi.scanNetworks(true, true);
  if (result == WIFI_SCAN_FAILED) { cancelWifiSearch(); beginMruJoin(); }
  Serial.println("wifi search requested");
  return true;
}

static void pollWifiSearch() {
  if (!gWifiScanPending || gAsleep) return;
  const int count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING && millis() - gWifiScanStarted < 10000) return;
  if (count < 0) { cancelWifiSearch(); beginMruJoin(); return; }
  bool visible[MAX_WIFI] = {};
  int next = 0;
  for (int i = 0; i < gWifiN; ++i) {
    for (int j = 0; j < count; ++j) if (gWifi[i].ssid == WiFi.SSID(j)) {
      visible[i] = true;
      Serial.printf("wifi seen saved %d rssi %d channel %d\n", i + 1, WiFi.RSSI(j), WiFi.channel(j));
      break;
    }
    if (visible[i]) gWifiCandidates[next++] = i;
  }
  gWifiScanMatched = next;
  for (int i = 0; i < gWifiN; ++i) if (!visible[i]) gWifiCandidates[next++] = i;
  WiFi.scanDelete();
  gWifiScanPending = false;
  gWifiUseScanOrder = true;
  Serial.printf("wifi search found %d saved\n", gWifiScanMatched);
  beginSavedJoin(gWifiFallback.start(gWifiN, millis()));
}

static String wifiSettingsName() {
  return wifiHasIp() ? WiFi.SSID() : String("Not connected");
}
static String wifiSettingsDetail() {
  if (wifiHasIp()) return "Connected";
  if (gWifiScanPending) return "Searching...";
  if (gWifiFallback.active() && gWifiTrying >= 0 && gWifiTrying < gWifiN)
    return String("Trying ") + gWifi[gWifiTrying].ssid;
  return gWifiScanMatched == 0 ? "No saved networks found" : "Tap below to retry";
}
static String gWifiPaintedStatus;
static String wifiSettingsStatus() { return wifiSettingsName() + "\n" + wifiSettingsDetail(); }

static void paintSettingsMain(bool readBat) {
  applyBright();
  const String ssid = wifiSettingsName();
  const String wifiDetail = wifiSettingsDetail();
  gWifiPaintedStatus = ssid + "\n" + wifiDetail;
  char fw[8], brt[8], vol[8], idle[8];
  snprintf(fw, sizeof(fw), "%d", FW_VERSION);
  snprintf(brt, sizeof(brt), "%d%%", (int)gBrt);
  snprintf(vol, sizeof(vol), "%d%%", (int)gVol);
  idleLabel(idle, sizeof(idle));
  const String rotation = rotIsAuto() ? String("Auto") : String(rotPrefLabel()) + "°";
  const ui::SettingsValues values{vol, brt, gIdleSec ? idle : "Off", rotation.c_str(), ssid.c_str(), fw,
    gMute, gVol > 0, gVol < kVolMax, gBrt > kBrtMin, gBrt < kBrtMax,
    idleCanDown(), idleCanUp(), wifiDetail.c_str(), !wifiHasIp() && !gWifiScanPending};
  const auto page = gSetPane == SetPane::Sound ? ui::SettingsPage::Sound
    : gSetPane == SetPane::Display ? ui::SettingsPage::Display
    : gSetPane == SetPane::Sleep ? ui::SettingsPage::Sleep
    : gSetPane == SetPane::Device ? ui::SettingsPage::Device : ui::SettingsPage::Home;
  ui::settings(*gfx, page, values);
  if (readBat) {
    gBat = readBattery();
    applyBatFlags(gBat);
    gBatMs = millis();
  }
  drawBatteryMeter(gBat);
  present();
  gScreen = Screen::Settings;
}

static void showSettings() {
  if (gScreen != Screen::Settings) {
    gSettingsFrom = gScreen;
    gSetPane = SetPane::Main;
    gFwUi = FwUi::Idle;
    gFwRemote = 0;
  }
  resetSettingsTouch();
  stopOrb();
  ensureAwake();
  applyBright();
  if (gSetPane == SetPane::Fw) {
    drawFwPane();
    return;
  }
  if (gSetPane == SetPane::WifiAdd) {
    drawWifiAddPane();
    return;
  }
  paintSettingsMain(true);
}

static bool inFwPill(int16_t x, int16_t y) {
  return x >= kFwPillX && x < kFwPillX + kFwPillW && y >= kFwPillY &&
         y < kFwPillY + kFwPillH;
}

static bool inDisc(int16_t x, int16_t y, int16_t cx, int16_t cy, int16_t r) {
  const int32_t dx = (int32_t)x - cx;
  const int32_t dy = (int32_t)y - cy;
  const int32_t hit = (int32_t)r + 4;
  return dx * dx + dy * dy <= hit * hit;
}

static void drawFwPane() {
  stopOrb();
  ensureAwake();
  applyBright();
  gfx->fillScreen(ui::black);
  ui::center(*gfx, "Firmware", kFwTitleY, ui::title, RGB565_WHITE);
  char ver[12];
  snprintf(ver, sizeof(ver), "%d", FW_VERSION);
  ui::center(*gfx, ver, kFwVerY, ui::title, RGB565_WHITE);
  ui::backButton(*gfx);

  const bool showPill = (gFwUi != FwUi::Checking && gFwUi != FwUi::Newer);
  if (showPill) {
    fillEvenPill(kFwPillX, kFwPillY, kFwPillW, kFwPillH,
                 ui::surface);
    ui::center(*gfx, "Check for updates", (kFwPillY + 14) & ~1, ui::small,
                 ui::accent);
  }

  const char *st = nullptr;
  uint16_t stc = ui::muted;
  char newer[20];
  int16_t sy = kFwStatY;
  switch (gFwUi) {
    case FwUi::Idle:
      break;
    case FwUi::Checking:
      st = "checking";
      sy = kFwPillY + 14;
      break;
    case FwUi::Current:
      st = "you're current";
      stc = gfx->color565(80, 210, 140);
      break;
    case FwUi::Newer:
      snprintf(newer, sizeof(newer), "fw %ld", gFwRemote);
      ui::center(*gfx, newer, kFwPillY, ui::title, RGB565_WHITE);
      st = "update?";
      sy = kFwPillY + 40;
      break;
    case FwUi::ErrWifi:
      st = "wifi?";
      stc = gfx->color565(255, 170, 120);
      break;
    case FwUi::ErrNet:
      st = "net?";
      stc = gfx->color565(255, 170, 120);
      break;
    case FwUi::ErrAuth:
      st = "auth?";
      stc = gfx->color565(255, 170, 120);
      break;
    case FwUi::ErrHmac:
      st = "hmac?";
      stc = gfx->color565(255, 170, 120);
      break;
    case FwUi::ErrNone:
      st = "none";
      stc = gfx->color565(255, 170, 120);
      break;
    case FwUi::ErrBad:
      st = "bad?";
      stc = gfx->color565(255, 170, 120);
      break;
    default:
      break;
  }
  if (st) ui::center(*gfx, st, sy, ui::small, stc);

  if (gFwUi == FwUi::Idle) {
    // Owner/debug details only. Never paint these during an utter, and leave
    // the OTA status and Yes/No confirmation layout untouched.
    const auto &d = gLastRequestFailure;
    char line[64];
    const uint16_t ink = ui::muted;
    if (d.stage) snprintf(line, sizeof(line), "last fail: %s dma %lu", d.stage, (unsigned long)d.dma.largest);
    else snprintf(line, sizeof(line), "last fail: none");
    ui::center(*gfx, line, 284, ui::small, ink);
    if (d.stage) {
      snprintf(line, sizeof(line), "wifi %d tls %d/%d", d.wifi, d.tls1, d.tls2);
      ui::center(*gfx, line, 308, ui::small, ink);
      snprintf(line, sizeof(line), "send %d head %d", d.upload, d.headers);
      ui::center(*gfx, line, 332, ui::small, ink);
      snprintf(line, sizeof(line), "HTTP %d total %lu ms", d.http, (unsigned long)d.total);
      ui::center(*gfx, line, 356, ui::small, ink);
    }
    const auto &p = gLastPlaybackDiagnostic;
    if (p.valid) {
      snprintf(line, sizeof(line), "play wait %lu under %lu", (unsigned long)p.wait,
               (unsigned long)p.under);
      ui::center(*gfx, line, 388, ui::small, ink);
    }
    // #143: clipped share of the last recording, in percent with one decimal.
    char clip[24] = "";
    if (gLastMicValid) {
      const uint32_t pm = gLastMicStats.clipPermille();
      snprintf(clip, sizeof(clip), "clip %lu.%lu%%", (unsigned long)(pm / 10), (unsigned long)(pm % 10));
    }
    if (p.valid) {
      snprintf(line, sizeof(line), "q %luk zero %lu%s%s", (unsigned long)((p.high + 1023) / 1024),
               (unsigned long)p.zero, clip[0] ? " " : "", clip);
      ui::center(*gfx, line, 410, ui::small, ink);
    } else if (clip[0]) {
      ui::center(*gfx, clip, 410, ui::small, ink);
    }
  }

  if (gFwUi == FwUi::Newer) {
    fillEvenDisc(kFwNoCx, kFwYesCy, kFwYesR, ui::surface);
    fillEvenDisc(kFwYesCx, kFwYesCy, kFwYesR, ui::surface);
    ui::center(*gfx, "no", kFwYesCy - 12, ui::small, ui::ink, ui::surface, kFwNoCx);
    ui::center(*gfx, "yes", kFwYesCy - 12, ui::small, ui::ink, ui::surface, kFwYesCx);
  }

  present();
  gScreen = Screen::Settings;
}

static void hideSettings() {
  stopWifiAdd(true);
  gSetPane = SetPane::Main;
  gFwUi = FwUi::Idle;
  gFwRemote = 0;
  if (gSettingsFrom == Screen::Reply && gLastReply.length()) {
    showLastReply();
  } else {
    goIdle();
  }
}

enum class PwrAct : uint8_t { None, Sleep, Settings };

static bool gPwrHeld = false;
static bool gChordArmed = false;

static void enterSleep();
static void wakeFromSleep();
static void handlePwrAct(PwrAct act);

static bool initTouch() {
  // Waveshare 1.75C Arduino: SensorLib CST9217 on the shared I2C bus.
  // INT is open-drain; pull-up for awake getPoint. fw 32 / #96 does
  // not GPIO-wake on this line — glass tap must not raise sleep.
  pinMode(TP_INT, INPUT_PULLUP);
  gTouch.setPins(TP_RST, TP_INT);
  if (!gTouch.begin(Wire, 0x5A, IIC_SDA, IIC_SCL)) {
    Serial.println("CST9217 missing");
    return false;
  }
  gTouch.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
  // Native panel origin matches rot=0 framebuffer (Waveshare LVGL demo).
  gTouch.setMirrorXY(true, true);
  Serial.printf("touch %s\n", gTouch.getModelName());
  return true;
}

static bool initPmu() {
  // The first write sometimes fails after a reset. Without this chip there is no
  // PWR button and no battery reading until the next restart, so try again.
  int attempts = 0;
  bool found = false;
  while (!found && attempts < 5) {
    if (attempts++) delay(20);
    found = gPmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  }
  if (!found) {
    Serial.println("AXP2101 missing");
    return false;
  }
  if (attempts > 1) Serial.printf("AXP2101 found on try %d\n", attempts);
  // Fuel gauge for the settings meter. Do not retune rails or charge
  // voltage. Cap CC at 200 mA (cell max on this puck). Leave PEK
  // long-press off-time at the chip default (~4 s).
  gPmu.enableBattDetection();
  gPmu.enableBattVoltageMeasure();
  gPmu.enableVbusVoltageMeasure();
  gPmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_200MA);
  gPmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
  gPmu.clearIrqStatus();
  // SHORT = released before the ~4 s hardware off. NEGATIVE/POSITIVE
  // track PEK down/up so BOOT+PWR can arm a chord before the short
  // IRQ latches. Do not enable LONG — chip default still power-off.
  gPmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ |
                 XPOWERS_AXP2101_PKEY_NEGATIVE_IRQ |
                 XPOWERS_AXP2101_PKEY_POSITIVE_IRQ |
                 XPOWERS_AXP2101_VBUS_INSERT_IRQ |
                 XPOWERS_AXP2101_VBUS_REMOVE_IRQ);
  Serial.printf("AXP2101 id 0x%x\n", gPmu.getChipID());
  return true;
}

// PWR is AXP2101 PEK INTSTS (I2C), not a GPIO. The 1.75C schematic
// does not route AXP_IRQ to a usable ESP32 pin. Asleep, the CPU is in
// light sleep; this runs after a timer / BOOT GPIO wake. Chord = PEK
// down while BOOT (GPIO0) is low, or BOOT still low when the short fires.
static PwrAct pollPwrEvent() {
  if (!gPmuOk) return PwrAct::None;
  const uint64_t st = gPmu.getIrqStatus();
  if (!st) return PwrAct::None;
  const bool press = gPmu.isPekeyNegativeIrq();
  const bool release = gPmu.isPekeyPositiveIrq();
  const bool tap = gPmu.isPekeyShortPressIrq();
  if (gPmu.isVbusInsertIrq() || gPmu.isVbusRemoveIrq()) gSleepVbusEdge = true;
  gPmu.clearIrqStatus();

  if (press) {
    gPwrHeld = true;
    if (digitalRead(BOOT_PIN) == LOW) gChordArmed = true;
  }
  if (release) gPwrHeld = false;
  if (!tap) {
    // Long-press release (no SHORT) must not leave the chord waiter hung.
    if (release) gChordArmed = false;
    return PwrAct::None;
  }

  const bool chord = gChordArmed || digitalRead(BOOT_PIN) == LOW;
  gChordArmed = false;
  gPwrHeld = false;
  return chord ? PwrAct::Settings : PwrAct::Sleep;
}

static void discardPwrEvents() {
  gChordArmed = false;
  gPwrHeld = false;
  if (!gPmuOk) return;
  gPmu.getIrqStatus();
  gPmu.clearIrqStatus();
}

static void armChordIfPwrHeld() {
  if (gPwrHeld && digitalRead(BOOT_PIN) == LOW) gChordArmed = true;
}

// #52 / #69 — asleep + charging: dim settings-style battery icon +
// percent under it (no disc). Asleep and not charging: fully off.
// Plug/unplug while asleep show/hide. Slow poll — present() only
// when the snap changes.
static void sleepPanelOff() {
  gfx->fillScreen(RGB565_BLACK);
  present();
  panel->setBrightness(0);
  panel->displayOff();
  gSleepChg = false;
}

static const int16_t kSleepBatScale = 2;
static const int16_t kSleepBatY = 190;
static const int16_t kSleepChgPctY = 248;
static_assert((kSleepBatScale & 1) == 0 && (kSleepBatY & 1) == 0 &&
                  (kSleepChgPctY & 1) == 0,
              "sleep charge chrome must be even");

static void drawSleepCharge(const BatSnap &s) {
  gfx->fillScreen(RGB565_BLACK);
  const uint16_t bg = RGB565_BLACK;
  const uint16_t outline = s.pct <= kBatWarnPct ? gfx->color565(180, 70, 70)
                                                : gfx->color565(80, 200, 140);
  const int16_t bw = (int16_t)(kBatBodyW * kSleepBatScale) & ~1;
  const int16_t nw = (int16_t)(kBatNubW * kSleepBatScale) & ~1;
  const int16_t x = ((LCD_WIDTH - (bw + nw)) / 2) & ~1;
  drawBatteryIcon(x, kSleepBatY, kSleepBatScale, s, bg, outline);
  char pct[8];
  if (!gPmuOk) {
    snprintf(pct, sizeof(pct), "pmu?");
  } else if (!s.ok || s.pct < 0) {
    snprintf(pct, sizeof(pct), "--");
  } else {
    snprintf(pct, sizeof(pct), "%d%%", (int)s.pct);
  }
  drawCentered(pct, kSleepChgPctY, 3, gfx->color565(160, 230, 190));
  present();
}

static void showSleepCharge(const BatSnap &s) {
  if (!gSleepChg) {
    panel->displayOn();
    panel->setBrightness(kSleepChgBright);
  }
  drawSleepCharge(s);
  gSleepChg = true;
  gBat = s;
}

static void applySleepFace(bool force) {
  const BatSnap s = readBattery();
  applyBatFlags(s);
  gSleepBatMs = millis();
  if (s.chg) {
    if (force || !gSleepChg || !batSame(s, gBat)) showSleepCharge(s);
    return;
  }
  if (force || gSleepChg) sleepPanelOff();
  gBat = s;
}

// #72 — AXP_IRQ is not an ESP GPIO, so PEK cannot EXT-wake from deep
// sleep (that would reboot every timer tick and drop PSRAM keep). Light
// sleep gates the CPU; INTSTS latches until the next I2C read. ~200 ms
// is plenty for a power key and keeps the board cool vs the old 50 Hz
// busy-poll. BOOT (GPIO0) GPIO-wakes so BOOT+PWR is not a tick late.
// #61 short BOOT (no PEK) still wakes. fw 32 / #96: CST9217 INT is
// **not** a wake source — glass tap must not raise the UI. Awake /
// asleep BOOT+PWR is still settings.
static const uint64_t kSleepPollUs = 200000;

static void armSleepWake() {
  pinMode(BOOT_PIN, INPUT_PULLUP);
  pinMode(TP_INT, INPUT_PULLUP);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup(kSleepPollUs);
  gpio_wakeup_enable((gpio_num_t)BOOT_PIN, GPIO_INTR_LOW_LEVEL);
  // #96: do not gpio_wakeup_enable TP_INT.
  esp_sleep_enable_gpio_wakeup();
}

static void sleepCpuUntilEvent() {
  armSleepWake();
  // Radio should already be off (enterSleep). If something brought
  // STA back, drop it and retry — do not light-sleep with Wi-Fi up.
  esp_err_t err = esp_light_sleep_start();
  if (err != ESP_OK && WiFi.getMode() != WIFI_OFF) {
    sleepWifiOff();
    armSleepWake();
    err = esp_light_sleep_start();
  }
  gpio_wakeup_disable((gpio_num_t)BOOT_PIN);
  gpio_wakeup_disable((gpio_num_t)TP_INT);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  pinMode(TP_INT, INPUT_PULLUP);
  // I2C is shared; a gated bus after light sleep would miss the next PEK.
  Wire.begin(IIC_SDA, IIC_SCL);
  if (err != ESP_OK) delay(50);
}

// fw 55: while asleep AND charging, re-read the battery once a minute so
// the shown % follows the charge. Before, it only refreshed on USB plug /
// unplug, so hours on the charger showed no change and the gap then
// raced up ~1%/s after wake. Charging means USB power, so this costs no
// battery; unplugged sleep still never polls.
static const uint32_t kSleepChgRefreshMs = 60000;

static void pollSleepChrome() {
  if (!gAsleep) return;
  if (gSleepVbusEdge) {
    gSleepVbusEdge = false;
    applySleepFace(true);
    return;
  }
  if (gSleepChg && millis() - gSleepBatMs >= kSleepChgRefreshMs) {
    applySleepFace(false);
  }
}

// #61 — short BOOT while asleep wakes the previous face (same as PWR
// wake). Wait TAP_MS / PEK so a BOOT+PWR overlap is still settings, not
// this path. After wake, wait for BOOT release so it cannot become PTT
// or an idle/reply tap on the next loop.
static bool pollAsleepBootWake() {
  if (digitalRead(BOOT_PIN) != LOW) return false;
  const uint32_t t0 = millis();
  while (digitalRead(BOOT_PIN) == LOW && millis() - t0 < TAP_MS) {
    const PwrAct act = pollPwrEvent();
    if (act != PwrAct::None) {
      handlePwrAct(act);
      return true;
    }
    delay(10);
  }
  if (gChordArmed) {
    const uint32_t c0 = millis();
    while (gChordArmed && millis() - c0 < 2000) {
      const PwrAct act = pollPwrEvent();
      if (act != PwrAct::None) {
        handlePwrAct(act);
        return true;
      }
      delay(10);
    }
    gChordArmed = false;
  }
  if (!gAsleep) return true;
  Serial.println("wake boot");
  wakeFromSleep();
  waitBootReleased();
  discardPwrEvents();
  return true;
}

static void runAsleepWait() {
  pollSleepChrome();
  if (pollAsleepBootWake()) return;
  // #96: glass tap is ignored while asleep. Held BOOT would GPIO-wake
  // immediately — do not light-sleep-spin.
  if (digitalRead(BOOT_PIN) == LOW) {
    delay(20);
    return;
  }
  sleepCpuUntilEvent();
}

// Light sleep, not a 50 Hz PEK busy-poll. stopOrb first (gfx is core 0).
// Keep gScreen so wake restores the face. #52 / #69: if charging, paint
// the battery-icon chrome once. Further % ticks wait for VBUS insert/
// remove (drain fix beats continuous asleep updates). Unplug still goes
// fully off. PA drops. fw 29 always WIFI_OFFs — STA + 200 ms light
// sleep rebooted after ~40–60 s (beacon loss / reconnect TX). Wake
// begins the MRU join off the utter path.
static void enterSleep() {
  if (gAsleep) return;
  finishLatencyReport();  // never drop Wi-Fi under its TLS
  dropTlsPreconnect();    // #104 / #148: never keep TLS across WIFI_OFF sleep
  stopWifiAdd(false);
  phoneRadioOffNow();
  gStopPlay = true;
  stopOrb();
  gAsleep = true;
  gSleepChg = false;
  gSleepVbusEdge = false;
  applySleepFace(true);
  digitalWrite(PA, LOW);
  sleepWifiOff();
  Serial.println(gWifiSleeping ? "sleep wifi off" : "sleep");
  Serial.flush();
}

static void wakeFromSleep() {
  if (!gAsleep) return;
  noteIdleActivity();
  ensureAwake();
  gCritGraceUntil = millis() + kCritGraceMs;
  if (gScreen == Screen::Settings) {
    showSettings();
  } else if (gScreen == Screen::Reply && gLastReply.length()) {
    resetReplyTouch();
    paintSpeech(false, true);
  } else {
    gScreen = Screen::Idle;
    startOrb(OrbMode::Idle);
  }
  Serial.println("wake");
}

static void handlePwrAct(PwrAct act) {
  if (act == PwrAct::None) return;
  noteIdleActivity();
  if (act == PwrAct::Settings) {
    ensureAwake();
    gStopPlay = true;
    if (gScreen == Screen::Settings) {
      hideSettings();
    } else if (gScreen == Screen::Idle || gScreen == Screen::Reply) {
      showSettings();
    }
    waitBootReleased();
    discardPwrEvents();
    return;
  }
  if (gAsleep) wakeFromSleep();
  else enterSleep();
}

// #59 — auto-sleep only from idle / last-reply. Settings stays so they
// can read the meter and plug in. Mid-listen / think / play / OTA
// must not sleep (OTA especially — do not brick a half-write).
static bool canCritSleep() {
  if (!gBatCrit || gAsleep || gOtaBusy) return false;
  if (gOrb == OrbMode::Listening || gOrb == OrbMode::Thinking) return false;
  if (gAudioPlaying || gReplaying || gTurnLive) return false;
  if (gScreen == Screen::Settings) return false;
  if (gCritGraceUntil && (int32_t)(millis() - gCritGraceUntil) < 0) {
    return false;
  }
  return true;
}

static void showLowThenSleep() {
  drawLowFace();
  delay(700);
  discardPwrEvents();
  enterSleep();
}

static void pollAwakeBattery() {
  if (gAsleep || gOtaBusy) return;
  const uint32_t now = millis();
  if (now - gBatMs < kBatPollMs) return;
  gBatMs = now;
  const BatSnap s = readBattery();
  const bool wasWarn = gBatWarn;
  applyBatFlags(s);
  if (settingsShowsBattery()) {
    presentSettingsBat(s);
    gBat = s;
  } else {
    gBat = s;
    if (gBatWarn != wasWarn && gScreen == Screen::Reply && !gTurnLive &&
        !gAudioPlaying && !gReplaying) {
      paintSpeech(false, true);
    }
  }
  if (canCritSleep()) {
    Serial.println("bat crit");
    showLowThenSleep();
  }
}

// #60 — same enterSleep as short PWR. Mid-listen / think / first-play /
// Replay / OTA must not sleep. Settings may (they walked away). Bat /
// Wi-Fi / IMU ticks do not reset gIdleAt. fw 35: first-play END /
// last-reply resets gIdleAt so they get a full window to read —
// do not enterSleep when playback ends. 0 seconds = disabled.
static bool canIdleSleep() {
  if (!gIdleSec || gAsleep || gOtaBusy || gWifiAddOpen) return false;
  if (gOrb == OrbMode::Listening || gOrb == OrbMode::Thinking) return false;
  if (gAudioPlaying || gReplaying || gTurnLive) return false;
  const uint32_t limitMs = (uint32_t)gIdleSec * 1000u;
  return (int32_t)(millis() - gIdleAt) >= (int32_t)limitMs;
}

static void pollCpuIdle() {
  const bool busy = gTurnLive || gAudioPlaying || gReplaying || gOtaBusy || gWifiAddOpen || gLatencyBusy ||
                    gPreBusy.load() || gOrbTask != nullptr ||
                    digitalRead(BOOT_PIN) == LOW || millis() - gIdleAt < kCpuBusyHoldMs;
  setCpuMhz(busy ? kCpuFullMhz : kCpuIdleMhz);
}

static void pollIdleSleep() {
  if (!canIdleSleep()) return;
  Serial.println("idle sleep");
  enterSleep();
}

static void showLastReply() {
  if (!gLastReply.length() && gSpeechBody.length()) gLastReply = gSpeechBody;
  if (!gLastReply.length()) {
    gScreen = Screen::Idle;
    startOrb(OrbMode::Idle);
    return;
  }
  if (gSpeechBody != gLastReply) {
    wrapSpeech("", gLastReply);
    gSpeechScroll = 0;
  }
  resetReplyTouch();
  paintSpeech(false, true);
  gScreen = Screen::Reply;
  // fw 35: full idle window to read karaoke / ask again.
  // Do not enterSleep here — PWR still force-sleeps.
  noteIdleActivity();
}

static void goIdle() {
  endTurnAudio();
  gStopPlay = false;
  gReplaying = false;
  gScreen = Screen::Idle;
  gSpeechScroll = 0;
  startOrb(OrbMode::Idle);
}

static bool rotIsAuto() { return gRotPref == kRotAuto; }

static const char *rotPrefLabel() {
  if (rotIsAuto()) return "auto";
  static const char *kDeg[] = {"0", "90", "180", "270"};
  return gRotPref <= 3 ? kDeg[gRotPref] : "?";
}

static void persistRotPref() { prefs.putUChar("rot", gRotPref); }
static void persistRotSnap() { prefs.putUChar("rotSnap", gRot); }
static void persistMute() { prefs.putBool("mute", gMute); }
static void persistBrt() { prefs.putUChar("brt", gBrt); }

// fw 59: NVS `ribbon` holds the theme bytes (pebble_ribbon::decode format,
// the same bytes the gallery and the app encode). From the app over Bluetooth
// or from utter META. Loop task only. Unchanged theme = no NVS write.
static bool setRibbonTheme(const uint8_t *bytes, size_t size, const char *source) {
  pebble_ribbon::Theme t;
  if (!pebble_ribbon::decode(bytes, size, t)) return false;
  if (t == gRibbonSaved) return true;
  gRibbonSaved = t;
  prefs.putBytes("ribbon", bytes, size);
  queueRibbonTheme(t);
  Serial.printf("%s ribbon n=%d\n", source, int(t.n));
  return true;
}

// A restart would otherwise lose the thread: tapping BOOT brings this back, and
// holding from there continues it. Runs after playback, once per turn. Wi-Fi
// passwords share this small partition, so they always win the space.
static const size_t kSavedReplyMax = 2000;
static const size_t kNvsSpareEntries = 140;
static String gSavedReply;
static void saveLastReply() {
  String reply = gLastReply;
  if (reply.length() > kSavedReplyMax) {
    size_t cut = kSavedReplyMax;
    while (cut && (uint8_t(reply[cut]) & 0xC0) == 0x80) --cut;  // Whole UTF-8 characters.
    reply = reply.substring(0, cut);
  }
  if (reply == gSavedReply || prefs.freeEntries() < kNvsSpareEntries) return;
  if (prefs.putString("lastReply", reply) == reply.length()) gSavedReply = reply;
}
static void persistVol() { prefs.putUChar("vol", gVol); }
static uint16_t snapIdleSec(uint32_t sec) {
  if (sec == 0) return 0;
  uint16_t best = kIdlePresets[0];
  uint32_t bestD = sec > best ? sec - best : best - sec;
  for (uint8_t i = 1; i < kIdlePresetN; i++) {
    const uint16_t p = kIdlePresets[i];
    const uint32_t d = sec > p ? sec - p : p - sec;
    if (d < bestD) {
      best = p;
      bestD = d;
    }
  }
  return best;
}

static uint16_t idleSecFromOldMinutes(uint8_t mins) {
  if (mins == 0) return 0;
  return snapIdleSec((uint32_t)mins * 60u);
}

// Source of truth is `idleSec`. Also write old `idle` minutes so a
// downgrade to fw 28 still has a nearby timeout (30s → 1).
static void persistIdle() {
  prefs.putUShort("idleSec", gIdleSec);
  uint8_t mins = 0;
  if (gIdleSec) {
    uint32_t m = ((uint32_t)gIdleSec + 59u) / 60u;
    if (m < 1) m = 1;
    if (m > 60) m = 60;
    mins = (uint8_t)m;
  }
  prefs.putUChar("idle", mins);
}

// Serial / migrate: `off`/`0`; `30s`; `1m`; bare 30/60/120/300/600/900
// are seconds; other 1–60 are old minutes (snap to nearest preset).
static bool parseIdleArg(const String &arg, uint16_t *sec) {
  if (!sec) return false;
  String a = arg;
  a.trim();
  a.toLowerCase();
  if (!a.length()) return false;
  if (a == "off") {
    *sec = 0;
    return true;
  }
  bool isSec = false;
  bool isMin = false;
  if (a.endsWith("s")) {
    isSec = true;
    a.remove(a.length() - 1);
  } else if (a.endsWith("m")) {
    isMin = true;
    a.remove(a.length() - 1);
  }
  a.trim();
  if (!a.length()) return false;
  for (unsigned i = 0; i < a.length(); i++) {
    if (a[i] < '0' || a[i] > '9') return false;
  }
  const long n = a.toInt();
  if (n < 0) return false;
  if (n == 0) {
    *sec = 0;
    return true;
  }
  uint32_t raw;
  if (isSec) raw = (uint32_t)n;
  else if (isMin) raw = (uint32_t)n * 60u;
  else if (n == 30 || n == 60 || n == 120 || n == 300 || n == 600 || n == 900) {
    raw = (uint32_t)n;
  } else if (n <= 60) {
    raw = (uint32_t)n * 60u;
  } else {
    raw = (uint32_t)n;
  }
  *sec = snapIdleSec(raw);
  return true;
}

static uint8_t clampBrt(int n) {
  if (n < (int)kBrtMin) return kBrtMin;
  if (n > (int)kBrtMax) return kBrtMax;
  return (uint8_t)n;
}

static uint8_t clampVol(int n) {
  if (n < 0) return 0;
  if (n > (int)kVolMax) return kVolMax;
  return (uint8_t)n;
}

static uint16_t clampIdleSec(uint32_t n) { return snapIdleSec(n); }

// ES8311 I2C — loop/setup only. Never from the orb or playPcm.
// META desk sync (#58) may call once before first AUDIO.
static void applyVol() {
  if (!gEs) return;
  // fw 53: 100% = 0 dB (no digital boost); old linear map clipped above ~75.
  es8311_voice_volume_set(gEs, pebble_volume::codecVolumeArg(gVol), nullptr);
}

static void setBrt(int n) {
  const uint8_t v = clampBrt(n);
  if (v != gBrt) {
    gBrt = v;
    persistBrt();
  }
  applyBright();
  noteIdleActivity();
}

static void setVol(int n) {
  const uint8_t v = clampVol(n);
  if (v != gVol) {
    gVol = v;
    persistVol();
  }
  applyVol();
  noteIdleActivity();
}

static void bumpBrt(int dir) { setBrt((int)gBrt + dir * (int)kLevelStep); }
static void bumpVol(int dir) { setVol((int)gVol + dir * (int)kLevelStep); }

static void setIdleSec(uint16_t n) {
  const uint16_t v = clampIdleSec(n);
  if (v != gIdleSec) {
    gIdleSec = v;
    persistIdle();
  }
  noteIdleActivity();
}

// Stepper order: off ↔ 30s ↔ 1m ↔ 2m ↔ 5m ↔ 10m ↔ 15m. Clamp, no wrap
// (same as bright/vol). Left is less time / off.
static int idlePresetIndex() {
  if (gIdleSec == 0) return -1;
  for (uint8_t i = 0; i < kIdlePresetN; i++) {
    if (kIdlePresets[i] == gIdleSec) return (int)i;
  }
  return 0;
}

static void bumpIdle(int dir) {
  int i = idlePresetIndex();
  if (dir < 0) {
    if (i < 0) return;
    if (i == 0) setIdleSec(0);
    else setIdleSec(kIdlePresets[i - 1]);
    return;
  }
  if (i < 0) {
    setIdleSec(kIdlePresets[0]);
    return;
  }
  if (i + 1 < (int)kIdlePresetN) setIdleSec(kIdlePresets[i + 1]);
}

static void refreshSettingsIfOpen() {
  if (gScreen == Screen::Settings && gSetPane != SetPane::Fw) showSettings();
}

static void cycleRotPref() {
  if (gRotPref >= kRotAuto) {
    gRotPref = 0;
    gRot = 0;
  } else if (gRotPref == 3) {
    gRotPref = kRotAuto;
  } else {
    gRotPref = (uint8_t)(gRotPref + 1);
    gRot = gRotPref;
  }
}

static bool setRotPref(int n) {
  if (n < 0 || n > (int)kRotAuto) return false;
  gRotPref = (uint8_t)n;
  if (gRotPref <= 3) gRot = gRotPref;
  return true;
}

// Apply live gRot (0–3) and persist the preference. Preserve cold startup;
// otherwise Serial ROT goes idle.
static void applyRot() {
  const bool startup = (gOrb == OrbMode::Startup);
  stopOrb();
  gfx->setRotation(gRot);
  persistRotPref();
  if (rotIsAuto()) persistRotSnap();
  noteIdleActivity();
  if (startup) startOrb(OrbMode::Startup);
  else goIdle();
}

// Snap while staying on the current face (Auto). Stop the orb first —
// gfx is core 0; this runs on the loop task.
static void applyLiveRot(uint8_t r) {
  r &= 3;
  if (r == gRot) return;
  const OrbMode om = gOrb;
  const bool settings = (gScreen == Screen::Settings);
  const bool reply = (gScreen == Screen::Reply);
  stopOrb();
  gRot = r;
  gfx->setRotation(gRot);
  persistRotSnap();
  Serial.printf("auto snap %d\n", gRot);
  if (settings) {
    showSettings();
    return;
  }
  if (reply) {
    resetReplyTouch();
    paintSpeech(false, true);
    return;
  }
  startOrb(om == OrbMode::Off ? OrbMode::Idle : om);
}

// QMI8658 on the shared I2C bus (Waveshare 1.75C: 0x6B, SDA 15 / SCL 14).
// Accel-only low-power 21 Hz. Gyro stays off — no high-rate fusion.
// Sample from the loop task only (same core as touch/PMU I2C).
static bool initImu() {
  if (!gImu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL)) {
    Serial.println("QMI8658 missing");
    return false;
  }
  gImu.disableGyroscope();
  gImu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G,
                           SensorQMI8658::ACC_ODR_LOWPOWER_21Hz,
                           SensorQMI8658::LPF_MODE_0);
  gImu.enableAccelerometer();
  Serial.printf("QMI8658 id 0x%x\n", gImu.getChipID());
  return true;
}

// IMU chip +X/+Y → panel-native (rot=0 framebuffer). +Z is out of the
// glass (az ≈ +1 g screen-up). fw 16 identity snapped one quadrant too
// far clockwise on the aluminum 1.75C (#44). 90° CCW: (ix, iy) → (-iy, ix)
// subtracts 90° from atan2(nx, ny) so gravity → gRot matches the case.
// Still only 0/90/180/270 — do not invent a fifth framebuffer angle.
static void imuToNative(float ix, float iy, float *nx, float *ny) {
  *nx = -iy;
  *ny = ix;
}

static float angDiffDeg(float a, float b) {
  float d = a - b;
  while (d > 180.0f) d -= 360.0f;
  while (d < -180.0f) d += 360.0f;
  return d;
}

static uint8_t gravityToRot(float nx, float ny) {
  // 0° = native +Y down (rot 0); 90° = native +X down (rot 1).
  const float deg = atan2f(nx, ny) * (180.0f / 3.14159265f);
  if (deg >= -45.0f && deg < 45.0f) return 0;
  if (deg >= 45.0f && deg < 135.0f) return 1;
  if (deg >= 135.0f || deg < -135.0f) return 2;
  return 3;
}

static float rotCenterDeg(uint8_t r) {
  static const float kC[4] = {0.0f, 90.0f, 180.0f, -90.0f};
  return kC[r & 3];
}

static bool autoRotFrozen() {
  // Hold-to-talk, karaoke / first play, local Replay, and display sleep.
  // Thinking also freezes in practice because postUtterance blocks loop().
  return gAsleep || gOrb == OrbMode::Listening || gAudioPlaying ||
         gReplaying || gTurnLive;
}

static void pollAutoRot() {
  if (!rotIsAuto() || !gImuOk || autoRotFrozen()) return;

  static uint32_t lastMs = 0;
  static float filtX = 0, filtY = 0;
  static bool filtOn = false;
  static int8_t cand = -1;
  static uint32_t candMs = 0;
  const uint32_t now = millis();
  if (now - lastMs < 66) return; // ~15 Hz software sample of 21 Hz ODR
  lastMs = now;

  if (!gImu.getDataReady()) return;
  float ix, iy, iz;
  if (!gImu.getAccelerometer(ix, iy, iz)) return;
  (void)iz;
  float nx, ny;
  imuToNative(ix, iy, &nx, &ny);
  if (!filtOn) {
    filtX = nx;
    filtY = ny;
    filtOn = true;
  } else {
    filtX = 0.4f * nx + 0.6f * filtX;
    filtY = 0.4f * ny + 0.6f * filtY;
  }

  const float inplane = sqrtf(filtX * filtX + filtY * filtY);
  // Flat on the desk: gravity is along Z; ignore noisy XY.
  if (inplane < 0.35f) {
    cand = -1;
    return;
  }

  const uint8_t nearest = gravityToRot(filtX, filtY);
  if (nearest == gRot) {
    cand = -1;
    return;
  }
  const float deg = atan2f(filtX, filtY) * (180.0f / 3.14159265f);
  // Stay until clearly into the next quadrant (~20° past 45°).
  if (fabsf(angDiffDeg(deg, rotCenterDeg(gRot))) < 65.0f) {
    cand = -1;
    return;
  }
  if (cand != (int8_t)nearest) {
    cand = (int8_t)nearest;
    candMs = now;
    return;
  }
  if (now - candMs < 300) return; // 200–400 ms debounce
  applyLiveRot(nearest);
  cand = -1;
}

// Inverse of Arduino_Canvas::writePixelPreclipped for _rotation 0–3.
// Touch after setMirrorXY(true,true) is native framebuffer; drawing uses gRot.
static void nativeToLogical(int16_t nx, int16_t ny, int16_t *lx, int16_t *ly) {
  const int16_t maxx = LCD_WIDTH - 1;
  const int16_t maxy = LCD_HEIGHT - 1;
  switch (gRot & 3) {
    case 1:
      *lx = ny;
      *ly = maxy - nx;
      break;
    case 2:
      *lx = maxx - nx;
      *ly = maxy - ny;
      break;
    case 3:
      *lx = maxx - ny;
      *ly = nx;
      break;
    default:
      *lx = nx;
      *ly = ny;
      break;
  }
}

static void handleFwTap(int16_t x, int16_t y) {
  if (gFwUi == FwUi::Checking) return;
  if (ui::hit(x, y, ui::backX, ui::backY, ui::backR+6)) {
    gSetPane = SetPane::Device;
    gFwUi = FwUi::Idle;
    gFwRemote = 0;
    showSettings();
    return;
  }
  if (gFwUi == FwUi::Newer) {
    if (inDisc(x, y, kFwNoCx, kFwYesCy, kFwYesR)) {
      gFwUi = FwUi::Idle;
      gFwRemote = 0;
      drawFwPane();
      Serial.println("fw ota cancel");
      return;
    }
    if (inDisc(x, y, kFwYesCx, kFwYesCy, kFwYesR)) {
      confirmFwOta();
      return;
    }
    // Empty chrome keeps the confirm — do not dismiss Yes/Cancel.
    return;
  }
  if (inFwPill(x, y)) {
    checkFwUpdate();
    return;
  }
}

static void handleSettingsTap(int16_t x, int16_t y) {
  noteIdleActivity();
  if (gSetPane == SetPane::Fw) { handleFwTap(x, y); return; }
  if (gSetPane == SetPane::WifiAdd) {
    if (ui::hit(x, y, ui::backX, ui::backY, ui::backR+6)) {
      stopWifiAdd(true);
      gSetPane = SetPane::Device;
      showSettings();
    }
    return;
  }
  if (ui::hit(x, y, ui::backX, ui::backY, ui::backR+6)) {
    if (gSetPane == SetPane::Main) hideSettings();
    else { gSetPane = SetPane::Main; showSettings(); }
    return;
  }
  if (gSetPane == SetPane::Main) {
    switch (ui::homeTarget(x, y)) {
      case 0: gSetPane = SetPane::Sound; break;
      case 1: gSetPane = SetPane::Display; break;
      case 2: gSetPane = SetPane::Sleep; break;
      case 3: gSetPane = SetPane::Device; break;
      default: return;
    }
    showSettings();
    return;
  }
  bool changed = false;
  const int direction = ui::stepTarget(x, y, gSetPane == SetPane::Sleep ? 242 : 212);
  if (gSetPane == SetPane::Sound) {
    if (direction) { bumpVol(direction); changed = true; }
    else if (ui::valueTarget(x, y)) {
      gMute = !gMute; persistMute(); changed = true;
    }
  } else if (gSetPane == SetPane::Display) {
    if (direction) { bumpBrt(direction); changed = true; }
    else if (ui::valueTarget(x, y)) {
      cycleRotPref(); persistRotPref();
      if (rotIsAuto()) persistRotSnap();
      gfx->setRotation(gRot);
      changed = true;
    }
  } else if (gSetPane == SetPane::Sleep) {
    if (direction) { bumpIdle(direction); changed = true; }
  } else if (gSetPane == SetPane::Device && ui::wifiRetryTarget(x, y)) {
    if (startWifiSearch()) changed = true;
  } else if (gSetPane == SetPane::Device && ui::wifiAddTarget(x, y)) {
    startWifiAdd();
  } else if (gSetPane == SetPane::Device && ui::valueTarget(x, y)) {
    gSetPane = SetPane::Fw; gFwUi = FwUi::Idle; gFwRemote = 0;
    changed = true;
  }
  if (changed) showSettings();
}

static bool readRawTouch(int16_t *nx, int16_t *ny) {
  if (!gTouchOk) return false;
  int16_t x[2], y[2];
  const uint8_t n = gTouch.getPoint(x, y, 1);
  if (!n) return false;
  *nx = x[0];
  *ny = y[0];
  return true;
}

static bool gSetFinger = false;
static int16_t gSetFingerX = 0, gSetFingerY = 0;
static bool gSetMoved = false;
static uint8_t gSetGone = 0;
static uint32_t gSetIgnoreUntil = 0;

static void resetSettingsTouch() {
  gSetFinger = false;
  gSetGone = 0;
  gSetMoved = false;
  gSetIgnoreUntil = millis() + TAP_MS;
}

static void pollSettingsTouch() {
  if (gScreen != Screen::Settings || !gTouchOk || millis() < gSetIgnoreUntil) return;
  int16_t nx, ny, lx, ly;
  const bool down = readRawTouch(&nx, &ny);
  if (down) {
    nativeToLogical(nx, ny, &lx, &ly);
    gSetGone = 0;
    noteIdleActivity();
    if (!gSetFinger) {
      gSetFinger = true;
      gSetFingerX = lx; gSetFingerY = ly;
      gSetMoved = false;
    } else if (abs((int)lx-gSetFingerX) > 12 || abs((int)ly-gSetFingerY) > 12) {
      gSetMoved = true;
    }
    return;
  }
  if (!gSetFinger || ++gSetGone < 2) return;
  const bool moved = gSetMoved;
  const int16_t tx = gSetFingerX, ty = gSetFingerY;
  gSetFinger = false; gSetGone = 0; gSetMoved = false;
  gSetIgnoreUntil = millis() + TAP_MS;
  if (!moved) handleSettingsTap(tx, ty);
}

static void freeLastPcm() {
  if (gLastPcm) {
    free(gLastPcm);
    gLastPcm = nullptr;
  }
  gLastPcmLen = 0;
}

static void freePendPcm() {
  if (gPendPcm) {
    free(gPendPcm);
    gPendPcm = nullptr;
  }
  gPendPcmLen = 0;
  gPendPcmCap = 0;
  gPendKeepFull = false;
}

static bool appendPendPcm(const uint8_t *d, size_t n) {
  if (!d || !n) return true;
  if (gPendPcmLen >= kReplayMaxBytes) {
    if (!gPendKeepFull) {
      gPendKeepFull = true;
      Serial.println("utter pcm keep full");
    }
    return true;
  }
  if (!gPendPcm) {
    gPendPcmCap = kReplayMaxBytes;
    gPendPcm = (uint8_t *)ps_malloc(gPendPcmCap);
    if (!gPendPcm) {
      gPendPcmCap = (size_t)SAMPLE_RATE * 2 * 30;
      gPendPcm = (uint8_t *)ps_malloc(gPendPcmCap);
      if (!gPendPcm) {
        gPendPcmCap = 0;
        Serial.println("utter pcm keep alloc fail");
        return false;
      }
      Serial.println("utter pcm keep 30s fallback");
    }
    gPendPcmLen = 0;
  }
  size_t room = gPendPcmCap - gPendPcmLen;
  if (n > room) {
    n = room;
    if (!gPendKeepFull) {
      gPendKeepFull = true;
      Serial.println("utter pcm keep full");
    }
  }
  if (n) {
    memcpy(gPendPcm + gPendPcmLen, d, n);
    gPendPcmLen += n;
  }
  return true;
}

static void commitPendPcm() {
  freeLastPcm();
  if (!gPendPcmLen) {
    freePendPcm();
    return;
  }
  gLastPcm = gPendPcm;
  gLastPcmLen = gPendPcmLen;
  gLastPcmMs = millis();
  gPendPcm = nullptr;
  gPendPcmLen = 0;
  gPendPcmCap = 0;
  gPendKeepFull = false;
  Serial.printf("utter keep %u ms\n",
                (unsigned)((gLastPcmLen * 1000ul) / (SAMPLE_RATE * 2)));
}

static bool canReplay() {
  return gLastPcm && gLastPcmLen && !gMute;
}

static bool showStopBtn() { return gAudioPlaying && !gMute; }
static bool showReplayBtn() {
  return !gAudioPlaying && canReplay() && !gTurnLive;
}
static bool showTransport() { return showStopBtn() || showReplayBtn(); }

static void endTurnAudio() {
  gAudioPlaying = false;
  gTurnLive = false;
  // Only playPcm's first successful i2s.write records gRttLastMs.
  // Mute / no AUDIO / cancel must not POST a time-to-END.
  if (!gRttHaveMs) clearRttClock();
  else gRttStartMs = 0;
  // fw 35: stream END / keep finished — reset idle, stay on
  // last-reply. Do not enterSleep.
  noteIdleActivity();
}

static void pushSpeechLine(const String &line) {
  if (!line.length() || gSpeechN >= kSpeechMaxLines) return;
  gSpeechLines[gSpeechN++] = line;
}

static void wrapSpeech(const String &eyebrow, const String &body) {
  gfx->setTextSize(2);
  gfx->setTextWrap(false);
  gSpeechN = 0;
  gSpeechEyebrow = eyebrow.length() > 0;
  if (gSpeechEyebrow) pushSpeechLine(eyebrow);
  String word, line;
  for (unsigned i = 0; i <= body.length(); i++) {
    const char ch = i < body.length() ? body[i] : ' ';
    if (ch == ' ' || ch == '\n' || i == body.length()) {
      String trial = line.length() ? line + " " + word : word;
      int16_t x1, y1;
      uint16_t tw, th;
      gfx->getTextBounds(trial.c_str(), 0, 0, &x1, &y1, &tw, &th);
      if (tw > kSpeechMaxW && line.length()) {
        pushSpeechLine(line);
        line = word;
      } else {
        line = trial;
      }
      word = "";
      if (ch == '\n' && line.length()) {
        pushSpeechLine(line);
        line = "";
      }
    } else {
      word += ch;
    }
  }
  if (line.length()) pushSpeechLine(line);
  gSpeechBody = body;
}

static void clampSpeechScroll() {
  const int maxS = gSpeechN > kSpeechVis ? gSpeechN - kSpeechVis : 0;
  if (gSpeechScroll < 0) gSpeechScroll = 0;
  if (gSpeechScroll > maxS) gSpeechScroll = maxS;
}

// Right-pointing play triangle. Even horizontal spans from a vertical
// base (centroid ~cx). No font glyph — the fw 13 C-arrow read broken.
static void drawPlayTriangle(int16_t cx, int16_t cy, uint16_t color) {
  const int16_t w = 20;
  const int16_t h = 24;
  const int16_t x0 = (cx - 8) & ~1;
  const int16_t y0 = (cy - h / 2) & ~1;
  const int16_t bands = h / 2;
  const int16_t midBand = bands / 2;
  for (int16_t dy = 0; dy < h; dy += 2) {
    const int16_t band = dy / 2;
    const int16_t fromEnd =
        (band < midBand) ? (int16_t)(band + 1) : (int16_t)(bands - band);
    int16_t span = (int16_t)((int32_t)w * fromEnd / midBand);
    span &= ~1;
    if (span < 2) span = 2;
    fillEven(x0, y0 + dy, span, 2, color);
  }
}

static void drawStopSquare(int16_t cx, int16_t cy, uint16_t color) {
  fillEven(cx - 10, cy - 10, 20, 20, color);
}

// Top of the reply text: centred on the glass when it fits on one page, kept
// above the Replay button, otherwise the top of the page. Shared by the
// finished-reply screen and the live Talking text so they line up exactly.
static int16_t speechTopFor(int lines, bool transport) {
  if (lines > kSpeechVis) return kSpeechTop;
  const int16_t totalH = (int16_t)(lines * kSpeechLineH);
  int16_t y0 = ((LCD_HEIGHT - totalH) / 2) & ~1;
  if (transport && y0 + totalH > kRepeatY - 8) y0 = (kRepeatY - 8 - totalH) & ~1;
  if (y0 < kSpeechTop) y0 = kSpeechTop;
  return y0;
}

static void paintSpeech(bool followEnd, bool showRepeat) {
  // Touch/Stop can request a repaint from playPcm too. Keep those handlers
  // running, but do not blit while testing stream audio without display work.
  if (gHoldStreamDisplay) return;
  ensureAwake();
  stopOrb();
  applyBright();
  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextSize(2);
  gfx->setTextWrap(false);

  if (followEnd && gSpeechN > kSpeechVis) {
    gSpeechScroll = gSpeechN - kSpeechVis;
  }
  clampSpeechScroll();

  const int first = gSpeechScroll;
  int last = first + kSpeechVis;
  if (last > gSpeechN) last = gSpeechN;

  // fw 62: paint crisp 4-bit antialiased text + glass Replay/Stop disc into
  // gGlassBgFb and run OrbMode::Reply so the chromatic glass bezel stays alive
  // at 30-50+ FPS around the answer (with refractive ripple on fresh replies!).
  if (glassRenderer() && gGlassBgFb) {
    std::memset(gGlassBgFb, 0, size_t(LCD_WIDTH) * size_t(LCD_HEIGHT) * sizeof(uint16_t));
    const bool transport = showRepeat && showTransport();
    const bool useBold = (gSpeechN <= 5) && !gSpeechEyebrow;
    bool fitsBold = useBold;
    if (fitsBold) {
      for (int i = first; i < last; ++i) {
        if (pebble_glass::textWidth4(gSpeechLines[i].c_str(), pebble_glass::fontBody) > 304) {
          fitsBold = false;
          break;
        }
      }
    }
    const pebble_glass::Font4 &font = fitsBold ? pebble_glass::fontBody : pebble_glass::fontCaption;
    const int lineH = fitsBold ? 38 : 30;
    const int visCount = last - first;
    const int totalH = visCount * lineH;
    int y0 = (LCD_HEIGHT - totalH) / 2;
    if (transport && y0 + totalH > kRepeatY - 12) y0 = kRepeatY - 12 - totalH;
    if (y0 < 78) y0 = 78;

    for (int i = first; i < last; ++i) {
      const char *lineStr = gSpeechLines[i].c_str();
      const int tw = pebble_glass::textWidth4(lineStr, font);
      const int lx = std::max(54, (LCD_WIDTH - tw) / 2);
      const bool isEyebrow = (i == 0 && gSpeechEyebrow && first == 0);
      pebble_glass::drawText4(gGlassBgFb, lineStr, lx, y0 + (i - first) * lineH, font,
                              isEyebrow ? 130 : 244, isEyebrow ? 195 : 247, isEyebrow ? 255 : 252, 255);
    }

    if (gSpeechScroll > 0 && !gBatWarn) {
      bgFillRect(gGlassBgFb, 227, 56, 12, 4, pebble_glass::packRgb565(95, 165, 240));
    }
    if (gSpeechN > first + kSpeechVis) {
      bgFillRect(gGlassBgFb, 227, 344, 12, 4, pebble_glass::packRgb565(95, 165, 240));
    }
    if (transport) {
      bgFillDisc(gGlassBgFb, kBtnCx, kBtnCy, kBtnR, pebble_glass::packRgb565(22, 34, 52));
      if (showStopBtn()) {
        bgFillRect(gGlassBgFb, kBtnCx - 10, kBtnCy - 10, 20, 20, pebble_glass::packRgb565(255, 165, 110));
      } else {
        bgDrawPlayTriangle(gGlassBgFb, kBtnCx, kBtnCy, pebble_glass::packRgb565(205, 232, 255));
      }
    }
    if (gBatWarn) {
      const char *low = "Low battery";
      const int lw = pebble_glass::textWidth4(low, pebble_glass::fontCaption);
      pebble_glass::drawText4(gGlassBgFb, low, (LCD_WIDTH - lw) / 2, 58,
                              pebble_glass::fontCaption, 240, 185, 105, 235);
    }
    gGlassRenderer->rebuildBgMask(gGlassBgFb);
    gGlassForceFull.store(true);
    startOrb(OrbMode::Reply);
    return;
  }

  const int16_t y0 = speechTopFor(gSpeechN, showRepeat && showTransport());

  int16_t y = y0;
  for (int i = first; i < last; i++) {
    int16_t x1, y1;
    uint16_t tw, th;
    gfx->setTextColor(i == 0 && gSpeechEyebrow && first == 0
                          ? gfx->color565(120, 180, 255)
                          : RGB565_WHITE);
    gfx->getTextBounds(gSpeechLines[i].c_str(), 0, 0, &x1, &y1, &tw, &th);
    int16_t x = ((LCD_WIDTH - (int16_t)tw) / 2) & ~1;
    if (x < kSpeechLeft) x = kSpeechLeft;
    gfx->setCursor(x, y);
    gfx->print(gSpeechLines[i]);
    y += kSpeechLineH;
  }

  if (gSpeechScroll > 0 && !gBatWarn) {
    fillEven(228, 52, 10, 6, gfx->color565(80, 140, 220));
  }
  if (gSpeechN > first + kSpeechVis) {
    fillEven(228, 352, 10, 6, gfx->color565(80, 140, 220));
  }

  if (showRepeat && showTransport()) {
    fillEvenDisc(kBtnCx, kBtnCy, kBtnR, gfx->color565(16, 36, 70));
    if (showStopBtn()) {
      drawStopSquare(kBtnCx, kBtnCy, gfx->color565(255, 170, 120));
    } else {
      drawPlayTriangle(kBtnCx, kBtnCy, gfx->color565(180, 220, 255));
    }
  }
  drawLowWarnChrome();
  present();
}

static void showSpeech(const String &eyebrow, const String &body) {
  if (gHoldStreamDisplay) return;
  wrapSpeech(eyebrow, body);
  paintSpeech(true, true);
}

static bool gRepFinger = false;
static int16_t gRepX0 = 0, gRepY0 = 0, gRepLastY = 0;
static int16_t gRepAcc = 0;
static bool gRepMoved = false;
static uint8_t gRepGone = 0;
static uint32_t gRepIgnoreUntil = 0;

static void resetReplyTouch() {
  gRepFinger = false;
  gRepGone = 0;
  gRepMoved = false;
  gRepAcc = 0;
  gRepIgnoreUntil = millis() + 80;
}

static bool inRepeatHit(int16_t x, int16_t y) {
  const int32_t dx = (int32_t)x - kBtnCx;
  const int32_t dy = (int32_t)y - kBtnCy;
  const int32_t hitR = kBtnR + 4;
  return dx * dx + dy * dy <= hitR * hitR;
}

// Prime TX DMA so the first real write after record / underrun does
// not block or glitch. ~8 ms of silence @ 16 kHz s16le.
static void primeI2sTx() {
  static const uint8_t z[256] = {0};
  i2s.write(z, sizeof(z));
}

static void playKeptPcm() {
  if (gReplaying || !canReplay() || gTurnLive) return;
  cpuFull();
  if (gBatCrit && gLastPcmLen > kCritStoryBytes) {
    Serial.println("bat crit refuse story");
    drawLowFace();
    delay(700);
    gCritGraceUntil = millis() + kCritGraceMs;
    if (!gAsleep && gScreen == Screen::Reply) paintSpeech(false, true);
    return;
  }
  noteIdleActivity();
  phoneRadioHold();
  gReplaying = true;
  gStopPlay = false;
  gReplayBootStop = false;
  gAudioPlaying = true;
  paintSpeech(false, true);
  primeI2sTx();
  size_t off = 0;
  uint8_t zeroStall = 0;
  UnderrunWindow replayUnder;  // #140
  while (off < gLastPcmLen) {
    if (gStopPlay) break;
    if (digitalRead(BOOT_PIN) == LOW) {
      // Stay on last-reply. loop() consumes this press via gReplayBootStop.
      gReplayBootStop = true;
      Serial.println("replay boot stop");
      break;
    }
    if (gScreen != Screen::Reply) break;
    const PwrAct pwr = pollPwrEvent();
    if (pwr != PwrAct::None) {
      handlePwrAct(pwr);
      break;
    }
    size_t n = gLastPcmLen - off;
    // 512 B ≈ 16 ms @ 16 kHz s16le so a BOOT tap is not swallowed by a
    // long blocking write (BOOT is level, not latched like PWR INTSTS).
    if (n > 512) n = 512;
    const size_t w = i2s.write(gLastPcm + off, n);
    if (w == 0) {
      // Do not skip the chunk (that jumped the keep and looked frozen).
      if (++zeroStall > 40) {
        Serial.println("replay i2s stall");
        break;
      }
      delay(2);
      continue;
    }
    zeroStall = 0;
    off += w;
    replayUnder.mark();
    noteCritPlay(off);
    if (gScreen == Screen::Reply) pollReplyTouch();
  }
  Serial.printf("replay pcm %lu underrun %lu\n", (unsigned long)off,
                (unsigned long)replayUnder.count());
  gAudioPlaying = false;
  gReplaying = false;
  gStopPlay = false;
  noteIdleActivity();
  if (gReplayBootStop) {
    if (!gAsleep) showLastReply();
    return;
  }
  if (!gAsleep && gScreen == Screen::Reply) paintSpeech(false, true);
}

static void pollReplyTouch() {
  if (gScreen != Screen::Reply || !gTouchOk) return;
  if (millis() < gRepIgnoreUntil) return;

  int16_t nx, ny, lx, ly;
  const bool down = readRawTouch(&nx, &ny);
  if (down) {
    nativeToLogical(nx, ny, &lx, &ly);
    gRepGone = 0;
    noteIdleActivity();
    if (!gRepFinger) {
      gRepFinger = true;
      gRepX0 = lx;
      gRepY0 = ly;
      gRepLastY = ly;
      gRepMoved = false;
      gRepAcc = 0;
    } else {
      const int16_t dy = (int16_t)(gRepLastY - ly);
      gRepLastY = ly;
      if (abs((int)ly - (int)gRepY0) > 12 || abs((int)lx - (int)gRepX0) > 12) {
        gRepMoved = true;
      }
      if (gSpeechN > kSpeechVis) {
        gRepAcc = (int16_t)(gRepAcc + dy);
        int steps = gRepAcc / kSpeechLineH;
        if (steps) {
          gRepAcc = (int16_t)(gRepAcc - steps * kSpeechLineH);
          const int before = gSpeechScroll;
          gSpeechScroll += steps;
          clampSpeechScroll();
          if (gSpeechScroll != before) paintSpeech(false, true);
        }
      }
    }
    return;
  }
  if (!gRepFinger) return;
  if (++gRepGone < 2) return;
  const bool moved = gRepMoved;
  const int16_t tx = gRepX0, ty = gRepY0;
  gRepFinger = false;
  gRepGone = 0;
  gRepIgnoreUntil = millis() + 80;
  if (!moved && inRepeatHit(tx, ty)) {
    if (gAudioPlaying) {
      gStopPlay = true;
      gAudioPlaying = false;
      paintSpeech(false, true);
    } else if (canReplay() && !gTurnLive && !gReplaying) {
      playKeptPcm();
    }
  }
}

static bool looksReal(const String &s) {
  if (s.length() < 2) return false;
  if (s.indexOf("your-wifi") >= 0) return false;
  if (s.indexOf("paste_token") >= 0) return false;
  if (s.indexOf("YOUR_DEPLOYMENT") >= 0) return false;
  return true;
}

static String wifiKey(const char *prefix, int i) {
  return String(prefix) + String(i);
}

static void persistWifi() {
  prefs.putUChar("nWifi", (uint8_t)gWifiN);
  for (int i = 0; i < MAX_WIFI; i++) {
    const String sk = wifiKey("ws", i);
    const String pk = wifiKey("wp", i);
    if (i < gWifiN) {
      prefs.putString(sk.c_str(), gWifi[i].ssid);
      prefs.putString(pk.c_str(), gWifi[i].pass);
    } else {
      if (prefs.isKey(sk.c_str())) prefs.remove(sk.c_str());
      if (prefs.isKey(pk.c_str())) prefs.remove(pk.c_str());
    }
  }
}

static void persistIdentity() {
  prefs.putString("token", gToken);
  prefs.putString("site", gSite);
}

static bool upsertWifi(const String &ssid, const String &pass) {
  if (!looksReal(ssid) || ssid.length() > 32) return false;
  int found = -1;
  for (int i = 0; i < gWifiN; i++) {
    if (gWifi[i].ssid == ssid) {
      found = i;
      break;
    }
  }
  WifiNet net{ssid, pass};
  if (gWifiOrderRev > 0) {
    // Custom priority is stable; a credential refresh cannot promote a name.
    if (found >= 0) gWifi[found] = net;
    else {
      if (gWifiN >= MAX_WIFI) return false;
      gWifi[gWifiN++] = net;
    }
    persistWifi();
    return true;
  }
  if (found >= 0) {
    for (int i = found; i > 0; i--) gWifi[i] = gWifi[i - 1];
    gWifi[0] = net;
  } else {
    if (gWifiN < MAX_WIFI) gWifiN++;
    for (int i = gWifiN - 1; i > 0; i--) gWifi[i] = gWifi[i - 1];
    gWifi[0] = net;
  }
  persistWifi();
  return true;
}

// Persist MRU on explicit/idle sleep, never between BOOT and first audio.
static void rememberConnectedWifi() {
  if (gWifiOrderRev || !gWifiPromotePending || !wifiHasIp()) return;
  gWifiPromotePending = false;
  const String current = WiFi.SSID();
  for (int i = 1; i < gWifiN; ++i) {
    if (gWifi[i].ssid == current) {
      upsertWifi(gWifi[i].ssid, gWifi[i].pass);
      break;
    }
  }
}

static bool removeWifi(const String &ssid) {
  int found = -1;
  for (int i = 0; i < gWifiN; i++) {
    if (gWifi[i].ssid == ssid) {
      found = i;
      break;
    }
  }
  if (found < 0) return false;
  for (int i = found; i < gWifiN - 1; i++) gWifi[i] = gWifi[i + 1];
  gWifiN--;
  persistWifi();
  return true;
}

// fw 57: add a network from the iOS app. The screen code proves the phone is in
// the same room as the puck. fw 58: this page is also the only place a phone
// can pair and collect its link key; away from it the code is never shown.
enum class WifiAddUi : uint8_t {
  Unavailable, Waiting, Paired, Joining, Connected, Saved, JoinFailed, Refused, Full, Linked,
};
static const uint32_t kWifiAddSessionMs = 180000;  // Nobody came: radio off.
static const uint32_t kWifiAddExtendMs = 120000;   // Typing a hotspot password.
static const uint32_t kWifiAddJoinMs = 20000;
static const uint32_t kWifiAddDoneMs = 3000;       // Let the phone read the result.
static const uint8_t kWifiAddMaxAuthFails = 3;
static const size_t kWifiAddMinHeap = 64 * 1024;
static WifiAddUi gWifiAddUi = WifiAddUi::Waiting;
static uint32_t gWifiAddCode = 0, gWifiAddDeadline = 0, gWifiAddJoinAt = 0, gWifiAddDoneAt = 0;
static uint8_t gWifiAddAuthFails = 0;
static bool gWifiAddClosing = false, gWifiAddChanged = false, gWifiAddKeyTaken = false;
static pebble_ble::Link gWifiAddLink = pebble_ble::Link::Advertising;
static pebble_ble::Reason gWifiAddReason = pebble_ble::Reason::None;
static String gWifiAddSsid;
static char gWifiAddName[24];

static void reportWifiNames();

// fw 58: Bluetooth comes up when the puck is awake and idle, and goes down the
// moment BOOT is pressed, a reply plays, or it sleeps or updates. Start and stop
// run on this short-lived task: both block for a while, and a blocked loop would
// miss the start of a kid's question. The stack is never up beside voice.
enum class PhoneRadio : uint8_t { Off, Starting, On, Stopping };
static const uint32_t kPhoneQuietMs = 1500;      // After wake or a turn, before Bluetooth starts.
static const uint32_t kPhoneRetryMs = 30000;     // After a start failed.
static const uint32_t kPhoneQuiesceMs = 1000;    // Longest wait before opening TLS.
static const uint32_t kPhoneProveMs = 10000;     // A connection that never says hello is dropped.
static const size_t kPhoneLeakLimit = 24 * 1024; // Heap lost across restarts before giving up.
static std::atomic<PhoneRadio> gPhoneRadio{PhoneRadio::Off};
static std::atomic<bool> gPhoneWant{false}, gPhoneTaskLive{false}, gPhoneStartFailed{false};
static bool gPhoneHold = true, gPhoneProven = false, gPhoneHaveKey = false;
static bool gWifiAddShownAsked = false, gWifiAddShownPhone = false;  // As painted.
static uint32_t gPhoneQuietUntil = 0, gPhoneLinkedAt = 0;
static uint8_t gPhoneKey[pebble_ble::kKeyBytes];
// Voice needs internal heap for TLS more than the phone needs Bluetooth. If each
// restart cost memory we'd run out mid-question, so stop restarting instead.
static size_t gPhoneHeapBase = 0;
static std::atomic<bool> gPhoneRetired{false};

static void phoneRadioTask(void *) {
  for (;;) {
    const bool want = gPhoneWant.load();
    const PhoneRadio state = gPhoneRadio.load();
    if (want && state == PhoneRadio::Off) {
      const size_t heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
      const DmaHeap dma = dmaHeap();
      Serial.printf("ble on heap %u dma %lu min %lu\n", unsigned(heap),
                    (unsigned long)dma.largest, (unsigned long)dma.min);
      if (heap < kWifiAddMinHeap) { gPhoneStartFailed = true; break; }
      gPhoneRadio = PhoneRadio::Starting;
      gBleRadioOn = true;
      if (WiFi.getMode() != WIFI_OFF) WiFi.setSleep(true);
      if (pebble_ble::start(gWifiAddName, esp_random() % 1000000u)) {
        gPhoneRadio = PhoneRadio::On;
      } else {
        gBleRadioOn = false;
        if (WiFi.getMode() != WIFI_OFF) WiFi.setSleep(false);
        gPhoneRadio = PhoneRadio::Off;
        gPhoneStartFailed = true;
        break;
      }
    } else if (!want && state == PhoneRadio::On) {
      const uint32_t t0 = millis();
      gPhoneRadio = PhoneRadio::Stopping;
      pebble_ble::stop();
      gBleRadioOn = false;
      if (WiFi.getMode() != WIFI_OFF) WiFi.setSleep(false);
      gPhoneRadio = PhoneRadio::Off;
      const size_t heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
      const DmaHeap dma = dmaHeap();
      Serial.printf("ble off heap %u ms %lu dma %lu min %lu\n", unsigned(heap),
                    (unsigned long)(millis() - t0), (unsigned long)dma.largest,
                    (unsigned long)dma.min);
      if (!gPhoneHeapBase) gPhoneHeapBase = heap;
      else if (heap + kPhoneLeakLimit < gPhoneHeapBase && !gPhoneRetired.exchange(true)) {
        Serial.println("ble retired until restart");
      }
    } else {
      break;
    }
  }
  gPhoneTaskLive = false;
  vTaskDelete(nullptr);
}

static void phoneRadioRequest(bool want) {
  gPhoneWant = want;
  const PhoneRadio state = gPhoneRadio.load();
  if (state == (want ? PhoneRadio::On : PhoneRadio::Off) || gPhoneTaskLive.exchange(true)) return;
  if (!gWifiAddName[0]) {
    const uint64_t mac = ESP.getEfuseMac();
    snprintf(gWifiAddName, sizeof(gWifiAddName), "AI Pebble %02X%02X",
             unsigned((mac >> 32) & 0xff), unsigned((mac >> 40) & 0xff));
  }
  if (xTaskCreatePinnedToCore(phoneRadioTask, "phone", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
    gPhoneTaskLive = false;
  }
}

// Off at once, without waiting: capture starts while the stack shuts down on the
// other core. Bluetooth stays off until kPhoneQuietMs after the loop is idle again.
static void phoneRadioHold() {
  gPhoneHold = true;
  phoneRadioRequest(false);
}

// Before any TLS: nearly always a no-op, because stopping overlaps recording.
static void phoneRadioQuiesce() {
  phoneRadioHold();
  const uint32_t t0 = millis();
  while (gPhoneRadio.load() != PhoneRadio::Off && millis() - t0 < kPhoneQuiesceMs) {
    phoneRadioRequest(false);
    delay(5);
  }
  const uint32_t waited = millis() - t0;
  if (waited) Serial.printf("ble wait %lu\n", (unsigned long)waited);
  // A join that raced the shutdown may have put Wi-Fi back in modem sleep.
  if (WiFi.getMode() != WIFI_OFF) WiFi.setSleep(false);
}

// The CPU cannot gate with the controller up.
static void phoneRadioOffNow() {
  phoneRadioHold();
  const uint32_t t0 = millis();
  while (gPhoneRadio.load() != PhoneRadio::Off && millis() - t0 < 2000) {
    phoneRadioRequest(false);
    delay(5);
  }
}

// A phone that proved its key, not just anything connected. Stale once the radio stops.
static bool phoneConnected() {
  return gPhoneProven && gPhoneRadio.load() == PhoneRadio::On &&
         pebble_ble::link() != pebble_ble::Link::Advertising;
}

// The Bluetooth page needs the stack up before it can show a code. A tap, never voice.
static bool phoneRadioReady() {
  const uint32_t t0 = millis();
  while (gPhoneRadio.load() != PhoneRadio::On && millis() - t0 < 3000) {
    if (gPhoneStartFailed.load()) return false;
    phoneRadioRequest(true);
    delay(10);
  }
  return gPhoneRadio.load() == PhoneRadio::On;
}

static void ensurePhoneKey() {
  if (gPhoneHaveKey) return;
  esp_fill_random(gPhoneKey, sizeof(gPhoneKey));
  if (prefs.putBytes("phoneKey", gPhoneKey, sizeof(gPhoneKey)) != sizeof(gPhoneKey)) return;
  gPhoneHaveKey = true;
  pebble_ble::setLinkKey(gPhoneKey);
}

static void drawWifiAddPane() {
  applyBright();
  gWifiAddShownAsked = pebble_ble::pairingAsked();
  gWifiAddShownPhone = phoneConnected();
  char code[8];
  snprintf(code, sizeof(code), "%03lu %03lu", (unsigned long)(gWifiAddCode / 1000),
           (unsigned long)(gWifiAddCode % 1000));
  const char *ssid = gWifiAddSsid.c_str();
  String stay;
  ui::WifiSetupValues v{nullptr, "", "", nullptr};
  switch (gWifiAddUi) {
    case WifiAddUi::Unavailable:
      v.line = "Bluetooth isn't available";
      v.detail = "Go back and try again";
      break;
    case WifiAddUi::Waiting:
      v.name = gWifiAddName;
      if (gWifiAddShownAsked) {
        v.code = code;
        v.line = "Enter this code on your phone";
        v.detail = "Your phone will ask for it";
      } else if (gWifiAddShownPhone) {
        v.line = "Phone connected";
        v.detail = "Changes arrive right away";
      } else {
        v.line = "Open AI Pebble on your phone";
        v.detail = "Then choose this pebble";
      }
      break;
    case WifiAddUi::Paired:
      v.line = "Phone connected";
      v.detail = "Finish on your phone";
      break;
    case WifiAddUi::Linked:
      v.line = "Phone linked";
      v.detail = "Changes now arrive right away";
      break;
    case WifiAddUi::Joining:
      v.line = "Trying";
      v.detail = ssid;
      break;
    case WifiAddUi::Connected:
      v.line = "Connected";
      v.detail = ssid;
      break;
    case WifiAddUi::Saved:
      stay = "Staying on " + WiFi.SSID() + " for now";
      v.line = "Saved";
      v.detail = stay.c_str();
      break;
    case WifiAddUi::JoinFailed:
      v.line = gWifiAddReason == pebble_ble::Reason::NotFound ? "Can't find it"
        : gWifiAddReason == pebble_ble::Reason::Password ? "Check the password" : "Couldn't join";
      v.detail = ssid;
      break;
    case WifiAddUi::Refused:
      v.line = "Couldn't save that";
      v.detail = "Check the name and password";
      break;
    case WifiAddUi::Full:
      v.line = "Wi-Fi list is full";
      v.detail = "Remove a network first";
      break;
  }
  ui::wifiSetup(*gfx, v);
  present();
  gScreen = Screen::Settings;
}

static void startWifiAdd() {
  if (gWifiAddOpen || gAsleep || gOtaBusy || gBatCrit) return;
  finishLatencyReport();
  dropTlsPreconnect();
  gSetPane = SetPane::WifiAdd;
  gWifiAddUi = WifiAddUi::Waiting;
  gWifiAddLink = pebble_ble::Link::Advertising;
  gWifiAddAuthFails = 0;
  gWifiAddClosing = gWifiAddChanged = gWifiAddKeyTaken = false;
  gWifiAddSsid = "";
  gWifiAddCode = esp_random() % 1000000u;
  gWifiAddOpen = true;
  if (phoneRadioReady()) {
    ensurePhoneKey();
    pebble_ble::openPairing(gWifiAddCode, gPhoneKey);
  } else {
    gWifiAddOpen = false;
    gWifiAddUi = WifiAddUi::Unavailable;
    Serial.println("ble unavailable");
  }
  gWifiAddDeadline = millis() + kWifiAddSessionMs;
  drawWifiAddPane();
}

static void stopWifiAdd(bool rejoin) {
  if (gSetPane == SetPane::WifiAdd) gSetPane = SetPane::Device;
  if (!gWifiAddOpen) return;
  gWifiAddOpen = false;
  if (gPhoneRadio.load() == PhoneRadio::On) pebble_ble::closePairing(esp_random() % 1000000u);
  noteIdleActivity();
  if (rejoin && !wifiHasIp() && !gWifiFallback.active() && !gWifiScanPending && gWifiN > 0) {
    beginMruJoin();
  }
}

static void wifiAddFinish(WifiAddUi face, pebble_ble::State state, pebble_ble::Reason reason,
                          const char *ssid) {
  gWifiAddUi = face;
  gWifiAddReason = reason;
  pebble_ble::publish(state, reason, ssid);
  const uint32_t now = millis();
  if (face == WifiAddUi::Connected || face == WifiAddUi::Saved) {
    gWifiAddClosing = true;
    gWifiAddDoneAt = now + kWifiAddDoneMs;
  } else {
    gWifiAddDeadline = now + kWifiAddExtendMs;  // Let them fix it and resend.
  }
}

static void wifiAddTakeCredentials(const pebble_ble::Credentials &c) {
  const String ssid(c.ssid);
  gWifiAddSsid = ssid;
  if (!upsertWifi(ssid, String(c.pass))) {
    const bool full = gWifiOrderRev > 0 && gWifiN >= MAX_WIFI;
    Serial.println("ble wifi refused");
    wifiAddFinish(full ? WifiAddUi::Full : WifiAddUi::Refused,
                  full ? pebble_ble::State::Full : pebble_ble::State::Rejected,
                  pebble_ble::Reason::None, c.ssid);
    return;
  }
  gWifiAddChanged = true;
  Serial.printf("ble wifi saved n=%d\n", gWifiN);
  if (wifiHasIp()) {
    // Never drop a working link to test a new one; it is used on the next join.
    wifiAddFinish(WifiAddUi::Saved, pebble_ble::State::Saved, pebble_ble::Reason::None,
                  WiFi.SSID().c_str());
    return;
  }
  int index = -1;
  for (int i = 0; i < gWifiN; ++i) if (gWifi[i].ssid == ssid) index = i;
  cancelWifiSearch();
  gWifiFallback.sleep();
  gWifiScanMatched = -1;
  gWifiAddUi = WifiAddUi::Joining;
  gWifiAddJoinAt = millis();
  gWifiAddDeadline = gWifiAddJoinAt + kWifiAddExtendMs;
  beginSavedJoin(index);
  pebble_ble::publish(pebble_ble::State::Joining, pebble_ble::Reason::None, c.ssid);
}

static void pollWifiAddJoin(uint32_t now) {
  if (wifiHasIp()) {
    WiFi.setAutoReconnect(true);
    Serial.println("ble wifi connected");
    wifiAddFinish(WifiAddUi::Connected, pebble_ble::State::Connected, pebble_ble::Reason::None,
                  gWifiAddSsid.c_str());
    return;
  }
  const unsigned reason = gWifiDisconnectReason.load(std::memory_order_relaxed);
  const bool failed = reason && reason != WIFI_REASON_ASSOC_LEAVE;
  if (!failed && now - gWifiAddJoinAt < kWifiAddJoinMs) return;
  Serial.printf("ble wifi join failed reason %u\n", reason);
  WiFi.disconnect(false, false);
  wifiAddFinish(WifiAddUi::JoinFailed, pebble_ble::State::JoinFailed,
                pebble_ble::reasonForDisconnect(reason), gWifiAddSsid.c_str());
}

static void closeWifiAdd() {
  stopWifiAdd(true);
  gSetPane = SetPane::Device;
  showSettings();
  if (gWifiAddChanged && wifiHasIp()) reportWifiNames();
}

static void pollWifiAdd() {
  if (!gWifiAddOpen) return;
  const WifiAddUi painted = gWifiAddUi;
  const pebble_ble::Link paintedLink = gWifiAddLink;
  const pebble_ble::Reason paintedReason = gWifiAddReason;
  const uint32_t now = millis();
  gWifiAddLink = pebble_ble::link();
  if (pebble_ble::takeKeyRead()) gWifiAddKeyTaken = true;
  if (gWifiAddLink != paintedLink) {
    Serial.printf("ble link %d\n", int(gWifiAddLink));
    gWifiAddDeadline = now + kWifiAddExtendMs;
    if (gWifiAddLink == pebble_ble::Link::Paired) gWifiAddUi = WifiAddUi::Paired;
    if (gWifiAddLink == pebble_ble::Link::Advertising) {
      // A passkey is good for one pairing, and the phone keeps no bond.
      gWifiAddCode = esp_random() % 1000000u;
      pebble_ble::setCode(gWifiAddCode);
      if (gWifiAddUi != WifiAddUi::Joining && !gWifiAddClosing) {
        gWifiAddUi = gWifiAddKeyTaken ? WifiAddUi::Linked : WifiAddUi::Waiting;
        if (gWifiAddKeyTaken) { gWifiAddClosing = true; gWifiAddDoneAt = now + kWifiAddDoneMs; }
      }
    }
  }
  if (pebble_ble::takeAuthFailed()) {
    // A passkey is only safe once: a failed attempt can leak bits of it.
    Serial.println("ble pairing failed");
    if (++gWifiAddAuthFails >= kWifiAddMaxAuthFails) { closeWifiAdd(); return; }
    gWifiAddCode = esp_random() % 1000000u;
    pebble_ble::setCode(gWifiAddCode);
    drawWifiAddPane();
  }
  if (pebble_ble::takeBadWrite()) {
    wifiAddFinish(WifiAddUi::Refused, pebble_ble::State::Rejected, pebble_ble::Reason::None, nullptr);
  }
  pebble_ble::Credentials credentials;
  if (gWifiAddUi != WifiAddUi::Joining && !gWifiAddClosing && pebble_ble::takeCredentials(credentials)) {
    wifiAddTakeCredentials(credentials);
    memset(&credentials, 0, sizeof(credentials));
  }
  if (gWifiAddUi == WifiAddUi::Joining) pollWifiAddJoin(now);
  const bool done = gWifiAddClosing && int32_t(now - gWifiAddDoneAt) >= 0;
  if (done || int32_t(now - gWifiAddDeadline) >= 0) { closeWifiAdd(); return; }
  if (gWifiAddUi != painted || gWifiAddLink != paintedLink || gWifiAddReason != paintedReason ||
      gWifiAddShownAsked != pebble_ble::pairingAsked() || gWifiAddShownPhone != phoneConnected()) {
    drawWifiAddPane();
  }
}

static bool decodeWifiOrder(const String &payload, pebble_wifi::Priority &order) {
  if (payload.length() > 712) return false;
  uint8_t bytes[pebble_wifi::kMaxOrderBytes];
  size_t size = 0;
  if (mbedtls_base64_decode(bytes, sizeof(bytes), &size,
      reinterpret_cast<const uint8_t *>(payload.c_str()), payload.length()) != 0) return false;
  return pebble_wifi::decodePriority(bytes, size, order);
}

static void reorderSavedWifi(const pebble_wifi::Priority &order) {
  const char *names[MAX_WIFI];
  size_t lengths[MAX_WIFI], indices[MAX_WIFI];
  for (int i = 0; i < gWifiN; ++i) { names[i] = gWifi[i].ssid.c_str(); lengths[i] = gWifi[i].ssid.length(); }
  pebble_wifi::priorityPermutation(order, names, lengths, gWifiN, indices);
  WifiNet sorted[MAX_WIFI];
  for (int i = 0; i < gWifiN; ++i) sorted[i] = gWifi[indices[i]];
  for (int i = 0; i < gWifiN; ++i) gWifi[i] = sorted[i];
  gWifiOrderRev = order.revision;
}

// A join pass holds indices into gWifi, so restart it after the list changes.
static void restartWifiPassAfterEdit() {
  if (wifiHasIp() || gWifiN <= 0 || (!gWifiFallback.active() && !gWifiScanPending)) return;
  beginMruJoin();
}

static pebble_ble::Result phoneSetLevels(const pebble_ble::Incoming &in) {
  uint8_t brightness = 0, volume = 0;
  if (!pebble_ble::parseLevels(in.body, in.bodySize, brightness, volume)) return pebble_ble::Result::Bad;
  if (brightness != pebble_ble::kKeepLevel && brightness != gBrt) {
    // The panel shares its bus with the orb, which draws on the other core.
    const OrbMode orb = gOrb;
    if (orb != OrbMode::Off) stopOrb();
    setBrt(brightness);
    if (orb != OrbMode::Off) startOrb(orb);
  }
  if (volume != pebble_ble::kKeepLevel) setVol(volume);
  if (gScreen == Screen::Settings && gSetPane != SetPane::Fw && gSetPane != SetPane::WifiAdd) {
    paintSettingsMain(false);
  }
  Serial.printf("ble levels brt %d vol %d\n", int(gBrt), int(gVol));
  return pebble_ble::Result::Ok;
}

static pebble_ble::Result phoneSetOrder(const pebble_ble::Incoming &in) {
  pebble_wifi::Priority order;
  if (!pebble_wifi::decodePriority(in.body, in.bodySize, order)) return pebble_ble::Result::Bad;
  if (order.revision <= gWifiOrderRev) return pebble_ble::Result::Ok;  // Already have it.
  unsigned char encoded[((pebble_wifi::kMaxOrderBytes + 2) / 3) * 4 + 1];
  size_t size = 0;
  if (mbedtls_base64_encode(encoded, sizeof(encoded), &size, in.body, in.bodySize) != 0) {
    return pebble_ble::Result::Bad;
  }
  const String payload(reinterpret_cast<const char *>(encoded));
  if (prefs.putString("wOrder", payload) != payload.length()) return pebble_ble::Result::Bad;
  reorderSavedWifi(order);
  restartWifiPassAfterEdit();
  Serial.printf("ble wifi order %lu\n", (unsigned long)gWifiOrderRev);
  return pebble_ble::Result::Ok;
}

static pebble_ble::Result phoneForgetWifi(const pebble_ble::Incoming &in) {
  char ssid[pebble_ble::kMaxSsid + 1];
  if (!pebble_ble::parseForget(in.body, in.bodySize, ssid)) return pebble_ble::Result::Bad;
  bool saved = false;
  for (int i = 0; i < gWifiN; ++i) saved = saved || gWifi[i].ssid == ssid;
  if (!saved) return pebble_ble::Result::Ok;  // Already gone; a retry must not fail.
  // With nothing saved the next startup would stop on the USB setup screen.
  if (gWifiN <= 1) return pebble_ble::Result::LastNetwork;
  removeWifi(String(ssid));
  restartWifiPassAfterEdit();
  Serial.printf("ble wifi forget n=%d\n", gWifiN);
  return pebble_ble::Result::Ok;
}

static pebble_ble::Result phoneSetTheme(const pebble_ble::Incoming &in) {
  return setRibbonTheme(in.body, in.bodySize, "ble") ? pebble_ble::Result::Ok : pebble_ble::Result::Bad;
}

static pebble_ble::Result phoneSetIdlePreconnect(const pebble_ble::Incoming &in) {
  bool on = false;
  if (!pebble_ble::parseIdlePreconnect(in.body, in.bodySize, on)) return pebble_ble::Result::Bad;
  setIdlePreconnect(on, "ble");
  return pebble_ble::Result::Ok;
}

static void pollPhoneCommands(uint32_t now) {
  if (!gWifiAddOpen && pebble_ble::takeAuthFailed()) {
    pebble_ble::setCode(esp_random() % 1000000u);  // Nobody can see this code anyway.
  }
  if (pebble_ble::link() == pebble_ble::Link::Advertising) {
    gPhoneProven = false;
    gPhoneLinkedAt = 0;
  } else if (!gPhoneProven && !gWifiAddOpen) {
    if (!gPhoneLinkedAt) gPhoneLinkedAt = now;
    else if (now - gPhoneLinkedAt >= kPhoneProveMs) { pebble_ble::dropLink(); gPhoneLinkedAt = 0; }
  }
  static pebble_ble::Incoming incoming;
  const pebble_ble::Take take = pebble_ble::takeCommand(incoming);
  if (take == pebble_ble::Take::None) return;
  pebble_ble::Result result = take == pebble_ble::Take::BadAuth ? pebble_ble::Result::BadAuth
                                                                : pebble_ble::Result::Bad;
  if (take == pebble_ble::Take::Ok) {
    gPhoneProven = true;
    switch (incoming.command) {
      case pebble_ble::Command::Hello: result = pebble_ble::Result::Ok; break;
      case pebble_ble::Command::Levels: result = phoneSetLevels(incoming); break;
      case pebble_ble::Command::Order: result = phoneSetOrder(incoming); break;
      case pebble_ble::Command::Forget: result = phoneForgetWifi(incoming); break;
      case pebble_ble::Command::Theme: result = phoneSetTheme(incoming); break;
      case pebble_ble::Command::IdlePreconnect: result = phoneSetIdlePreconnect(incoming); break;
    }
    noteIdleActivity();
  }
  pebble_ble::answer(take == pebble_ble::Take::Bad ? pebble_ble::Command::Hello : incoming.command, result);
}

static bool phoneRadioWanted(uint32_t now) {
  if (gWifiAddOpen) return true;
  if (gPhoneRetired || gAsleep || gOtaBusy || gBatCrit || gTurnLive || gAudioPlaying || gReplaying) return false;
  if (gLatencyPending || gLatencyBusy) return false;
  if (digitalRead(BOOT_PIN) == LOW) return false;
  return int32_t(now - gPhoneQuietUntil) >= 0;
}

// Runs only when the loop is idle: record, send and play all block it.
static void pollPhoneRadio() {
  const uint32_t now = millis();
  if (gPhoneHold) {
    gPhoneHold = false;
    gPhoneQuietUntil = now + kPhoneQuietMs;
  }
  if (gPhoneStartFailed.exchange(false)) gPhoneQuietUntil = now + kPhoneRetryMs;
  const bool want = phoneRadioWanted(now);
  phoneRadioRequest(want);
  if (want && gPhoneRadio.load() == PhoneRadio::On) pollPhoneCommands(now);
}

// #129: verify every HTTPS endpoint against ESP-IDF's embedded Mozilla root CA
// bundle, and seed wall clock from the firmware build timestamp at boot so
// certificate validity has a sane lower bound immediately without SNTP wait.
extern const uint8_t x509_crt_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t x509_crt_bundle_end[] asm("_binary_x509_crt_bundle_end");

static void configureTlsVerify(WiFiClientSecure &c) {
  c.setCACertBundle(x509_crt_bundle_start,
                    static_cast<size_t>(x509_crt_bundle_end - x509_crt_bundle_start));
}

static void seedClockFromBuild() {
  setenv("TZ", "UTC0", 1);
  tzset();
  const esp_app_desc_t *desc = esp_app_get_description();
  if (!desc) return;
  char ts[48];
  snprintf(ts, sizeof(ts), "%s %s", desc->date, desc->time);
  struct tm built = {};
  if (strptime(ts, "%b %d %Y %H:%M:%S", &built)) {
    const time_t lower = mktime(&built);
    if (lower > 0 && time(nullptr) < lower) {
      timeval now = {lower, 0};
      settimeofday(&now, nullptr);
    }
  }
}

void loadConfig() {
  seedClockFromBuild();
  prefs.begin("pebble", false);
  gRotPref = prefs.isKey("rot") ? prefs.getUChar("rot", 1) : 1;
  if (gRotPref > kRotAuto) gRotPref = 1;
  if (gRotPref <= 3) {
    gRot = gRotPref;
  } else {
    gRot = prefs.isKey("rotSnap") ? prefs.getUChar("rotSnap", 1) : 1;
    if (gRot > 3) gRot = 1;
  }
  if (!prefs.isKey("rot")) prefs.putUChar("rot", gRotPref);
  gMute = prefs.isKey("mute") ? prefs.getBool("mute", false) : false;
  gBrt = clampBrt(prefs.isKey("brt") ? prefs.getUChar("brt", kBrtDefault)
                                    : kBrtDefault);
  gVol = clampVol(prefs.isKey("vol") ? prefs.getUChar("vol", kVolDefault)
                                    : kVolDefault);
  gTalkRibbonPref = prefs.isKey("talkRib") ? prefs.getBool("talkRib", true) : true;
  gIdlePreconnect = prefs.isKey("idlePre") ? prefs.getBool("idlePre", false) : false;
  gMicGain = pebble_mic::clampGainIndex(
      prefs.isKey("micGain") ? prefs.getUChar("micGain", pebble_mic::kGainDefault)
                             : pebble_mic::kGainDefault);
  if (prefs.isKey("idleSec")) {
    gIdleSec = snapIdleSec(prefs.getUShort("idleSec", kIdleDefaultSec));
  } else if (prefs.isKey("idle")) {
    gIdleSec = idleSecFromOldMinutes(prefs.getUChar("idle", 5));
    persistIdle();
  } else {
    gIdleSec = kIdleDefaultSec;
  }
  {
    uint8_t bytes[pebble_ribbon::kMaxBytes];
    const size_t size = prefs.isKey("ribbon") ? prefs.getBytes("ribbon", bytes, sizeof(bytes)) : 0;
    pebble_ribbon::Theme t;
    if (size && pebble_ribbon::decode(bytes, size, t)) gRibbonSaved = t;
    queueRibbonTheme(gRibbonSaved);
  }
  gSavedReply = prefs.isKey("lastReply") ? prefs.getString("lastReply", "") : "";
  gLastReply = gSavedReply;
  gToken = prefs.isKey("token") ? prefs.getString("token", "") : "";
  gSite = prefs.isKey("site") ? prefs.getString("site", "") : "";
  gWifiN = prefs.getUChar("nWifi", 0);
  if (gWifiN > MAX_WIFI) gWifiN = MAX_WIFI;
  for (int i = 0; i < gWifiN; i++) {
    const String sk = wifiKey("ws", i);
    const String pk = wifiKey("wp", i);
    gWifi[i].ssid = prefs.isKey(sk.c_str()) ? prefs.getString(sk.c_str(), "") : "";
    gWifi[i].pass = prefs.isKey(pk.c_str()) ? prefs.getString(pk.c_str(), "") : "";
  }
  int kept = 0;
  for (int i = 0; i < gWifiN; i++) {
    if (looksReal(gWifi[i].ssid)) gWifi[kept++] = gWifi[i];
  }
  gWifiN = kept;

  // One-time migrate from the old single ssid/pass keys.
  const String oldSsid = prefs.isKey("ssid") ? prefs.getString("ssid", "") : "";
  const String oldPass = prefs.isKey("pass") ? prefs.getString("pass", "") : "";
  if (looksReal(oldSsid)) {
    upsertWifi(oldSsid, oldPass);
    if (prefs.isKey("ssid")) prefs.remove("ssid");
    if (prefs.isKey("pass")) prefs.remove("pass");
  }

  if (gWifiN == 0 && looksReal(String(WIFI_SSID))) {
    upsertWifi(WIFI_SSID, WIFI_PASSWORD);
  }
  if (!looksReal(gToken)) gToken = DEVICE_TOKEN;
  if (!looksReal(gSite)) gSite = CONVEX_SITE_URL;
  // One atomic NVS value holds the previously authenticated order. Applying
  // it only permutes existing pairs in RAM; credential storage is untouched.
  const String savedOrder = prefs.getString("wOrder", "");
  pebble_wifi::Priority order;
  if (decodeWifiOrder(savedOrder, order)) reorderSavedWifi(order);
  if (prefs.getBytesLength("phoneKey") == sizeof(gPhoneKey) &&
      prefs.getBytes("phoneKey", gPhoneKey, sizeof(gPhoneKey)) == sizeof(gPhoneKey)) {
    gPhoneHaveKey = true;
    pebble_ble::setLinkKey(gPhoneKey);
  }
}

bool configured() {
  return gWifiN > 0 && looksReal(gToken) && looksReal(gSite);
}

static int splitTabs(const String &line, String *out, int maxn) {
  int n = 0;
  String rest = line;
  while (n < maxn && rest.length()) {
    int tab = rest.indexOf('\t');
    if (tab < 0) {
      out[n++] = rest;
      break;
    }
    out[n++] = rest.substring(0, tab);
    rest = rest.substring(tab + 1);
  }
  return n;
}

static String toHex(const uint8_t *b, size_t n) {
  static const char *digits = "0123456789abcdef";
  String s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; i++) {
    s += digits[b[i] >> 4];
    s += digits[b[i] & 0xf];
  }
  return s;
}

static bool hexEq(const String &a, const String &b) {
  if (a.length() != b.length()) return false;
  unsigned diff = 0;
  for (unsigned i = 0; i < a.length(); i++) {
    diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
  }
  return diff == 0;
}

static String hmacSha256Hex(const String &key, const String &msg) {
  uint8_t out[32];
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);
  mbedtls_md_hmac_starts(&ctx, (const unsigned char *)key.c_str(), key.length());
  mbedtls_md_hmac_update(&ctx, (const unsigned char *)msg.c_str(), msg.length());
  mbedtls_md_hmac_finish(&ctx, out);
  mbedtls_md_free(&ctx);
  return toHex(out, 32);
}

static bool jsonLong(const String &j, const char *key, long *out) {
  String pat = String("\"") + key + "\":";
  int i = j.indexOf(pat);
  if (i < 0) return false;
  i += pat.length();
  while (i < (int)j.length() && j[i] == ' ') i++;
  *out = j.substring(i).toInt();
  return true;
}

// #58 desk sync — optional META ints. Absent key keeps NVS. Clamp
// then persist + apply only when the value changed (one NVS write +
// one I2C/panel set). Call from META only, before first AUDIO.
static bool jsonQuoted(const String &j, const char *key, String *out);
static void applyMetaLevels(const String &json) {
  // fw 59: optional `rib` (base64 theme bytes) when the parent picked a theme
  // in the app. Decode + compare only; NVS writes only when it changed.
  String rib;
  if (jsonQuoted(json, "rib", &rib) && rib.length() && rib.length() <= 48) {
    uint8_t bytes[pebble_ribbon::kMaxBytes];
    size_t size = 0;
    if (mbedtls_base64_decode(bytes, sizeof(bytes), &size,
                              (const unsigned char *)rib.c_str(), rib.length()) == 0) {
      setRibbonTheme(bytes, size, "utter meta");
    }
  }
  long n = 0;
  if (jsonLong(json, "brt", &n)) {
    const uint8_t v = clampBrt((int)n);
    if (v != gBrt) {
      gBrt = v;
      persistBrt();
      applyBright();
      Serial.printf("utter meta brt %d\n", (int)gBrt);
    }
  }
  if (jsonLong(json, "vol", &n)) {
    const uint8_t v = clampVol((int)n);
    if (v != gVol) {
      gVol = v;
      persistVol();
      applyVol();
      Serial.printf("utter meta vol %d\n", (int)gVol);
    }
  }
  // #89 puck: `rtt` 1 = on-glass timer. 0 / absent = off (App owns
  // the desk toggle). Do not stall AUDIO. fw 31 POSTs /v1/latency
  // after stream END only when THIS META had rtt:1.
  long rtt = 0;
  const bool on = jsonLong(json, "rtt", &rtt) && rtt != 0;
  if (on != gRtt) Serial.printf("utter meta rtt %d\n", on ? 1 : 0);
  gRtt = on;
  gRttThisUtter = on;
  applyMetaTid(json, on);
  long ipc = 0;
  if (jsonLong(json, "ipc", &ipc)) {
    setIdlePreconnect(ipc != 0, "utter meta");
  }
}

static bool jsonStr(const String &j, const char *key, String *out) {
  String pat = String("\"") + key + "\":\"";
  int i = j.indexOf(pat);
  if (i < 0) return false;
  i += pat.length();
  int e = j.indexOf('"', i);
  if (e < 0) return false;
  *out = j.substring(i, e);
  return true;
}

// GPA locked: META `"tid":"<opaque ≤32>"` only when `rtt:1`.
// Reject empty / oversize / quotes / controls so the latency
// header and JSON can echo the same bytes. Off / absent = omit.
static bool tidOk(const String &s) {
  const unsigned n = s.length();
  if (n < 1 || n > kTidMax) return false;
  for (unsigned i = 0; i < n; i++) {
    const char c = s[i];
    if (c < 0x21 || c > 0x7E) return false;
    if (c == '"' || c == '\\') return false;
  }
  return true;
}

static void applyMetaTid(const String &json, bool rttOn) {
  gRttTid[0] = 0;
  if (!rttOn) return;
  String tid;
  if (!jsonStr(json, "tid", &tid) || !tidOk(tid)) return;
  tid.toCharArray(gRttTid, sizeof(gRttTid));
}

// END / ERROR payloads may contain escaped quotes. jsonStr stops at the
// first '"' and is fine for OTA hex fields; do not reuse it here.
static bool jsonQuoted(const String &j, const char *key, String *out) {
  String pat = String("\"") + key + "\":\"";
  int i = j.indexOf(pat);
  if (i < 0) return false;
  i += pat.length();
  out->remove(0);
  while (i < (int)j.length()) {
    const char c = j[i++];
    if (c == '\\' && i < (int)j.length()) {
      const char n = j[i++];
      if (n == 'n') *out += '\n';
      else if (n == 'r') *out += '\r';
      else if (n == 't') *out += '\t';
      else *out += n;
    } else if (c == '"') {
      return true;
    } else {
      *out += c;
    }
  }
  return false;
}

static int gOtaLastPct = -1;
static uint32_t gOtaPaintAt = 0;
static pebble_update::Stage gOtaStage = pebble_update::Stage::Writing;

static void drawOtaChrome() {
  stopOrb();
  applyBright();
  gOtaLastPct = 0;
  gOtaStage = pebble_update::Stage::Writing;
  pebble_update::draw(*gfx, 0, gOtaStage);
  present();
  gOtaPaintAt = millis();
  Serial.println("OTA 0%");
}

static void drawOtaPct(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  if (pct == gOtaLastPct) return;
  // Transfer work first. No more than 10 progress repaints/s; final percent
  // and real stage transitions bypass the limit. No new timer/task/poll.
  if (pct < 100 && millis() - gOtaPaintAt < 100) return;
  gOtaLastPct = pct;
  pebble_update::draw(*gfx, pct, gOtaStage);
  present();
  gOtaPaintAt = millis();
  if (pct % 10 == 0) Serial.printf("OTA %d%%\n", pct);
}

static void drawOtaStage(pebble_update::Stage stage) {
  gOtaStage = stage;
  pebble_update::draw(*gfx, gOtaLastPct < 0 ? 0 : gOtaLastPct, stage);
  present();
  gOtaPaintAt = millis();
}

static bool hmacKeyOk() {
  const String k = FIRMWARE_HMAC_KEY;
  if (k.length() < 16) return false;
  if (k.indexOf("change-me") >= 0) return false;
  return true;
}

// #89 / fw 31 — POST /v1/latency after first AUDIO is known.
// Same Convex site + device Bearer as utter. Locked: header
// X-Pebble-T-First-Audio and/or JSON { tFirstAudioMs }. Optional
// X-Pebble-Firmware. 204 = stored or toggle-off no-op; 401 = bad
// token. Never on the stream / first-I2S / karaoke path. No retry
// / poll / heartbeat. Skip if Wi-Fi is already down.
// fw 54: per-stage timings of the last turn (ms; -1 = not reached), sent
// with the existing latency report after playback — never on the utter path.
struct TurnStages {
  int wifi = -1, tls = -1, upload = -1, headers = -1, firstFrame = -1;
  int rssi = 0;  // dBm when the request went out; 0 = unknown
  int failedAttempts = 0;           // net? failures since the last report
  const char *lastFailStage = nullptr;
};
static TurnStages gTurnStages, gLatencyPendingStages;
// fw 55: failures never reach the server, so count them here and send
// them with the next successful turn's latency report.
static int gFailsSinceReport = 0;
static const char *gLastFailStageSinceReport = nullptr;

static void appendStage(String &body, const char *key, int ms) {
  if (ms < 0) return;
  body += ",\"";
  body += key;
  body += "\":";
  body += String(ms);
}

static void postLatencySample(uint32_t tFirstAudioMs) {
  if (!looksReal(gToken) || !looksReal(gSite)) return;
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("latency skip wifi");
    return;
  }
  WiFiClientSecure client;
  configureTlsVerify(client);
  HTTPClient http;
  const String url = gSite + "/v1/latency";
  if (!http.begin(client, url)) {
    Serial.println("latency begin?");
    return;
  }
  http.addHeader("Authorization", String("Bearer ") + gToken);
  http.addHeader("X-Pebble-T-First-Audio", String(tFirstAudioMs));
  http.addHeader("X-Pebble-Firmware", String(FW_VERSION));
  // fw 34: echo META tid when this utter stashed one. Absent = omit
  // (today's report still fires). Off the I2S / karaoke path.
  if (gLatencyPendingTid[0]) {
    http.addHeader("X-Pebble-Turn-Id", gLatencyPendingTid);
  }
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(3000);
  http.setReuse(false);
  String body = String("{\"tFirstAudioMs\":") + String(tFirstAudioMs);
  if (gLatencyPendingTid[0]) {
    body += ",\"turnId\":\"";
    body += gLatencyPendingTid;
    body += "\"";
  }
  appendStage(body, "tWifiMs", gLatencyPendingStages.wifi);
  appendStage(body, "tTlsMs", gLatencyPendingStages.tls);
  appendStage(body, "tUploadMs", gLatencyPendingStages.upload);
  appendStage(body, "tHeadersMs", gLatencyPendingStages.headers);
  appendStage(body, "tFirstFrameMs", gLatencyPendingStages.firstFrame);
  if (gLatencyPendingStages.rssi < 0) {
    body += ",\"rssiDbm\":";
    body += String(gLatencyPendingStages.rssi);
  }
  if (gLatencyPendingStages.failedAttempts > 0) {
    body += ",\"failedAttempts\":";
    body += String(gLatencyPendingStages.failedAttempts);
    if (gLatencyPendingStages.lastFailStage) {
      body += ",\"lastFailStage\":\"";
      body += gLatencyPendingStages.lastFailStage;
      body += "\"";
    }
  }
  body += "}";
  const int code = http.POST(body);
  http.end();
  Serial.printf("latency HTTP %d %lu stack_free %u\n", code, (unsigned long)tFirstAudioMs,
                (unsigned)uxTaskGetStackHighWaterMark(nullptr));
}

static void latencyTask(void *) {
  postLatencySample(gLatencyPendingMs);
  gLatencyBusy = false;
  vTaskDelete(nullptr);
}

// Before anything else uses Wi-Fi or TLS (a new question, firmware check,
// Bluetooth, sleep). Usually a no-op: the report takes ~1 s and the next
// question is still being recorded. Bounded by the report's own timeouts.
static void finishLatencyReport() {
  if (!gLatencyBusy) return;
  const uint32_t t0 = millis();
  while (gLatencyBusy) delay(5);
  Serial.printf("latency wait %lu\n", (unsigned long)(millis() - t0));
}

// One-shot after stream END (loop, not readUtterStream). Queue only
// when this utter's META had rtt:1 and stopRttClock ran.
static void queueLatencyReport() {
  if (!gRttThisUtter || !gRttHaveMs) return;
  gLatencyPendingMs = gRttLastMs;
  gLatencyPendingStages = gTurnStages;
  gLatencyPendingStages.failedAttempts = gFailsSinceReport;
  gLatencyPendingStages.lastFailStage = gLastFailStageSinceReport;
  gFailsSinceReport = 0;
  gLastFailStageSinceReport = nullptr;
  memcpy(gLatencyPendingTid, gRttTid, sizeof(gLatencyPendingTid));
  gLatencyPending = true;
}

static void pollLatencyReport() {
  if (!gLatencyPending || gLatencyBusy) return;
  if (gAsleep || gOtaBusy) return;
  gLatencyPending = false;
  // Bluetooth stopped at the BOOT press and stays off while this is in
  // flight (phoneRadioWanted), so this is nearly always a no-op.
  phoneRadioQuiesce();
  gLatencyBusy = true;
  // Core 1 beside the loop, not core 0 beside the ribbon. Same 8 KB stack as
  // the Arduino loop task, where this ran before fw 60.
  if (xTaskCreatePinnedToCore(latencyTask, "latency", 8192, nullptr, 1, nullptr, 1) != pdPASS) {
    gLatencyBusy = false;
    Serial.println("latency task?");
  }
}

// GET /v1/firmware (Convex). Same path boot OTA, serial OTA, and the
// settings Check pill use. hmac + field checks stay here so Yes cannot
// offer a garbage manifest.
enum class ManSt : uint8_t {
  Ok,
  NotProv,
  NoHmac,
  NoWifi,
  BeginFail,
  None,
  Http,
  BadJson,
  BadFields,
  BadHmac,
};

struct OtaMan {
  long version = 0;
  long size = 0;
  String sha;
  String hmac;
};

static String wifiSnapshotHeader() {
  auto quoted = [](const String &value) {
    String out = "\"";
    const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < value.length(); ++i) {
      const uint8_t c = value[i];
      if (c == '"' || c == '\\') { out += '\\'; out += (char)c; }
      else if (c < 0x20) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
      else out += (char)c;
    }
    return out + "\"";
  };
  String json = "{\"v\":1,\"ssids\":[";
  for (int i = 0; i < gWifiN; ++i) {
    if (i) json += ',';
    json += quoted(gWifi[i].ssid);
  }
  json += "],\"connected\":";
  json += wifiHasIp() ? quoted(WiFi.SSID()) : String("null");
  json += ",\"priorityRev\":";
  json += String(gWifiOrderRev);
  json += '}';
  return base64::encode(json);
}

static void applyRemoteWifiOrder(const String &body) {
  String payload, signature;
  if (!jsonStr(body, "wifiOrder", &payload) || !jsonStr(body, "wifiOrderHmac", &signature)) return;
  if (payload.length() > 712 || signature.length() != 64) return;
  const String message = String("wifi-order-v1\n") + gToken + "\n" + payload;
  if (!hexEq(hmacSha256Hex(FIRMWARE_HMAC_KEY, message), signature)) return;
  pebble_wifi::Priority order;
  if (!decodeWifiOrder(payload, order) || order.revision <= gWifiOrderRev) return;
  // Commit before changing RAM/revision. No credential writes, disconnect,
  // new request or task; this runs only in the existing firmware check.
  if (prefs.putString("wOrder", payload) != payload.length()) return;
  reorderSavedWifi(order);
  Serial.printf("wifi priority applied %lu\n", (unsigned long)gWifiOrderRev);
}

static ManSt fetchManifest(OtaMan *out, int *httpOut);

// fw 57: one manifest GET after a parent adds a network, so the saved list in
// the app updates now. Not a poll: it runs once per Add Wi-Fi session.
static void reportWifiNames() {
  OtaMan manifest;
  int http = 0;
  const ManSt status = fetchManifest(&manifest, &http);
  Serial.printf("wifi report %d http %d\n", int(status), http);
  discardPwrEvents();
}

static ManSt fetchManifest(OtaMan *out, int *httpOut) {
  cpuFull();
  if (httpOut) *httpOut = 0;
  if (!looksReal(gToken) || !looksReal(gSite)) return ManSt::NotProv;
  if (!hmacKeyOk()) return ManSt::NoHmac;
  if (WiFi.status() != WL_CONNECTED) return ManSt::NoWifi;
  finishLatencyReport();
  dropTlsPreconnect();
  phoneRadioQuiesce();

  WiFiClientSecure client;
  configureTlsVerify(client);
  HTTPClient http;
  String manUrl = gSite + "/v1/firmware";
  if (!http.begin(client, manUrl)) return ManSt::BeginFail;
  http.addHeader("Authorization", String("Bearer ") + gToken);
  http.addHeader("X-Pebble-Firmware", String(FW_VERSION));
  http.addHeader("X-Pebble-Wifi", wifiSnapshotHeader());
  http.setTimeout(15000);
  const int code = http.GET();
  if (httpOut) *httpOut = code;
  if (code == 404) {
    http.end();
    return ManSt::None;
  }
  if (code != 200) {
    Serial.printf("ERR ota manifest HTTP %d\n", code);
    http.end();
    return ManSt::Http;
  }
  String body = http.getString();
  http.end();
  if (!out) return ManSt::BadJson;
  if (!jsonLong(body, "version", &out->version) ||
      !jsonLong(body, "size", &out->size) || !jsonStr(body, "sha256", &out->sha) ||
      !jsonStr(body, "hmac", &out->hmac)) {
    return ManSt::BadJson;
  }
  out->sha.toLowerCase();
  out->hmac.toLowerCase();
  if (out->sha.length() != 64 || out->hmac.length() != 64 ||
      out->size < 100 * 1024 || out->size > 6500000L) {
    return ManSt::BadFields;
  }
  String msg = String(out->version) + "\n" + out->sha + "\n" + String(out->size);
  String got = hmacSha256Hex(FIRMWARE_HMAC_KEY, msg);
  if (!hexEq(got, out->hmac)) return ManSt::BadHmac;
  applyRemoteWifiOrder(body);
  return ManSt::Ok;
}

static void checkFwUpdate() {
  gFwUi = FwUi::Checking;
  gFwRemote = 0;
  drawFwPane();
  OtaMan man;
  int http = 0;
  const ManSt st = fetchManifest(&man, &http);
  discardPwrEvents();
  switch (st) {
    case ManSt::Ok:
      if (man.version > FW_VERSION) {
        gFwUi = FwUi::Newer;
        gFwRemote = man.version;
        Serial.printf("fw check newer %ld (local %d)\n", man.version, FW_VERSION);
      } else {
        gFwUi = FwUi::Current;
        Serial.printf("fw check current %ld\n", man.version);
      }
      break;
    case ManSt::NoWifi:
      gFwUi = FwUi::ErrWifi;
      Serial.println("fw check wifi?");
      break;
    case ManSt::NotProv:
      gFwUi = FwUi::ErrAuth;
      Serial.println("fw check auth?");
      break;
    case ManSt::NoHmac:
    case ManSt::BadHmac:
      gFwUi = FwUi::ErrHmac;
      Serial.println("fw check hmac?");
      break;
    case ManSt::None:
      gFwUi = FwUi::ErrNone;
      Serial.println("fw check none");
      break;
    case ManSt::BadJson:
    case ManSt::BadFields:
      gFwUi = FwUi::ErrBad;
      Serial.println("fw check bad?");
      break;
    case ManSt::Http:
      if (http == 401) {
        gFwUi = FwUi::ErrAuth;
        Serial.println("fw check auth?");
      } else if (http == 503) {
        gFwUi = FwUi::ErrHmac;
        Serial.println("fw check hmac?");
      } else {
        gFwUi = FwUi::ErrNet;
        Serial.printf("fw check net? HTTP %d\n", http);
      }
      break;
    default:
      gFwUi = FwUi::ErrNet;
      Serial.println("fw check net?");
      break;
  }
  drawFwPane();
}

static void confirmFwOta() {
  Serial.println("fw ota yes");
  const bool ok = runOta(false);
  discardPwrEvents();
  if (ok) return;
  gSetPane = SetPane::Fw;
  gFwUi = FwUi::Idle;
  drawFwPane();
}

// Returns false if skipped or failed (old app still running). Success reboots.
static bool runOtaWork(bool force) {
  OtaMan man;
  int code = 0;
  const ManSt st = fetchManifest(&man, &code);
  switch (st) {
    case ManSt::NotProv:
      Serial.println("ERR ota not provisioned");
      return false;
    case ManSt::NoHmac:
      Serial.println("ERR ota hmac key");
      return false;
    case ManSt::NoWifi:
      Serial.println("ERR ota wifi");
      return false;
    case ManSt::BeginFail:
      Serial.println("ERR ota manifest begin");
      return false;
    case ManSt::None:
      Serial.println("OK ota none");
      return false;
    case ManSt::Http:
      return false;
    case ManSt::BadJson:
      Serial.println("ERR ota bad manifest");
      return false;
    case ManSt::BadFields:
      Serial.println("ERR ota manifest fields");
      return false;
    case ManSt::BadHmac:
      Serial.println("ERR ota hmac");
      return false;
    case ManSt::Ok:
      break;
  }
  if (!force && man.version <= FW_VERSION) {
    Serial.printf("OK ota current fw %d\n", FW_VERSION);
    return false;
  }

  Serial.printf("OTA fw %ld size %ld\n", man.version, man.size);
  drawOtaChrome();
  drawOtaPct(0);

  WiFiClientSecure binClient;
  configureTlsVerify(binClient);
  HTTPClient binHttp;
  // convex.site GET is Cloudflare-cached ~4h (public, max-age=14400) even
  // when we send Cache-Control: no-store. Query string is the bust.
  String binUrl = gSite + "/v1/firmware.bin?v=" + String(man.version) +
                  "&h=" + man.sha.substring(0, 8);
  if (!binHttp.begin(binClient, binUrl)) {
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }
  binHttp.addHeader("Authorization", String("Bearer ") + gToken);
  binHttp.setTimeout(60000);
  code = binHttp.GET();
  if (code != 200) {
    Serial.printf("ERR ota bin HTTP %d\n", code);
    binHttp.end();
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }

  int hinted = binHttp.getSize();
  if (hinted > 0 && hinted != (int)man.size) {
    Serial.printf("ERR ota size %d != %ld\n", hinted, man.size);
    binHttp.end();
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }

  if (!Update.begin((size_t)man.size, U_FLASH)) {
    Serial.printf("ERR ota begin %s\n", Update.errorString());
    binHttp.end();
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }

  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts(&shaCtx, 0);

  WiFiClient *stream = binHttp.getStreamPtr();
  uint8_t *buf = (uint8_t *)malloc(4096);
  if (!buf) {
    binHttp.end();
    Update.abort();
    Serial.println("ERR ota mem");
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }
  size_t gotBytes = 0;
  unsigned long last = millis();
  bool ok = true;
  while (ok && gotBytes < (size_t)man.size) {
    if (millis() - last > 20000) {
      Serial.println("ERR ota stall");
      ok = false;
      break;
    }
    size_t avail = stream->available();
    if (!avail) {
      delay(5);
      continue;
    }
    size_t want = (size_t)man.size - gotBytes;
    if (want > 4096) want = 4096;
    if (want > avail) want = avail;
    int n = stream->readBytes(buf, want);
    if (n <= 0) {
      delay(5);
      continue;
    }
    if (Update.write(buf, (size_t)n) != (size_t)n) {
      Serial.printf("ERR ota write %s\n", Update.errorString());
      ok = false;
      break;
    }
    mbedtls_sha256_update(&shaCtx, buf, (size_t)n);
    gotBytes += (size_t)n;
    last = millis();
    drawOtaPct((int)((gotBytes * 100) / (size_t)man.size));
  }
  free(buf);
  binHttp.end();

  if (ok && gotBytes == (size_t)man.size) drawOtaStage(pebble_update::Stage::Checking);
  uint8_t digest[32];
  mbedtls_sha256_finish(&shaCtx, digest);
  mbedtls_sha256_free(&shaCtx);
  String digestHex = toHex(digest, 32);

  if (!ok || gotBytes != (size_t)man.size || !hexEq(digestHex, man.sha)) {
    Serial.printf("ERR ota hash got=%s\n", digestHex.c_str());
    Update.abort();
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }

  if (!Update.end(true)) {
    Serial.printf("ERR ota end %s\n", Update.errorString());
    drawOtaStage(pebble_update::Stage::Failed);
    delay(1500);
    return false;
  }

  drawOtaStage(pebble_update::Stage::Restarting);
  Serial.println("OK ota reboot");
  delay(400);
  ESP.restart();
  return true;
}

// Refuse a new write when already critical. Once Update.begin has
// run, finish (or the existing hash/write abort) — do not enterSleep
// mid-flash. gOtaBusy gates #59 auto-sleep for the whole attempt.
static bool runOta(bool force) {
  cpuFull();
  const BatSnap pre = readBattery();
  applyBatFlags(pre);
  if (gBatCrit) {
    Serial.println("ERR ota low bat");
    return false;
  }
  gOtaBusy = true;
  const bool ok = runOtaWork(force);
  gOtaBusy = false;
  return ok;
}

// USB lines (never echo passwords):
//   P<TAB>ssid<TAB>password<TAB>token[TAB>site]  — upsert wifi + identity
//   W<TAB>ssid<TAB>password                      — upsert wifi only
//   WDEL<TAB>ssid                                — drop one network
//   OTA / OTA FORCE                              — Wi-Fi firmware update
//   WIFI / WIFI RETRY                            — names snapshot / guarded one-shot scan + join
//   VER                                          — print fw + rot + mute + brt + vol + bat + sleep + low
//   ROT / ROT n / ROT AUTO                       — cycle or set 0–3 / Auto
//   BRT / BRT n                                  — print or set brightness 10–100 (NVS `brt`)
//   VOL / VOL n                                  — print or set speaker 0–100 (NVS `vol`)
//   IDLE / IDLE 30s|1m|2m|5m|10m|15m|off         — print or set idle auto-sleep (NVS `idleSec`; 0 = off)
bool pollProvisionLine() {
  if (!Serial.available()) return false;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line == "WIFI RETRY") {
    Serial.println(startWifiSearch() ? "OK wifi retry" : "ERR wifi busy or asleep");
    return false;
  }
  if (line == "WIFI") {
    Serial.print("OK wifi ");
    Serial.println(wifiSnapshotHeader());
    return false;
  }
  if (line == "VER") {
    const esp_partition_t *p = esp_ota_get_running_partition();
    const BatSnap bat = readBattery();
    char batTxt[12];
    batLabel(bat, batTxt, sizeof(batTxt));
    applyBatFlags(bat);
    Serial.printf(
        "OK fw %d %s rot %s mute %d brt %d vol %d idle %d bat %s sleep %d low %d\n",
        FW_VERSION, p ? p->label : "?", rotPrefLabel(), gMute ? 1 : 0,
        (int)gBrt, (int)gVol, (int)gIdleSec, batTxt, gAsleep ? 1 : 0,
        (int)batLowLevel());
    {
      const DmaHeap dma = dmaHeap();
      const auto &p = gLastPlaybackDiagnostic;
      Serial.printf("OK audio underrun_watch %d last_underrun %lu micgain %d.%d rec_peak %d rec_clip %lu/%lu dma %lu dma_min %lu\n",
                    gI2sUnderrunWatch ? 1 : 0, (unsigned long)(p.valid ? p.under : 0),
                    pebble_mic::kGainTenthsDb[gMicGain] / 10, pebble_mic::kGainTenthsDb[gMicGain] % 10,
                    gLastMicValid ? gLastMicStats.peak : 0,
                    (unsigned long)(gLastMicValid ? gLastMicStats.clipped : 0),
                    (unsigned long)(gLastMicValid ? gLastMicStats.samples : 0),
                    (unsigned long)dma.largest, (unsigned long)dma.min);
    }
    Serial.printf("OK cpu mhz %lu switches %lu\n", (unsigned long)gCpuMhz,
                  (unsigned long)gCpuSwitches);
    const uint32_t nowMs = millis();
    const uint32_t winStart = gGlassWindowStartMs.exchange(nowMs);
    const uint32_t winMs = winStart ? (nowMs - winStart) : 0;
    const uint32_t gFrames = gGlassFrames.exchange(0);
    const uint64_t gPrepUs = gGlassPrepUsSum.exchange(0);
    const uint64_t gRenUs = gGlassRenderUsSum.exchange(0), gFluUs = gGlassFlushUsSum.exchange(0);
    const uint64_t gDirtySum = gGlassDirtyPctSum.exchange(0);
    const uint32_t gMaxUs = gGlassMaxUs.exchange(0);
    const uint64_t avgTotUs = gFrames ? ((gPrepUs + gRenUs + gFluUs) / gFrames) : 0;
    const uint32_t estFps = avgTotUs ? uint32_t(1000000ULL / avgTotUs) : 0;
    const uint32_t wallFps = (gFrames && winMs >= 100) ? uint32_t((uint64_t(gFrames) * 1000ULL + winMs / 2) / winMs) : 0;
    Serial.printf("OK glass frames %lu wall_fps %lu est_fps %lu avg_us %lu prep_us %lu avg_render_us %lu avg_flush_us %lu max_us %lu avg_dirty_pct %lu\n",
                  (unsigned long)gFrames, (unsigned long)wallFps, (unsigned long)estFps, (unsigned long)avgTotUs,
                  (unsigned long)(gFrames ? gPrepUs / gFrames : 0),
                  (unsigned long)(gFrames ? gRenUs / gFrames : 0),
                  (unsigned long)(gFrames ? gFluUs / gFrames : 0), (unsigned long)gMaxUs,
                  (unsigned long)(gFrames ? gDirtySum / gFrames : 0));
    // Draw time (render only, not the flush) since the last VER, then reset.
    const uint32_t frames = gRibbonFrames.exchange(0), sumMs = gRibbonSumMs.exchange(0);
    Serial.printf("OK ribbon n %d frames %lu avg_ms %lu max_us %lu\n", int(gRibbonSaved.n),
                  (unsigned long)frames, (unsigned long)(frames ? sumMs / frames : 0),
                  (unsigned long)gRibbonMaxUs.exchange(0));
    if (gRibbonRenderer && frames) {
      Serial.printf("OK ribbon accum_ms %lu pack_ms %lu per frame\n",
          (unsigned long)(gRibbonRenderer->cyclesAccum / (gCpuMhz * 1000) / frames),
          (unsigned long)(gRibbonRenderer->cyclesPack / (gCpuMhz * 1000) / frames));
      gRibbonRenderer->cyclesAccum = gRibbonRenderer->cyclesPack = 0;
    }
    printPreconnectStatus();
    return false;
  }
  if (line == "ROT") {
    cycleRotPref();
    applyRot();
    Serial.printf("OK rot %s\n", rotPrefLabel());
    return false;
  }
  if (line == "ROT AUTO" || line == "ROT auto") {
    setRotPref(kRotAuto);
    applyRot();
    Serial.printf("OK rot %s\n", rotPrefLabel());
    return false;
  }
  if (line.startsWith("ROT ")) {
    int n = line.substring(4).toInt();
    if (!setRotPref(n)) {
      Serial.println("ERR rot 0-3|4|auto");
      return false;
    }
    applyRot();
    Serial.printf("OK rot %s\n", rotPrefLabel());
    return false;
  }
  if (line == "BRT") {
    Serial.printf("OK brt %d\n", (int)gBrt);
    return false;
  }
  if (line.startsWith("BRT ")) {
    const int n = line.substring(4).toInt();
    if (n < (int)kBrtMin || n > (int)kBrtMax) {
      Serial.println("ERR brt 10-100");
      return false;
    }
    setBrt(n);
    refreshSettingsIfOpen();
    Serial.printf("OK brt %d\n", (int)gBrt);
    return false;
  }
  if (line == "VOL") {
    Serial.printf("OK vol %d\n", (int)gVol);
    return false;
  }
  if (line.startsWith("VOL ")) {
    const int n = line.substring(4).toInt();
    if (n < 0 || n > (int)kVolMax) {
      Serial.println("ERR vol 0-100");
      return false;
    }
    setVol(n);
    refreshSettingsIfOpen();
    Serial.printf("OK vol %d\n", (int)gVol);
    return false;
  }
  if (line == "TALKRIB" || line == "TALKRIB 0" || line == "TALKRIB 1") {
    // #142: ribbon (1, default) or the fw 59 live text (0) while it speaks.
    if (line.length() > 7) {
      gTalkRibbonPref = line.endsWith("1");
      prefs.putBool("talkRib", gTalkRibbonPref);
    }
    Serial.printf("OK talkrib %d\n", gTalkRibbonPref ? 1 : 0);
    return false;
  }
  if (line == "IDLEPRE" || line == "IDLEPRE 0" || line == "IDLEPRE 1") {
    // #148: experimental always-on idle TLS preconnect toggle.
    if (line.length() > 7) {
      setIdlePreconnect(line.endsWith("1"), "serial");
    }
    Serial.printf("OK idlepre %d\n", gIdlePreconnect ? 1 : 0);
    return false;
  }
  if (line == "SCREENSHOT") {
    dumpScreenshotSerial();
    return false;
  }
  if (line == "PLAYTEST" || line == "PLAYTEST burst" || line == "PLAYTEST BURST") {
    runLocalPlaytest(line.length() > 8);
    return false;
  }
  if (line == "MICGAIN" || line.startsWith("MICGAIN ")) {
    if (line.length() > 8) {
      const float db = line.substring(8).toFloat();
      gMicGain = pebble_mic::gainIndexForTenths(int(lroundf(db * 10)));
      prefs.putUChar("micGain", gMicGain);
      es7210_adc_set_gain((es7210_input_mics_t)(ES7210_INPUT_MIC1 | ES7210_INPUT_MIC2),
                          (es7210_gain_value_t)gMicGain);
    }
    Serial.printf("OK micgain %d.%d\n", pebble_mic::kGainTenthsDb[gMicGain] / 10,
                  pebble_mic::kGainTenthsDb[gMicGain] % 10);
    return false;
  }
  if (line == "IDLE") {
    char idle[8];
    idleLabel(idle, sizeof(idle));
    Serial.printf("OK idle %u %s\n", (unsigned)gIdleSec, idle);
    return false;
  }
  if (line.startsWith("IDLE ")) {
    uint16_t sec = 0;
    if (!parseIdleArg(line.substring(5), &sec)) {
      Serial.println("ERR idle 30s|1m|2m|5m|10m|15m|off");
      return false;
    }
    setIdleSec(sec);
    refreshSettingsIfOpen();
    char idle[8];
    idleLabel(idle, sizeof(idle));
    Serial.printf("OK idle %u %s\n", (unsigned)gIdleSec, idle);
    return false;
  }
  if (line == "OTA" || line.startsWith("OTA ")) {
    bool force = line.indexOf("FORCE") >= 0;
    runOta(force);
    return false;
  }
  if (line.startsWith("WDEL\t") || line.startsWith("WDEL ")) {
    String ssid = line.substring(5);
    ssid.trim();
    if (!removeWifi(ssid)) {
      Serial.println("ERR unknown ssid");
      return false;
    }
    Serial.printf("OK wifi n=%d\n", gWifiN);
    return true;
  }
  if (line.startsWith("W\t") || line.startsWith("W ")) {
    line.remove(0, 2);
    String parts[2];
    int n = splitTabs(line, parts, 2);
    if (n < 1 || !looksReal(gToken)) {
      Serial.println("ERR need W<tab>ssid<tab>password (token already on device)");
      return false;
    }
    if (!upsertWifi(parts[0], n >= 2 ? parts[1] : "")) {
      Serial.println("ERR bad ssid");
      return false;
    }
    Serial.printf("OK wifi n=%d\n", gWifiN);
    return true;
  }
  if (!line.startsWith("P\t") && !line.startsWith("P ")) return false;
  line.remove(0, 2);
  String parts[4];
  int n = splitTabs(line, parts, 4);
  if (n < 3) {
    Serial.println("ERR need P<tab>ssid<tab>password<tab>token");
    return false;
  }
  if (!looksReal(parts[2])) {
    Serial.println("ERR bad token");
    return false;
  }
  gToken = parts[2];
  if (n >= 4 && looksReal(parts[3])) gSite = parts[3];
  persistIdentity();
  if (!upsertWifi(parts[0], parts[1])) {
    Serial.println("ERR bad ssid");
    return false;
  }
  Serial.printf("OK saved n=%d\n", gWifiN);
  return true;
}

void waitForUsbProvision() {
  show(Face::Setup, "usb");
  Serial.println("READY P\\tSSID\\tPASSWORD\\tTOKEN  or  W\\tSSID\\tPASSWORD");
  while (true) {
    if (pollProvisionLine()) {
      delay(200);
      ESP.restart();
    }
    delay(20);
  }
}

static bool tryJoin(const String &ssid, const String &pass, uint32_t ms) {
  WiFi.disconnect(false, false);
  delay(50);
  WiFi.begin(ssid.c_str(), pass.c_str());
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < ms) {
    if (pollProvisionLine()) {
      delay(200);
      ESP.restart();
    }
    delay(200);
  }
  return WiFi.status() == WL_CONNECTED;
}

static bool ssidInScan(const String &ssid, int nscan) {
  for (int i = 0; i < nscan; i++) {
    if (ssid == WiFi.SSID(i)) return true;
  }
  return false;
}

static bool connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  const int nscan = WiFi.scanNetworks(false, true);
  bool tried = false;
  for (int i = 0; i < gWifiN; i++) {
    if (nscan > 0 && !ssidInScan(gWifi[i].ssid, nscan)) continue;
    tried = true;
    if (tryJoin(gWifi[i].ssid, gWifi[i].pass, 10000)) {
      if (i > 0 && !gWifiOrderRev) upsertWifi(gWifi[i].ssid, gWifi[i].pass);
      WiFi.scanDelete();
      return true;
    }
  }
  if (!tried && gWifiN > 0) {
    if (tryJoin(gWifi[0].ssid, gWifi[0].pass, 12000)) {
      WiFi.scanDelete();
      return true;
    }
  }
  WiFi.scanDelete();
  return WiFi.status() == WL_CONNECTED;
}

void writeWavHeader(uint8_t *header, uint32_t dataBytes) {
  auto u16 = [&](int o, uint16_t v) {
    header[o] = v & 0xff;
    header[o + 1] = (v >> 8) & 0xff;
  };
  auto u32 = [&](int o, uint32_t v) {
    header[o] = v & 0xff;
    header[o + 1] = (v >> 8) & 0xff;
    header[o + 2] = (v >> 16) & 0xff;
    header[o + 3] = (v >> 24) & 0xff;
  };
  memcpy(header, "RIFF", 4);
  u32(4, 36 + dataBytes);
  memcpy(header + 8, "WAVEfmt ", 8);
  u32(16, 16);
  u16(20, 1);
  u16(22, 1);
  u32(24, SAMPLE_RATE);
  u32(28, SAMPLE_RATE * 2);
  u16(32, 2);
  u16(34, 16);
  memcpy(header + 36, "data", 4);
  u32(40, dataBytes);
}

bool initAudio() {
  Wire.begin(IIC_SDA, IIC_SCL);
  gPmuOk = initPmu();
  gImuOk = initImu();
  pinMode(PA, OUTPUT);
  digitalWrite(PA, HIGH);

  i2s.setPins(PIN_ES7210_BCLK, PIN_ES7210_LRCK, PIN_ES8311_DOUT, PIN_ES7210_DIN,
              PIN_ES7210_MCLK);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT,
                 I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
    Serial.println("I2S begin failed");
    return false;
  }
  // #140: IDF only accepts callbacks while the channel is stopped. Boot only.
  if (i2s_chan_handle_t tx = i2s.txChan()) {
    i2s_event_callbacks_t cb = {};
    cb.on_send_q_ovf = onI2sTxUnderrun;
    i2s_channel_disable(tx);
    gI2sUnderrunWatch = i2s_channel_register_event_callback(tx, &cb, nullptr) == ESP_OK;
    if (i2s_channel_enable(tx) != ESP_OK) {
      Serial.println("I2S tx re-enable failed");
      return false;
    }
  }
  Serial.printf("i2s underrun watch %d\n", gI2sUnderrunWatch ? 1 : 0);

  audio_hal_codec_config_t cfg = {
      .adc_input = AUDIO_HAL_ADC_INPUT_ALL,
      .codec_mode = AUDIO_HAL_CODEC_MODE_ENCODE,
      .i2s_iface =
          {
              .mode = AUDIO_HAL_MODE_SLAVE,
              .fmt = AUDIO_HAL_I2S_NORMAL,
              .samples = AUDIO_HAL_16K_SAMPLES,
              .bits = AUDIO_HAL_BIT_LENGTH_16BITS,
          },
  };
  if (es7210_adc_init(&Wire, &cfg) != ESP_OK) {
    Serial.println("es7210 init failed");
    return false;
  }
  es7210_adc_config_i2s(cfg.codec_mode, &cfg.i2s_iface);
  es7210_adc_set_gain((es7210_input_mics_t)(ES7210_INPUT_MIC1 | ES7210_INPUT_MIC2),
                      (es7210_gain_value_t)gMicGain);
  es7210_adc_ctrl_state(cfg.codec_mode, AUDIO_HAL_CTRL_START);

  gEs = es8311_create(0, ES8311_ADDRRES_0);
  if (!gEs) {
    Serial.println("es8311 create failed");
    return false;
  }
  es8311_clock_config_t clk = {
      .mclk_inverted = false,
      .sclk_inverted = false,
      .mclk_from_mclk_pin = true,
      .mclk_frequency = SAMPLE_RATE * 256,
      .sample_frequency = SAMPLE_RATE,
  };
  es8311_init(gEs, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16);
  applyVol();
  return true;
}

// BOOT-during-Thinking cancel (#8). Watch task only reads GPIO0 and
// sets gCancelUtter — no gfx, no TLS. HTTP/I2S stay on loop (core 1).
// Never WiFiClientSecure::stop() / HTTPClient from this task: that races
// mbedtls on the loop task and panics (looks like a reboot to startup).
enum class UtterStatus : uint8_t { Ok, Fail, Canceled, StreamError, TooLong, Paused, QuietHours };

static UtterTls gUtterTls;
static std::atomic<bool> gCancelUtter{false};
static std::atomic<bool> gWatchCancel{false};
static std::atomic<bool> gCancelWatchDone{true};
static bool gCancelWaitRelease = false; // set before starting the watcher

// #104 / #148: single-owner TLS preconnect state. While gPreBusy is true,
// preconnectTask alone touches gUtterTls; otherwise loop() alone owns it.
static pebble_tls::PreconnectPolicy gPrePolicy;
static std::atomic<bool> gPreCancel{false};
static std::atomic<bool> gPreDoneFlag{false};
static std::atomic<bool> gPreDoneOk{false};
static uint32_t gPreDoneNetGen = 0;
static uint32_t gPreDoneAt = 0;
static int gPreLastHandshakeMs = -1;
static uint32_t gPreHits = 0, gPreFresh = 0, gPreStale = 0;
static uint32_t gWifiNetGen = 1;
static bool gPreLastWifiReady = false;
static String gPreTaskHost;

static String utterHost();

static void printPreconnectStatus() {
  const char *st = gPreBusy.load()
                       ? "connecting"
                       : (gPrePolicy.state == pebble_tls::PreconnectPolicy::State::Ready ? "ready"
                                                                                         : "empty");
  Serial.printf("OK preconnect idle %d state %s hits %lu fresh %lu stale %lu last_ms %d\n",
                gIdlePreconnect ? 1 : 0, st, (unsigned long)gPreHits,
                (unsigned long)gPreFresh, (unsigned long)gPreStale, gPreLastHandshakeMs);
}

static void preconnectTask(void *) {
  const uint32_t started = millis();
  configureTlsVerify(gUtterTls);
  gUtterTls.setHandshakeTimeout(6);
  gUtterTls.setConnectionTimeout(2000);
  gUtterTls.setTimeout(400);
  gUtterTls.stop();
  const bool ok = !gPreCancel.load() &&
                  gUtterTls.connectCancelable(gPreTaskHost.c_str(), 443, gPreCancel);
  if (!ok || gPreCancel.load()) {
    gUtterTls.stop();
    gPreDoneOk.store(false, std::memory_order_relaxed);
  } else {
    gPreLastHandshakeMs = (int)(millis() - started);
    gPreDoneAt = millis();
    gPreDoneOk.store(true, std::memory_order_relaxed);
  }
  gPreDoneFlag.store(true, std::memory_order_release);
  gPreBusy.store(false, std::memory_order_release);
  vTaskDelete(nullptr);
}

static void syncPreconnectResult() {
  if (gPreBusy.load() || !gPreDoneFlag.exchange(false, std::memory_order_acq_rel)) return;
  if (gPreDoneOk.load(std::memory_order_relaxed) && !gPreCancel.load() &&
      gPreDoneNetGen == gWifiNetGen) {
    gPrePolicy.onConnectSucceeded(gPreDoneAt, gPreDoneNetGen);
    const DmaHeap dma = dmaHeap();
    Serial.printf("preconnect ready ms=%d dma=%lu\n", gPreLastHandshakeMs,
                  (unsigned long)dma.largest);
  } else {
    gUtterTls.stop();
    gPrePolicy.onConnectFailed(millis());
  }
}

static void dropTlsPreconnect() {
  gPreCancel.store(true, std::memory_order_release);
  while (gPreBusy.load(std::memory_order_acquire)) delay(2);
  gPreDoneFlag.store(false, std::memory_order_relaxed);
  gPreDoneOk.store(false, std::memory_order_relaxed);
  gPrePolicy.clear();
  gUtterTls.stop();
}

static void setIdlePreconnect(bool on, const char *src) {
  if (on == gIdlePreconnect) return;
  gIdlePreconnect = on;
  prefs.putBool("idlePre", gIdlePreconnect);
  if (!gIdlePreconnect) dropTlsPreconnect();
  Serial.printf("idlePre %d (%s)\n", gIdlePreconnect ? 1 : 0, src ? src : "?");
}

static void startTlsPreconnect() {
  if (gPreBusy.load() || gLatencyBusy || gAsleep || gOtaBusy || gWifiAddOpen || gTurnLive) return;
  if (!wifiHasIp()) return;
  const String host = utterHost();
  if (!host.length()) return;
  cpuFull();
  gPreTaskHost = host;
  gPreCancel.store(false, std::memory_order_relaxed);
  gPreDoneFlag.store(false, std::memory_order_relaxed);
  gPreDoneOk.store(false, std::memory_order_relaxed);
  gPreDoneNetGen = gWifiNetGen;
  gPrePolicy.onConnectStarted(millis(), gWifiNetGen);
  gPreBusy.store(true, std::memory_order_release);
  if (xTaskCreatePinnedToCore(preconnectTask, "preconnect", 8192, nullptr, 1, nullptr, 1) != pdPASS) {
    gPreBusy.store(false, std::memory_order_release);
    gPrePolicy.onConnectFailed(millis());
    Serial.println("preconnect task?");
  }
}

static void maybeStartHoldPreconnect() {
  const bool ready = wifiHasIp();
  if (ready != gPreLastWifiReady) {
    gPreLastWifiReady = ready;
    ++gWifiNetGen;
    gPrePolicy.onNetworkChange(gWifiNetGen);
  }
  syncPreconnectResult();
  if (gPreBusy.load() || gLatencyBusy || !ready) return;
  if (gPrePolicy.state == pebble_tls::PreconnectPolicy::State::Ready) {
    if (!gPrePolicy.shouldDropReady(millis(), ready, gWifiNetGen, gUtterTls.isWarmHealthy())) {
      return;  // already warm and clean
    }
    gUtterTls.stop();
    gPrePolicy.clear();
  }
  if (gPrePolicy.shouldStartOnHold(ready, gWifiNetGen)) {
    startTlsPreconnect();
  }
}

static void pollTlsPreconnect() {
  const bool ready = wifiHasIp();
  if (ready != gPreLastWifiReady) {
    gPreLastWifiReady = ready;
    ++gWifiNetGen;
    gPrePolicy.onNetworkChange(gWifiNetGen);
    if (!ready) dropTlsPreconnect();
  }
  syncPreconnectResult();
  if (gPreBusy.load()) return;
  if (gPrePolicy.state == pebble_tls::PreconnectPolicy::State::Ready) {
    if (!gIdlePreconnect ||
        gPrePolicy.shouldDropReady(millis(), ready, gWifiNetGen, gUtterTls.isWarmHealthy())) {
      gUtterTls.stop();
      gPrePolicy.clear();
    }
  }
  if (!gIdlePreconnect || gAsleep || gOtaBusy || gWifiAddOpen || gTurnLive ||
      gAudioPlaying || gReplaying || gLatencyPending || gLatencyBusy ||
      digitalRead(BOOT_PIN) == LOW) {
    return;
  }
  if (gPrePolicy.shouldStartIdle(millis(), ready, gWifiNetGen, true)) {
    startTlsPreconnect();
  }
}

static void requestCancelUtter() { gCancelUtter = true; }

static void utterTeardown() {
  gUtterTls.setTimeout(1);
  gUtterTls.stop();
}

static void cancelWatchTask(void *) {
  // Only a max-length recording can still be holding BOOT here.
  // A press after a normal release must not be mistaken for the old hold.
  while (gCancelWaitRelease && gWatchCancel && digitalRead(BOOT_PIN) == LOW) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  while (gWatchCancel) {
    if (digitalRead(BOOT_PIN) == LOW) {
      if (gReplySpeaking.load()) {
        gBootStoppedReply = true;
        gReplyLevel.store(0);  // the ribbon settles while the rest downloads
        gStopPlay = true;
      } else {
        requestCancelUtter();
      }
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  gCancelWatchDone = true;
  vTaskDelete(nullptr);
}

static bool startCancelWatch(bool released) {
  gCancelUtter = false;
  gCancelWaitRelease = !released;
  gWatchCancel = true;
  gCancelWatchDone = false;
  if (xTaskCreatePinnedToCore(cancelWatchTask, "cancel", 4096, nullptr, 2,
                              nullptr, 1) != pdPASS) {
    gWatchCancel = false;
    gCancelWatchDone = true;
    gCancelUtter = true; // do not send a turn with no cancel watcher
    return false;
  }
  return true;
}

static void stopCancelWatch() {
  gWatchCancel = false;
  while (!gCancelWatchDone.load()) delay(2);
}

static void waitBootReleased() {
  while (digitalRead(BOOT_PIN) == LOW) {
    delay(10);
  }
  delay(40);
}

static void showCanceled() {
  stopOrb();
  applyBright();
  gfx->fillScreen(gfx->color565(0, 8, 28));
  drawCentered("canceled", 220, 3, RGB565_WHITE);
  present();
  delay(400);
}

static void restoreAfterCancel() {
  showCanceled();
  waitBootReleased();
  discardPwrEvents();
  gGlassCancelAtMs.store(millis());
  if (gLastReply.length()) {
    showLastReply();
  } else {
    goIdle();
  }
}

static String utterHost() {
  String h = gSite;
  if (h.startsWith("https://")) h.remove(0, 8);
  else if (h.startsWith("http://")) h.remove(0, 7);
  const int slash = h.indexOf('/');
  if (slash >= 0) h = h.substring(0, slash);
  return h;
}

static bool utterWrite(const uint8_t *p, size_t n) {
  return gUtterTls.writeCancelable(p, n, gCancelUtter);
}

static bool utterWriteStr(const String &s) {
  return utterWrite((const uint8_t *)s.c_str(), s.length());
}

static bool headerLine(const String &hdrs, const char *key, String *out) {
  String pat = String(key);
  pat.toLowerCase();
  String lower = hdrs;
  lower.toLowerCase();
  int i = lower.indexOf(pat);
  if (i < 0) return false;
  i += pat.length();
  while (i < (int)hdrs.length() && (hdrs[i] == ' ' || hdrs[i] == '\t')) i++;
  int e = hdrs.indexOf('\r', i);
  if (e < 0) e = hdrs.indexOf('\n', i);
  if (e < 0) return false;
  *out = hdrs.substring(i, e);
  out->trim();
  return true;
}

enum : uint8_t {
  kFrmMeta = 1,
  kFrmUser = 2,
  kFrmDelta = 3,
  kFrmAudio = 4,
  kFrmEnd = 5,
  kFrmErr = 6,
};

static const uint32_t kAudioFrameMax = 4096;
static const uint32_t kTextFrameMax = 8192;
static const size_t kReplyMax = 4096;
// First I2S write must land before any karaoke blit (~100 ms @ 16 kHz s16le).
static const size_t kPaintAfterPcm = 3200;
// fw 33: fw 32's 400 ms watermark delayed first speech and made
// stutter worse (James). Start once ~100 ms is queued (3200 B @
// 16 kHz s16le) — a typical 2–4 KiB first AUDIO often starts
// immediately. END / mute flush whatever is queued. Karaoke
// firstPcmMs starts on the first successful i2s.write.
// rtt stop is that same write (to-ear); fw 35 start is
// PTT release, not hold-down / TCP enqueue.
static const size_t kPlayPrebuf = 3200;
// fw 11 waited for !rawPending (socket idle) + 180 ms. Convex does not
// coalesce type=3 (each xAI transcript.delta is its own frame) but a
// hot stream never goes idle, so firmware painted late sentence blobs.
// xAI may still send multi-word deltas; AUDIO mutations can also delay
// later REPLY_DELTA. Paint between frames; reveal by heard PCM.
static const uint32_t kPaintMinMs = 50;
// 16 kHz s16le mono. ~14 chars/s English + a small lead so the first
// word is not stuck behind the 100 ms audio-priority gate.
static const uint32_t kPcmBytesPerSec = 32000;
static const uint32_t kSpeechCharsPerSec = 14;
static const size_t kRevealLeadChars = 4;
// Convex #23 pumps frames via table poll (~20 ms) into a TransformStream.
// META is early; first AUDIO waits on S2S (or STT→chat→TTS if S2S dies
// before any PCM). Idle must cover that gap — do not assume tight frames.
static const uint32_t kBodyIdleMs = 40000;
// 60 s of AUDIO plus the S2S gap before first PCM. Do not fail a long story.
static const uint32_t kBodyTotalMs = 140000;

enum class BodyKind : uint8_t { Length, Chunked, Close };

struct UtterBody {
  const std::atomic<bool> *audioFailed = nullptr;
  BodyKind kind = BodyKind::Close;
  bool eof = false;
  bool chunkNeedSize = true;
  int64_t left = 0;
  String push;
};

static uint32_t be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static bool headerBodySplit(const String &hdrs, String *head, String *rest) {
  int i = hdrs.indexOf("\r\n\r\n");
  if (i >= 0) {
    *head = hdrs.substring(0, i);
    *rest = hdrs.substring(i + 4);
    return true;
  }
  i = hdrs.indexOf("\n\n");
  if (i >= 0) {
    *head = hdrs.substring(0, i);
    *rest = hdrs.substring(i + 2);
    return true;
  }
  return false;
}

static int rawRead(UtterBody *b, uint8_t *dst, size_t n, unsigned long deadline) {
  size_t got = 0;
  if (b->push.length() && n) {
    const size_t take = n < (size_t)b->push.length() ? n : (size_t)b->push.length();
    memcpy(dst, b->push.c_str(), take);
    b->push.remove(0, take);
    got += take;
  }
  while (got < n) {
    if (gCancelUtter) return -2;
    if (b->audioFailed && b->audioFailed->load()) return -1;
    const int avail = gUtterTls.available();
    if (avail > 0) {
      size_t want = n - got;
      if (want > (size_t)avail) want = (size_t)avail;
      const int r = gUtterTls.readBytes(dst + got, want);
      if (r > 0) {
        got += (size_t)r;
        continue;
      }
    }
    if (!gUtterTls.connected() && !gUtterTls.available() && !b->push.length()) {
      return got > 0 ? (int)got : -1;
    }
    if (millis() >= deadline) return got > 0 ? (int)got : -1;
    delay(2);
  }
  return (int)got;
}

static int rawByte(UtterBody *b, unsigned long deadline) {
  uint8_t c = 0;
  const int n = rawRead(b, &c, 1, deadline);
  if (n == 1) return c;
  return n;
}

static bool readChunkSize(UtterBody *b, unsigned long deadline, uint32_t *sz) {
  String line;
  line.reserve(16);
  for (;;) {
    const int c = rawByte(b, deadline);
    if (c < 0) return false;
    if (c == '\n') break;
    if (c == '\r') continue;
    line += (char)c;
    if (line.length() > 24) return false;
  }
  const int semi = line.indexOf(';');
  if (semi >= 0) line = line.substring(0, semi);
  line.trim();
  if (!line.length()) return false;
  *sz = (uint32_t)strtoul(line.c_str(), nullptr, 16);
  return true;
}

static bool finishLastChunk(UtterBody *b, unsigned long deadline) {
  const int c = rawByte(b, deadline);
  if (c == '\r') rawByte(b, deadline);
  b->eof = true;
  return true;
}

static int bodyReadSome(UtterBody *b, uint8_t *dst, size_t n,
                        unsigned long deadline) {
  size_t got = 0;
  while (got < n) {
    if (gCancelUtter) return -2;
    if (b->eof) return got > 0 ? (int)got : -1;
    if (b->kind == BodyKind::Chunked) {
      if (b->chunkNeedSize || b->left <= 0) {
        uint32_t sz = 0;
        if (!readChunkSize(b, deadline, &sz)) {
          return gCancelUtter ? -2 : (got > 0 ? (int)got : -1);
        }
        if (sz == 0) {
          finishLastChunk(b, deadline);
          return got > 0 ? (int)got : -1;
        }
        b->left = (int64_t)sz;
        b->chunkNeedSize = false;
      }
    } else if (b->kind == BodyKind::Length) {
      if (b->left <= 0) {
        b->eof = true;
        return got > 0 ? (int)got : -1;
      }
    }
    size_t want = n - got;
    if (b->kind != BodyKind::Close && b->left > 0 &&
        (size_t)b->left < want) {
      want = (size_t)b->left;
    }
    const int r = rawRead(b, dst + got, want, deadline);
    if (r == -2) return -2;
    if (r <= 0) {
      if (b->kind == BodyKind::Close) b->eof = true;
      return got > 0 ? (int)got : -1;
    }
    got += (size_t)r;
    if (b->kind != BodyKind::Close) b->left -= r;
    if (b->kind == BodyKind::Chunked && b->left <= 0) {
      const int c = rawByte(b, deadline);
      if (c == '\r') rawByte(b, deadline);
      else if (c < 0) return (int)got;
      b->chunkNeedSize = true;
    }
  }
  return (int)got;
}

static bool bodyRead(UtterBody *b, uint8_t *dst, size_t n, unsigned long deadline) {
  const int r = bodyReadSome(b, dst, n, deadline);
  return r == (int)n;
}

static bool bodySkip(UtterBody *b, uint32_t n, unsigned long deadline) {
  uint8_t tmp[256];
  while (n) {
    const uint32_t take = n > sizeof(tmp) ? (uint32_t)sizeof(tmp) : n;
    if (!bodyRead(b, tmp, take, deadline)) return false;
    n -= take;
  }
  return true;
}

static void playPcm(const uint8_t *data, size_t len) {
  if (gMute || gStopPlay || !data || !len) return;
  size_t off = 0;
  uint8_t zeroStall = 0;
  while (off < len) {
    if (gStopPlay || gCancelUtter) {
      gAudioPlaying = false;
      return;
    }
    if (gScreen == Screen::Reply) pollReplyTouch();
    if (gStopPlay || gCancelUtter) {
      gAudioPlaying = false;
      return;
    }
    size_t n = len - off;
    if (n > 512) n = 512;
    const size_t w = i2s.write(data + off, n);
    if (w == 0) {
      // Do not skip the chunk (that jumped the keep and looked frozen).
      if (++zeroStall > 40) {
        gAudioPlaying = false;
        return;
      }
      delay(2);
      continue;
    }
    zeroStall = 0;
    // #89 / fw 33: first successful I2S is to-ear (stop).
    // fw 35 start is PTT release. Not first AUDIO TCP frame,
    // not server META. Mute never writes — no mark.
    // stopRttClock is one-shot (gRttHoldMs).
    stopRttClock();
    off += w;
    noteCritPlay(off);
  }
}

static void appendDelta(String *live, const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n && live->length() < kReplyMax; i++) {
    *live += (char)p[i];
  }
}

static void paintLiveReply(const String &live) {
  if (!live.length()) return;
  showSpeech("", live);
}

static size_t utf8Floor(const String &s, size_t i) {
  if (i >= s.length()) return s.length();
  while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) i--;
  return i;
}

// Heard PCM: never ahead of bytes written to I2S, but do not treat a
// write-burst as already spoken (speaker playhead ≈ wall clock).
static size_t heardPcmBytes(size_t pcmWritten, uint32_t firstPcmMs) {
  if (!pcmWritten) return 0;
  if (!firstPcmMs) return pcmWritten;
  const size_t heard = (size_t)(millis() - firstPcmMs) * (kPcmBytesPerSec / 1000);
  return heard < pcmWritten ? heard : pcmWritten;
}

// Prefix of `live` for this much heard PCM. Mute / END snap to the full
// string. Word-boundary when we can (last space) so we do not blit a
// mid-word glyph; first in-progress word still grows so "Hi" is not
// delayed until a later space. Late deltas (spoken >= live) show all
// we have; early / multi-word xAI blobs drip as speech progresses.
static String revealReply(const String &live, size_t heardPcm, bool snapFull) {
  if (!live.length()) return String();
  if (snapFull) return live;
  const size_t spoken =
      (size_t)((heardPcm * (uint64_t)kSpeechCharsPerSec) / kPcmBytesPerSec) +
      kRevealLeadChars;
  if (spoken >= live.length()) return live;
  size_t cut = utf8Floor(live, spoken);
  size_t sp = cut;
  while (sp > 0 && live[sp - 1] != ' ' && live[sp - 1] != '\n') {
    sp--;
  }
  if (sp > 0) cut = sp;
  if (!cut) return String();
  return live.substring(0, cut);
}

static void maybePaintKaraoke(const String &live, size_t pcmWritten,
                             uint32_t firstPcmMs, bool ended, uint32_t *lastPaint,
                             String *lastShown) {
  if (gHoldStreamDisplay) return;
  if (!live.length()) return;
  const bool snapFull = gMute || ended || gStopPlay;
  if (!snapFull && pcmWritten < kPaintAfterPcm) return;
  const String shown =
      revealReply(live, heardPcmBytes(pcmWritten, firstPcmMs), snapFull);
  if (!shown.length()) return;
  const bool due =
      ended || *lastPaint == 0 || (millis() - *lastPaint >= kPaintMinMs);
  if (!due) return;
  if (!ended && shown == *lastShown) return;
  paintLiveReply(shown);
  *lastPaint = millis();
  *lastShown = shown;
}

void playWav(const uint8_t *data, size_t len);

static UtterStatus readLegacyWav(UtterBody *b, const String &replyHdr) {
  size_t cap = 64 * 1024;
  if (b->kind == BodyKind::Length && b->left > 44) {
    cap = (size_t)b->left;
  }
  // Convex v.bytes() is ~1 MB ≈ 30 s. Truncate; do not shrink to 64 KB.
  if (cap > kWavKeepMax) cap = kWavKeepMax;
  uint8_t *buf = (uint8_t *)ps_malloc(cap);
  if (!buf) return UtterStatus::Fail;
  size_t got = 0;
  const unsigned long t0 = millis();
  while (got < cap && millis() - t0 < 30000) {
    if (gCancelUtter) {
      free(buf);
      return UtterStatus::Canceled;
    }
    const unsigned long deadline = millis() + kBodyIdleMs;
    size_t want = cap - got;
    if (want > 2048) want = 2048;
    const int n = bodyReadSome(b, buf + got, want, deadline);
    if (n == -2 || gCancelUtter) {
      free(buf);
      return UtterStatus::Canceled;
    }
    if (n <= 0) break;
    got += (size_t)n;
  }
  if (gCancelUtter) {
    free(buf);
    return UtterStatus::Canceled;
  }
  if (got <= 44) {
    free(buf);
    return UtterStatus::Fail;
  }
  gLastReply = urlDecode(replyHdr);
  gTurnLive = true;
  gStopPlay = false;
  gAudioPlaying = !gMute;
  showLastReply();
  if (!gMute) {
    playWav(buf, got);
  }
  endTurnAudio();
  size_t off = 0;
  if (got > 44 && memcmp(buf, "RIFF", 4) == 0) off = 44;
  freePendPcm();
  appendPendPcm(buf + off, got - off);
  commitPendPcm();
  free(buf);
  return UtterStatus::Ok;
}

// fw 39: loop owns TLS/framing/Replay storage; one worker owns live I2S.
// fw45: existing orb task may send small internal-RAM Talking patches after
// first audio with spare queued PCM. Full canvas/karaoke and touch stay frozen.
// Join before freeing memory, committing Replay, or returning to sleep.
// fw 60 / #141: 512 KiB = 16 s of reply. The server sends 4-6x faster than
// realtime, so the old 64 KiB (2 s) filled within a second and then held the
// socket back; a late Wi-Fi hiccup had only 2 s to hide in. The start
// watermark (kPlayPrebuf, 100 ms) is unchanged, so first audio is not delayed.
// A fragmented PSRAM heap falls back to the old size instead of failing.
static const uint32_t kStreamQueueBytes = 512 * 1024;
static const uint32_t kStreamQueueFallbackBytes = 64 * 1024;
struct StreamQueueAlloc { uint8_t *storage; uint32_t capacity; };
static StreamQueueAlloc allocStreamQueue(bool mute) {
  if (mute) return {nullptr, 0};
  if (auto *p = (uint8_t *)ps_malloc(kStreamQueueBytes)) return {p, kStreamQueueBytes};
  if (auto *p = (uint8_t *)ps_malloc(kStreamQueueFallbackBytes)) {
    Serial.println("utter queue fallback 64k");
    return {p, kStreamQueueFallbackBytes};
  }
  return {nullptr, 0};
}
// Installed Arduino I2S defaults: 6 descriptors * 240 samples / 16 kHz =
// 90 ms. Allow that DMA tail to finish before releasing playback ownership.
static const uint32_t kStreamDmaTailMs = 100;

static uint32_t gTalkNextId = 0;

struct StreamSession {
  const uint32_t viewId = ++gTalkNextId;
  const bool muted;
  const StreamQueueAlloc alloc;
  uint8_t *const storage;
  PcmRing queue;
  std::atomic<bool> abort{false}, failed{false};
  std::atomic<bool> audioDone{true};
  std::atomic<uint32_t> pcmWritten{0}, firstPcmAt{0};
  uint32_t maxEmptyWaitMs = 0; // PCM owner; read only after joining
  uint32_t zeroWrites = 0;
  UnderrunWindow underruns;     // PCM owner; read only after joining
  std::atomic<uint32_t> underrunsLive{0};  // same count, for the orb task (#142)
  const uint32_t started = millis();
  // fw 59: reply text so far, for the Talking screen. Append-only: the loop
  // writes bytes then publishes the length; the orb task copies up to it.
  char *const text;
  std::atomic<uint32_t> textLen{0};

  explicit StreamSession(bool mute)
      : muted(mute), alloc(allocStreamQueue(mute)), storage(alloc.storage),
        queue(alloc.storage, alloc.capacity), text(mute ? nullptr : (char *)ps_malloc(kReplyMax)) {}

  void appendText(const uint8_t *p, size_t n) {
    if (!text) return;
    const uint32_t len = textLen.load(std::memory_order_relaxed);
    const size_t add = std::min<size_t>(n, kReplyMax - len);
    memcpy(text + len, p, add);
    textLen.store(len + add, std::memory_order_release);
  }

  void join(bool cancel) {
    if (cancel) {
      abort = true;
    }
    queue.finish();
    while (!audioDone.load()) {
      if (gCancelUtter) {
        abort = true;
      }
      delay(2);
    }
  }

  ~StreamSession() {
    join(true);
    free(text);
    free(storage);
  }
};

// Never touches the PSRAM canvas. Single core0 owner; ordinary .bss stays in
// internal DRAM. Native rotation keeps panel MADCTL unchanged (always0).
static uint16_t gTalkingPixels[64 * 64];
static SessionView<StreamSession> gTalkingView;
static std::atomic<uint32_t> gTalkingSeenId{0};
static bool gTalkingDisabled=false;
static std::atomic<uint32_t> gTalkingFrames{0}, gTalkingMaxUs{0};

struct TalkingSnapshot {
  uint32_t id=0; bool ready=false;
  uint32_t written=0, underruns=0; size_t queued=0; bool allReceived=false, stopped=true;
};
static TalkingSnapshot talkingSnapshot() {
  TalkingSnapshot snap;
  gTalkingView.read([&](const StreamSession &s) {
    snap.id=s.viewId;
    snap.written=s.pcmWritten.load();
    snap.queued=s.queue.observedAvailable();
    snap.allReceived=s.queue.finished();
    snap.stopped=s.muted || s.abort.load() || s.failed.load() || s.audioDone.load();
    snap.underruns=s.underrunsLive.load(std::memory_order_relaxed);
    snap.ready=pebble_talking::allowed(snap.written,snap.queued,snap.stopped);
  });
  return snap; // no session reference escapes the reader lease
}

static bool talkingReady(uint32_t id) {
  if (gOrb != OrbMode::Talking || gCancelUtter || gStopPlay) return false;
  const auto snap=talkingSnapshot();
  return snap.id==id && snap.ready;
}

static bool presentTalkingPatch(pebble_talking::Patch &patch,uint32_t id) {
  if (!talkingReady(id)) return false;
  const uint32_t started=micros();
  // Mutable bitmap overload uses the driver's bulk transfer path, not one
  // SPI transaction per pixel. Every region/origin/extent is even.
  panel->draw16bitRGBBitmap(patch.nx,patch.ny,patch.pixels,patch.nw,patch.nh);
  const uint32_t us=micros()-started;
  if (us>gTalkingMaxUs.load()) gTalkingMaxUs.store(us);
  if (us>6000) gTalkingDisabled=true; // fail closed for the rest of this turn
  return !gTalkingDisabled;
}


// fw 59 (James): while it speaks, show the reply text with nothing animating.
// Lines are added as text arrives and never move; the finished-reply screen
// (paintSpeech, top-aligned) draws the same lines in the same places, so the
// end of speech changes nothing but the Replay button. Same guards as the old
// Talking motion: no transfer before first audio or under 8000 queued bytes,
// one transfer at a time with a yield, any transfer over 6 ms stops painting
// for the rest of the turn (the final screen still shows everything).
static char gTalkText[kReplyMax + 1];
static uint32_t gTalkTextLen = 0, gTalkScanned = 0;
static int gTalkClearRow = 0, gTalkLinesDone = 0;
// Current on-glass layout and the strip-by-strip transfer of a new one.
static int gTalkLaidN = 0, gTalkLaidTop = 0, gTalkBlitRow = -1, gTalkBlitTo = 0;
static String gTalkLine, gTalkWord;
static String gTalkLines[kSpeechVis];
static constexpr int kTalkLineX = 76, kTalkLineW = 314, kTalkStripH = 12;
static_assert(kTalkLineW * kTalkStripH <= 4096, "a text strip must fit the 8 KiB scratch");
static_assert((kTalkLineX & 1) == 0 && (kTalkLineW & 1) == 0 && (kTalkStripH & 1) == 0 &&
              (kSpeechTop & 1) == 0 && (kSpeechLineH & 1) == 0, "every panel window must be even");

static void talkCompleteLine(const String &line) {
  if (!line.length()) return;
  if (gTalkLinesDone < kSpeechVis) gTalkLines[gTalkLinesDone] = line;
  ++gTalkLinesDone;
}

// Same greedy wrap as wrapSpeech, but a word only counts once a space or
// newline ends it (deltas can split a word), and only finished lines paint.
static void talkWrapNewText() {
  // Keeps counting past the first page: more lines than fit means the final
  // screen is top-aligned, so the live layout must be too.
  for (; gTalkScanned < gTalkTextLen && gTalkLinesDone <= kSpeechVis; ++gTalkScanned) {
    const char ch = gTalkText[gTalkScanned];
    if (ch != ' ' && ch != '\n') { gTalkWord += ch; continue; }
    const String trial = gTalkLine.length() ? gTalkLine + " " + gTalkWord : gTalkWord;
    int16_t x1, y1;
    uint16_t tw, th;
    gfx->getTextBounds(trial.c_str(), 0, 0, &x1, &y1, &tw, &th);
    if (tw > kSpeechMaxW && gTalkLine.length()) {
      talkCompleteLine(gTalkLine);
      gTalkLine = gTalkWord;
    } else {
      gTalkLine = trial;
    }
    gTalkWord = "";
    if (ch == '\n' && gTalkLine.length()) {
      talkCompleteLine(gTalkLine);
      gTalkLine = "";
    }
  }
}

static bool talkFillLogical(int x, int y, int w, int h, uint32_t id) {
  if (!talkingReady(id)) return false;
  const pebble_talking::Patch rect(nullptr, x, y, w, h, gRot);
  const uint32_t started = micros();
  panel->fillRect(rect.nx, rect.ny, rect.nw, rect.nh, RGB565_BLACK);
  const uint32_t us = micros() - started;
  if (us > gTalkingMaxUs.load()) gTalkingMaxUs.store(us);
  if (us > 6000) gTalkingDisabled = true;
  return !gTalkingDisabled;
}

// Copy one logical rectangle of the canvas (native order) into the internal
// scratch and send just that. The canvas is only drawn by this task now.
static bool talkBlitFromCanvas(int x, int y, int w, int h, uint32_t id) {
  pebble_talking::Patch patch(gTalkingPixels, x, y, w, h, gRot);
  const uint16_t *fb = gfx->getFramebuffer();
  for (int row = 0; row < patch.nh; ++row) {
    memcpy(patch.pixels + row * patch.nw, fb + (patch.ny + row) * LCD_WIDTH + patch.nx,
           size_t(patch.nw) * sizeof(uint16_t));
  }
  return presentTalkingPatch(patch, id);
}

static uint32_t drawTalkingFrame() {
  const auto snap=talkingSnapshot();
  if(!snap.id) return 20;
  if(snap.id!=gTalkingSeenId) {
    gTalkingSeenId=snap.id;
    gTalkTextLen=gTalkScanned=0; gTalkClearRow=gTalkLinesDone=0;
    gTalkLaidN=gTalkLaidTop=0; gTalkBlitRow=-1; gTalkBlitTo=0;
    gTalkLine=""; gTalkWord="";
    gTalkingDisabled=false; gTalkingFrames=0; gTalkingMaxUs=0;
    gfx->setTextSize(2);
    gfx->setTextWrap(false);
  }
  if(!snap.ready || gTalkingDisabled || !talkingReady(snap.id)) return 20;
  // 1. Clear the last Thinking frame, a 16-row band per transfer.
  if(gTalkClearRow<LCD_HEIGHT) {
    const int h=std::min(16,LCD_HEIGHT-gTalkClearRow);
    if(talkFillLogical(0,gTalkClearRow,LCD_WIDTH,h,snap.id)) gTalkClearRow+=h;
    return 2;
  }
  // 2. Pick up new text (a short lease copy) and wrap it.
  if(gTalkTextLen<kReplyMax) {
    gTalkingView.read([&](const StreamSession &s) {
      if(s.viewId!=snap.id || !s.text) return;
      const uint32_t len=std::min<uint32_t>(s.textLen.load(std::memory_order_acquire),kReplyMax);
      if(len>gTalkTextLen) { memcpy(gTalkText+gTalkTextLen,s.text+gTalkTextLen,len-gTalkTextLen); gTalkTextLen=len; }
    });
    talkWrapNewText();
  }
  // 3. Lay out the finished lines centred (same maths as the final screen):
  // each new line nudges the block up half a line. Draw the new layout into
  // the canvas once, then send the changed rows a strip per transfer.
  if(gTalkBlitRow<0) {
    const int n=std::min(gTalkLinesDone,kSpeechVis);
    const int top=speechTopFor(gTalkLinesDone,true);
    if(n==0 || (n==gTalkLaidN && top==gTalkLaidTop)) return 40;
    const int oldTop=gTalkLaidN?gTalkLaidTop:top, oldBottom=oldTop+gTalkLaidN*kSpeechLineH;
    const int from=std::min(oldTop,top)&~1;
    const int to=(std::max(oldBottom,top+n*kSpeechLineH)+1)&~1;
    gfx->fillRect(kTalkLineX,from,kTalkLineW,to-from,RGB565_BLACK);
    gfx->setTextColor(RGB565_WHITE);
    for(int i=0;i<n;++i) {
      int16_t x1, y1;
      uint16_t tw, th;
      gfx->getTextBounds(gTalkLines[i].c_str(),0,0,&x1,&y1,&tw,&th);
      int16_t x=((LCD_WIDTH-(int16_t)tw)/2)&~1;
      if(x<kSpeechLeft) x=kSpeechLeft;
      gfx->setCursor(x,top+i*kSpeechLineH);
      gfx->print(gTalkLines[i]);
    }
    gTalkLaidN=n; gTalkLaidTop=top; gTalkBlitRow=from; gTalkBlitTo=to;
  }
  const int h=std::min(kTalkStripH,gTalkBlitTo-gTalkBlitRow);
  if(!talkBlitFromCanvas(kTalkLineX,gTalkBlitRow,kTalkLineW,h,snap.id)) return 20;
  gTalkBlitRow+=h;
  if(gTalkBlitRow>=gTalkBlitTo) { gTalkBlitRow=-1; gTalkingFrames.fetch_add(1); }
  return 2;
}

// fw 60 / #142: one Talking frame. The ribbon in State::Talking follows the
// reply's loudness; pebble_talking::ribbonStep decides draw / hold / fall back.
static uint32_t drawTalkingTurn(uint32_t elapsedMs) {
  const auto snap=talkingSnapshot();
  if(!snap.id) return 20;
  if(snap.id!=gTalkRibbonId) {
    gTalkRibbonId=snap.id;
    gTalkRibbonFrames=gTalkRibbonMaxUs=gTalkRibbonHolds=gTalkRibbonLastUs=0;
    gTalkRibbonStarted=false;
    gTalkRibbonOn=gTalkRibbonPref && (glassRenderer() || ribbonRenderer());
    gTalkRibbonEnd=gTalkRibbonOn?nullptr:gTalkRibbonPref?"no-renderer":"off";
  }
  if(!gTalkRibbonOn) return drawTalkingFrame();
  using RS=pebble_talking::RibbonStep;
  const uint32_t under=gTalkRibbonStarted?snap.underruns-gTalkRibbonUnderBase:0;
  const RS step=pebble_talking::ribbonStep(snap.written,snap.queued,snap.allReceived,snap.stopped,
                                           under,gTalkRibbonLastUs);
  if(step==RS::Fallback) {
    gTalkRibbonOn=false;
    gTalkRibbonEnd=under?"underrun":"slow-frame";
    gPresentedOrb=false;
    return 2;  // next frame: drawTalkingFrame clears the ribbon and lays out the text
  }
  // BOOT stopped the speaker: keep the ribbon moving (no voice) while the rest
  // of the reply downloads, rather than freezing until the text appears.
  const bool bootStopped=gBootStoppedReply.load() && gTalkRibbonStarted && step!=RS::Fallback;
  if(step==RS::Hold && !bootStopped) { ++gTalkRibbonHolds; return 20; }
  if(!gTalkRibbonStarted) {
    gTalkRibbonStarted=true;
    gTalkRibbonUnderBase=snap.underruns;
    // "Speaking" straight away: each frame of a caption fade is a full 434 KB send.
    gOrbMotion.settle(pebble_motion::State::Talking);
    gPresentedOrb=false;  // one full frame swaps the caption
  }
  const uint32_t started=micros();
  drawOrbitalFrame(OrbMode::Talking,elapsedMs);
  const uint32_t us=micros()-started;
  gTalkRibbonLastUs=us;
  if(us>gTalkRibbonMaxUs) gTalkRibbonMaxUs=us;
  ++gTalkRibbonFrames;
  const uint32_t ms=us/1000;
  return ms<kTalkRibbonFrameMs?kTalkRibbonFrameMs-ms:1;
}

static void detachTalkingView() {
  gTalkingView.clear();
  // Wait only for a tiny atomic snapshot, never for a display transfer. This
  // runs after audio join; no retained StreamSession pointer can outlive it.
  while (gTalkingView.busy()) delay(1);
}

static void streamPcmTask(void *arg) {
  auto &s = *(StreamSession *)arg;
  uint8_t chunk[512];
  bool started = false;
  uint32_t lastWriteAt = 0, emptySince = 0;
  while (!s.abort.load() && !gCancelUtter && !gStopPlay) {
    if (!started) {
      if (s.queue.available() < kPlayPrebuf && !s.queue.finished()) {
        delay(2);
        continue;
      }
      if (s.queue.drained()) break;
      primeI2sTx();
      started = true;
    }
    const size_t n = s.queue.read(chunk, sizeof(chunk));
    if (!n) {
      if (s.queue.drained()) break;
      if (!emptySince) emptySince = millis();
      delay(2);
      continue;
    }
    if (emptySince) {
      const uint32_t gap = millis() - emptySince;
      if (gap > s.maxEmptyWaitMs) s.maxEmptyWaitMs = gap;
      emptySince = 0;
    }
    {
      // #142: the Talking ribbon follows the reply. One sum of squares per
      // 16 ms chunk, one atomic store; nothing waits on the orb.
      const int16_t *v = (const int16_t *)chunk;
      const size_t count = n / 2;
      int64_t sq = 0;
      for (size_t i = 0; i < count; ++i) sq += int32_t(v[i]) * v[i];
      const float rms = count ? sqrtf(float(sq) / float(count)) / 32768.0f : 0;
      gReplyLevel.store(uint16_t(pebble_ribbon::levelFromRms(rms) * 1000));
    }
    size_t off = 0;
    uint8_t zeroStall = 0;
    while (off < n && !s.abort.load() && !gCancelUtter && !gStopPlay) {
      const size_t w = i2s.write(chunk + off, n - off);
      if (!w) {
        s.zeroWrites++;
        if (++zeroStall > 40) {
          s.failed = true;
          s.abort = true;
          break;
        }
        delay(2);
        continue;
      }
      if (w > n - off || (w & 1)) {
        s.failed = true;
        s.abort = true;
        break;
      }
      zeroStall = 0;
      lastWriteAt = millis();
      s.underruns.mark();
      s.underrunsLive.store(s.underruns.count(), std::memory_order_relaxed);
      if (!s.pcmWritten.load()) {
        s.firstPcmAt = lastWriteAt;
        gReplyAudible.store(true);  // Thinking hands the screen to the text
        gReplySpeaking.store(true);
      }
      off += w;
      s.pcmWritten.fetch_add(w);
      // No battery polling/I2C/Serial on this task. This is a cached flag.
      if (gBatCrit && !gOtaBusy && s.pcmWritten.load() >= kCritStoryBytes) {
        gStopPlay = true;
      }
    }
  }
  while (lastWriteAt && !s.abort.load() && !gCancelUtter && !gStopPlay &&
         millis() - lastWriteAt < kStreamDmaTailMs) delay(2);
  // Last access to the session. The caller may free it after this store.
  s.audioDone.store(true, std::memory_order_release);
  vTaskDelete(nullptr);
}

static UtterStatus readUtterStream(UtterBody *b) {
  std::unique_ptr<uint8_t, decltype(&free)> pay(
      (uint8_t *)ps_malloc(kTextFrameMax), &free);
  std::unique_ptr<StreamSession> state(new (std::nothrow) StreamSession(gMute));
  if (!pay || !state || (!gMute && !state->storage)) {
    return UtterStatus::Fail;
  }
  auto &s = *state;
  freePendPcm();
  String live;
  live.reserve(kReplyMax);
  String lastShown;
  uint32_t lastPaint = 0;
  uint32_t receivedPcm = 0, firstFrameMs = 0, lastFrameAt = 0;
  uint32_t maxFrameGapMs = 0, highWater = 0, backpressureMs = 0;
  bool metaApplied = false;
  gTurnLive = true;
  gStopPlay = false;
  gReplySpeaking = false;
  gBootStoppedReply = false;
  gAudioPlaying = !s.muted;
  if (!s.muted) {
    gTalkingView.publish(&s);
    gOrb = OrbMode::Talking;
  }
  b->audioFailed = &s.failed;

  auto finish = [&](UtterStatus result) {
    s.join(result != UtterStatus::Ok);
    gReplySpeaking = false;
    if (!s.muted) detachTalkingView();
    b->audioFailed = nullptr;
    if (gCancelUtter) result = UtterStatus::Canceled;
    else if (s.failed.load()) result = UtterStatus::Fail;
    const uint32_t written = s.pcmWritten.load();
    if (written) stopRttClockAt(s.firstPcmAt.load());
    if (result == UtterStatus::Ok) {
      gLastReply = live;
      commitPendPcm();
    } else {
      freePendPcm();
    }
    endTurnAudio();
    // Read worker-owned counters only after join; keep prior audible playback
    // if this attempt failed before writing PCM. No extra I2S-path work.
    if (written) {
      gLastPlaybackDiagnostic = {true, s.maxEmptyWaitMs, highWater, s.zeroWrites,
                                 s.underruns.count()};
    }
    Serial.printf("utter stream pcm %lu/%lu first_frame_ms %lu frame_gap_max_ms %lu queue_high %lu/%lu backpressure_ms %lu queue_wait_max_ms %lu i2s_zero %lu underrun %lu\n",
                  (unsigned long)written, (unsigned long)receivedPcm,
                  (unsigned long)firstFrameMs, (unsigned long)maxFrameGapMs,
                  (unsigned long)highWater, (unsigned long)s.queue.capacity(),
                  (unsigned long)backpressureMs,
                  (unsigned long)s.maxEmptyWaitMs, (unsigned long)s.zeroWrites,
                  (unsigned long)s.underruns.count());
    return result;
  };

  if (!gMute) {
    s.audioDone = false;
    if (xTaskCreatePinnedToCore(streamPcmTask, "stream-pcm", 4096, &s, 3,
                                nullptr, 1) != pdPASS) {
      s.audioDone = true;
      return finish(UtterStatus::Fail);
    }
  }

  for (;;) {
    if (gCancelUtter) return finish(UtterStatus::Canceled);
    if (s.failed.load() || millis() - s.started > kBodyTotalMs) {
      return finish(UtterStatus::Fail);
    }
    const unsigned long deadline = millis() + kBodyIdleMs;
    uint8_t hdr[5];
    if (!bodyRead(b, hdr, sizeof(hdr), deadline)) return finish(UtterStatus::Fail);
    const uint8_t type = hdr[0];
    const uint32_t plen = be32(hdr + 1);
    if (type == kFrmAudio && (plen > kAudioFrameMax || (plen & 1))) {
      return finish(UtterStatus::Fail);
    }
    const uint32_t cap = type == kFrmAudio ? kAudioFrameMax : kTextFrameMax;
    const uint32_t take = plen < cap ? plen : cap;
    if (take && !bodyRead(b, pay.get(), take, deadline)) return finish(UtterStatus::Fail);
    if (plen > take && !bodySkip(b, plen - take, deadline)) return finish(UtterStatus::Fail);

    if (type == kFrmDelta) {
      appendDelta(&live, pay.get(), take);
      if (!s.muted) s.appendText(pay.get(), take);
      if (s.muted && live.length()) {
        gScreen = Screen::Reply;
        maybePaintKaraoke(live, 0, 0, false, &lastPaint, &lastShown);
      }
    } else if (type == kFrmAudio && take) {
      const uint32_t now = millis();
      if (!receivedPcm) {
        firstFrameMs = now - s.started;
        gTurnStages.firstFrame = (int)firstFrameMs;
      }
      else if (now - lastFrameAt > maxFrameGapMs) maxFrameGapMs = now - lastFrameAt;
      lastFrameAt = now;
      receivedPcm += take;
      appendPendPcm(pay.get(), take);
      size_t off = 0;
      while (!s.muted && !gStopPlay && off < take) {
        if (gCancelUtter) return finish(UtterStatus::Canceled);
        if (s.failed.load() || millis() - s.started > kBodyTotalMs) {
          return finish(UtterStatus::Fail);
        }
        const size_t n = s.queue.write(pay.get() + off, take - off);
        off += n;
        const uint32_t queued = s.queue.available();
        if (queued > highWater) highWater = queued;
        if (!n) {
          const uint32_t waitAt = millis();
          delay(2);
          backpressureMs += millis() - waitAt;
        }
      }
    } else if (type == kFrmEnd) {
      String json;
      json.reserve(take);
      for (uint32_t i = 0; i < take; i++) json += (char)pay.get()[i];
      String reply;
      jsonQuoted(json, "reply", &reply);
      if (reply.length()) {
        if (reply.length() > kReplyMax) reply = reply.substring(0, kReplyMax);
        live = reply;
      }
      return finish(live.length() || receivedPcm ? UtterStatus::Ok : UtterStatus::Fail);
    } else if (type == kFrmErr) {
      // Never commit partial text/PCM from a failed response.
      return finish(UtterStatus::StreamError);
    } else if (type == kFrmMeta && !metaApplied && !receivedPcm && !live.length()) {
      String json;
      json.reserve(take);
      for (uint32_t i = 0; i < take; i++) json += (char)pay.get()[i];
      applyMetaLevels(json);
      metaApplied = true;
    }
    // USER_TRANSCRIPT / unknown frame types are intentionally ignored.
    if (s.muted && gScreen == Screen::Reply) pollReplyTouch();
  }
}

// fw 33: after WIFI_OFF sleep, wake + hold already begin() in
// parallel. Do not block hold-to-talk → POST for 12 s + 8 s
// (James on fw 32: first speech felt ~40 s). Short ready check
// only — already has IP is a no-op. Still not ready → net?
// quickly; join stays running for the next hold. Require a
// local IP, not just WL_CONNECTED. Cancel returns false and
// leaves the join running (do not WIFI_OFF).
static const uint32_t kWifiReadyMs = 2000;

static bool waitWifiReady(uint32_t ms) {
  kickWifiJoin();
  if (wifiHasIp()) return true;
  Serial.println("wifi wait");
  const uint32_t t0 = millis();
  while (!wifiHasIp() && millis() - t0 < ms) {
    if (gCancelUtter) {
      Serial.println("wifi wait cancel");
      return false;
    }
    delay(20);
  }
  const bool ok = wifiHasIp();
  Serial.printf("wifi ready %d %lu\n", ok ? 1 : 0,
                (unsigned long)(millis() - t0));
  return ok;
}

// #149: idle-only RGB565 screenshot over USB CDC. Decode with scripts/screenshot-pebble.py.
static void dumpScreenshotSerial() {
  if (gTurnLive || gAudioPlaying || gReplaying || gOtaBusy) {
    Serial.println("ERR screenshot busy");
    return;
  }
  const OrbMode prevOrb = gOrb;
  if (prevOrb != OrbMode::Off) stopOrb();
  // fw 63 renders live animations straight into internal-SRAM DMA buffers (no
  // PSRAM fb writes), so materialize the current glass frame into fb for USB capture.
  if (prevOrb != OrbMode::Off && gGlassRenderer && gGlassBgFb && gfx->getFramebuffer()) {
    gGlassRenderer->renderTile(gfx->getFramebuffer(), gRot, gGlassBgFb, {0, 0, LCD_WIDTH, LCD_HEIGHT});
  }
  const uint8_t *fb = reinterpret_cast<const uint8_t *>(gfx->getFramebuffer());
  if (!fb) {
    if (prevOrb != OrbMode::Off) startOrb(prevOrb);
    Serial.println("ERR screenshot no-fb");
    return;
  }
  const size_t total = size_t(LCD_WIDTH) * size_t(LCD_HEIGHT) * 2;
  Serial.printf("PEBBLE_RGB565 %d %d %d\n", LCD_WIDTH, LCD_HEIGHT, int(gRot));
  static constexpr char kHex[] = "0123456789abcdef";
  char line[257];
  for (size_t off = 0; off < total; off += 128) {
    const size_t n = std::min<size_t>(128, total - off);
    for (size_t i = 0; i < n; ++i) {
      const uint8_t b = fb[off + i];
      line[2 * i] = kHex[b >> 4];
      line[2 * i + 1] = kHex[b & 15];
    }
    line[2 * n] = 0;
    Serial.print("PEBBLE_DATA ");
    Serial.println(line);
  }
  Serial.println("PEBBLE_END");
  Serial.flush();
  if (prevOrb != OrbMode::Off && !gAsleep) startOrb(prevOrb);
}

// #150: deterministic offline playout + Talking ribbon stress test over USB.
// Exercises the real 512 KiB ring, I2S worker, underrun watch, and Talking
// ribbon without Wi-Fi or server variables.
static void runLocalPlaytest(bool burst) {
  if (gTurnLive || gAudioPlaying || gReplaying || gOtaBusy || gAsleep) {
    Serial.println("ERR playtest busy");
    return;
  }
  cpuFull();
  dropTlsPreconnect();
  phoneRadioQuiesce();
  std::unique_ptr<StreamSession> state(new (std::nothrow) StreamSession(false));
  if (!state || !state->storage) {
    Serial.println("ERR playtest mem");
    return;
  }
  auto &s = *state;
  gTurnLive = true;
  gStopPlay = false;
  gCancelUtter = false;
  gReplySpeaking = false;
  gBootStoppedReply = false;
  gAudioPlaying = true;
  gTalkingView.publish(&s);
  startOrb(OrbMode::Talking);
  s.audioDone = false;
  if (xTaskCreatePinnedToCore(streamPcmTask, "stream-pcm", 4096, &s, 3, nullptr, 1) != pdPASS) {
    s.audioDone = true;
    detachTalkingView();
    endTurnAudio();
    stopOrb();
    Serial.println("ERR playtest task");
    return;
  }

  // 3.5 s of 16 kHz mono PCM (175 x 20 ms chunks = 320 samples each).
  static constexpr int kChunks = 175;
  static constexpr int kChunkSamples = 320;
  int16_t buf[kChunkSamples];
  uint32_t totalBytes = 0, highWater = 0;
  uint32_t sampleIdx = 0;
  const uint32_t t0 = millis();
  for (int c = 0; c < kChunks && !gStopPlay && !s.failed.load(); ++c) {
    // In burst mode, pause delivery for 480 ms at chunks 45 and 110, then
    // immediately burst the next 24 packets (inspired by openai-live-esp32).
    if (burst && (c == 45 || c == 110)) {
      delay(480);
    } else if (!burst || (c < 45 || (c >= 69 && c < 110) || c >= 134)) {
      const uint32_t targetMs = uint32_t(c) * 20u;
      while ((int32_t)(millis() - t0) < (int32_t)targetMs) delay(2);
    }
    for (int i = 0; i < kChunkSamples; ++i, ++sampleIdx) {
      const float t = float(sampleIdx) / float(SAMPLE_RATE);
      const float env = 0.25f + 0.75f * fabsf(sinf(2.0f * 3.1415926f * 2.5f * t));
      const float wave = 0.65f * sinf(2.0f * 3.1415926f * 330.0f * t) +
                         0.35f * sinf(2.0f * 3.1415926f * 495.0f * t);
      buf[i] = int16_t(wave * env * 9000.0f);
    }
    const uint8_t *raw = reinterpret_cast<const uint8_t *>(buf);
    size_t off = 0;
    const size_t nbytes = sizeof(buf);
    while (off < nbytes && !gStopPlay && !s.failed.load()) {
      const size_t w = s.queue.write(raw + off, nbytes - off);
      off += w;
      const uint32_t q = s.queue.available();
      if (q > highWater) highWater = q;
      if (!w) delay(2);
    }
    totalBytes += off;
  }

  s.join(false);
  gReplySpeaking = false;
  detachTalkingView();
  stopOrb();
  endTurnAudio();
  const uint32_t written = s.pcmWritten.load();
  const char *ribEnd = gTalkRibbonEnd ? gTalkRibbonEnd : (gTalkRibbonStarted ? "ribbon" : "text");
  Serial.printf("OK playtest mode=%s bytes=%lu written=%lu queue_high=%lu/%lu empty_ms=%lu zero=%lu underrun=%lu ribbon_frames=%lu ribbon_max_us=%lu ribbon_end=%s\n",
                burst ? "burst" : "steady", (unsigned long)totalBytes, (unsigned long)written,
                (unsigned long)highWater, (unsigned long)s.queue.capacity(),
                (unsigned long)s.maxEmptyWaitMs, (unsigned long)s.zeroWrites,
                (unsigned long)s.underruns.count(), (unsigned long)gTalkRibbonFrames,
                (unsigned long)gTalkRibbonMaxUs, ribEnd);
  noteIdleActivity();
  if (gScreen == Screen::Reply && gLastReply.length()) paintSpeech(false, true);
  else goIdle();
}

// Deferred serial + settings diagnostics. No credentials, transcript, or HTTP.
// -1 means a stage was not attempted; 'stage' identifies where a failure left us.
struct UtterTimings {
  const uint32_t started = millis();
  int wifi = -1, tls1 = -1, tls2 = -1, upload = -1, headers = -1;
  int http = 0;
  int preconnect = 0;
  const char *stage = "start";
  DmaHeap dma;  // #139: read just before the TLS connect
  ~UtterTimings() {
    const uint32_t total = millis() - started;
    if (!gCancelUtter && strcmp(stage, "ok") != 0 && strcmp(stage, "canceled") != 0) {
      gLastRequestFailure = {stage, wifi, tls1, tls2, upload, headers, http, total, dma};
    }
    Serial.printf("utter timing stage=%s wifi_ms=%d tls1_ms=%d tls2_ms=%d upload_ms=%d headers_ms=%d total_ms=%lu dma=%lu dma_min=%lu preconnect=%d\n",
                  stage, wifi, tls1, tls2, upload, headers,
                  (unsigned long)total, (unsigned long)dma.largest, (unsigned long)dma.min, preconnect);
  }
};

static UtterStatus postUtterance(const uint8_t *wav, size_t len, bool newThread);

// fw 55: stages where the server never got the whole request (no Wi-Fi,
// TLS failed, upload cut off), so a resend cannot create a duplicate turn.
static bool lastFailBeforeServer() {
  const char *st = gLastRequestFailure.stage;
  if (!st) return false;
  return !strcmp(st, "wifi") || !strcmp(st, "config") || !strcmp(st, "tls") ||
         !strcmp(st, "upload");
}

static void noteSendFailure() {
  gFailsSinceReport++;
  gLastFailStageSinceReport = gLastRequestFailure.stage;
}

// One automatic resend when the failure happened before the server had the
// request (never after — AGENTS: do not replay a possibly accepted POST).
// Kicks the saved-network join first if Wi-Fi dropped. fw 56: only when the
// first try failed within 6 s — a slow failure means a weak link, and a
// second slow try is what made fw 55 sit ~20 s before the retry face.
static const uint32_t kAutoRetryBudgetMs = 6000;

static UtterStatus sendWithAutoRetry(const uint8_t *wav, size_t len, bool newThread,
                                     uint32_t startedAt) {
  finishLatencyReport();
  phoneRadioQuiesce();
  UtterStatus st = postUtterance(wav, len, newThread);
  if (st != UtterStatus::Fail || gCancelUtter) return st;
  noteSendFailure();
  if (!lastFailBeforeServer() || millis() - startedAt > kAutoRetryBudgetMs) return st;
  Serial.printf("utter auto retry after %s\n", gLastRequestFailure.stage);
  kickWifiJoin();
  st = postUtterance(wav, len, newThread);
  if (st == UtterStatus::Fail && !gCancelUtter) noteSendFailure();
  return st;
}

// Red net? face with a "try again" disc (same spot/hit area as Replay).
// Returns true when the disc is tapped; false on BOOT press, PWR, or 15 s.
// Also starts the saved-network rejoin in the background meanwhile.
static const uint32_t kRetryOfferMs = 15000;

static void paintRetryFace() {
  gfx->fillScreen(RGB565_MAROON);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setTextSize(4);
  int16_t x1, y1;
  uint16_t tw, th;
  gfx->getTextBounds("net?", 0, 0, &x1, &y1, &tw, &th);
  gfx->setCursor(((LCD_WIDTH - (int16_t)tw) / 2) & ~1, 180);
  gfx->print("net?");
  gfx->setTextSize(2);
  const char *hint = "tap to try again";
  gfx->getTextBounds(hint, 0, 0, &x1, &y1, &tw, &th);
  gfx->setCursor(((LCD_WIDTH - (int16_t)tw) / 2) & ~1, 300);
  gfx->print(hint);
  fillEvenDisc(kBtnCx, kBtnCy, kBtnR, RGB565_WHITE);
  drawPlayTriangle(kBtnCx, kBtnCy, RGB565_MAROON);
  present();
}

static bool offerRetry() {
  paintRetryFace();
  kickWifiJoin();
  discardPwrEvents();
  noteIdleActivity();
  const uint32_t t0 = millis();
  bool finger = false, moved = false;
  int16_t x0 = 0, y0 = 0;
  uint8_t gone = 0;
  while (millis() - t0 < kRetryOfferMs) {
    if (digitalRead(BOOT_PIN) == LOW) return false;  // loop() handles the press
    if (pollPwrEvent() != PwrAct::None) return false;
    int16_t nx, ny, lx, ly;
    if (readRawTouch(&nx, &ny)) {
      nativeToLogical(nx, ny, &lx, &ly);
      gone = 0;
      if (!finger) {
        finger = true;
        moved = false;
        x0 = lx;
        y0 = ly;
      } else if (abs((int)lx - (int)x0) > 12 || abs((int)ly - (int)y0) > 12) {
        moved = true;
      }
    } else if (finger && ++gone >= 2) {
      finger = false;
      if (!moved && inRepeatHit(x0, y0)) {
        Serial.println("utter retry tap");
        return true;
      }
    }
    delay(20);
  }
  return false;
}

static UtterStatus postUtterance(const uint8_t *wav, size_t len, bool newThread) {
  UtterTimings timing;
  gRttThisUtter = false;
  gRttHaveMs = false;
  gRttTid[0] = 0;
  gTurnStages = TurnStages();
  if (gCancelUtter) {
    utterTeardown();
    return UtterStatus::Canceled;
  }

  timing.stage = "wifi";
  static const uint32_t kTlsQuickFailMs = 2500;
  uint32_t stageAt = millis();
  const bool wifiReady = waitWifiReady(kWifiReadyMs);
  timing.wifi = millis() - stageAt;
  if (!wifiReady) {
    utterTeardown();
    return gCancelUtter ? UtterStatus::Canceled : UtterStatus::Fail;
  }

  timing.stage = "config";
  const String host = utterHost();
  if (!host.length()) return UtterStatus::Fail;

  timing.stage = "tls";
  timing.dma = dmaHeap();
  // #104 / #148: consume a warm preconnected TLS socket if one finished
  // during BOOT hold or idle preconnect and passes age + socket health checks.
  const uint32_t preJoinAt = millis();
  while (gPreBusy.load(std::memory_order_acquire)) {
    if (gCancelUtter) gPreCancel.store(true, std::memory_order_release);
    delay(2);
  }
  syncPreconnectResult();
  const int preWaitMs = (int)(millis() - preJoinAt);
  const bool hadWarm = gPrePolicy.state == pebble_tls::PreconnectPolicy::State::Ready;
  const bool usedWarm =
      !gCancelUtter &&
      gPrePolicy.takeIfUsable(millis(), wifiHasIp(), gWifiNetGen, gUtterTls.isWarmHealthy());
  if (usedWarm) {
    ++gPreHits;
    timing.preconnect = 1;
    timing.tls1 = preWaitMs;
  } else {
    if (hadWarm) ++gPreStale;
    ++gPreFresh;
    configureTlsVerify(gUtterTls);
    // fw 56: 6 s (was 8). Healthy handshakes are 0.7-0.85 s; the slowest
    // success seen at -88 dBm was 3.1 s.
    gUtterTls.setHandshakeTimeout(6);
    gUtterTls.setConnectionTimeout(2000);
    gUtterTls.setTimeout(400);
    gUtterTls.stop();
    delay(5);
    if (gCancelUtter) {
      utterTeardown();
      return UtterStatus::Canceled;
    }
    auto connectTimed = [&](int &elapsed) {
      const uint32_t at = millis();
      const bool connected = gUtterTls.connectCancelable(host.c_str(), 443, gCancelUtter);
      elapsed = millis() - at;
      return connected;
    };
    if (!connectTimed(timing.tls1)) {
      // Fresh DHCP after WIFI_OFF can lose the first handshake. One
      // immediate retry — do not wait for Wi-Fi again (fw 32 added 4 s
      // and stacked with the 12+8 s ready wait toward ~40 s). fw 56: only
      // after a quick failure; a handshake that timed out on a weak link
      // would just time out again, so go straight to the retry face.
      gUtterTls.stop();
      if (gCancelUtter || timing.tls1 >= (int)kTlsQuickFailMs) {
        utterTeardown();
        return gCancelUtter ? UtterStatus::Canceled : UtterStatus::Fail;
      }
      Serial.println("utter tls retry");
      if (gCancelUtter || !connectTimed(timing.tls2)) {
        utterTeardown();
        return gCancelUtter ? UtterStatus::Canceled : UtterStatus::Fail;
      }
    }
  }
  gUtterTls.setIoTimeout(400);
  if (gCancelUtter) {
    utterTeardown();
    return UtterStatus::Canceled;
  }
  gTurnStages.rssi = WiFi.RSSI();

  String req;
  req.reserve(360 + gToken.length());
  req += "POST /v1/utter HTTP/1.1\r\nHost: ";
  req += host;
  req += "\r\nAuthorization: Bearer ";
  req += gToken;
  req += "\r\nContent-Type: audio/wav\r\nX-Thread: ";
  req += newThread ? "new" : "continue";
  req += "\r\nX-Pebble-Stream: 1";
  req += "\r\nX-Pebble-Firmware: ";
  req += String(FW_VERSION);
  if (gMute) req += "\r\nX-Pebble-Mute: 1";
  req += "\r\nContent-Length: ";
  req += String(len);
  req += "\r\nConnection: close\r\n\r\n";
  timing.stage = "upload";
  stageAt = millis();
  const bool uploaded = utterWriteStr(req) && utterWrite(wav, len);
  timing.upload = millis() - stageAt;
  if (!uploaded) {
    utterTeardown();
    return gCancelUtter ? UtterStatus::Canceled : UtterStatus::Fail;
  }

  String hdrs;
  hdrs.reserve(512);
  unsigned long t0 = millis();
  bool gotHdr = false;
  timing.stage = "headers";
  while (millis() - t0 < 60000) {
    if (gCancelUtter) {
      utterTeardown();
      return UtterStatus::Canceled;
    }
    while (gUtterTls.available()) {
      hdrs += (char)gUtterTls.read();
      if (hdrs.length() > 4096) {
        utterTeardown();
        return UtterStatus::Fail;
      }
      if (hdrs.indexOf("\r\n\r\n") >= 0 || hdrs.indexOf("\n\n") >= 0) {
        gotHdr = true;
        break;
      }
    }
    if (gotHdr) break;
    if (!gUtterTls.connected() && !gUtterTls.available()) break;
    delay(5);
  }
  if (!gotHdr) {
    timing.headers = millis() - t0;
    utterTeardown();
    return gCancelUtter ? UtterStatus::Canceled : UtterStatus::Fail;
  }

  String unusedHead, leftover;
  timing.headers = millis() - t0;
  if (!headerBodySplit(hdrs, &unusedHead, &leftover)) {
    utterTeardown();
    return UtterStatus::Fail;
  }

  int code = 0;
  if (hdrs.startsWith("HTTP/")) {
    const int sp = hdrs.indexOf(' ');
    if (sp > 0) code = hdrs.substring(sp + 1).toInt();
  }
  timing.http = code;
  if (code != 200) {
    timing.stage = "http";
    Serial.printf("utter HTTP %d\n", code);
    utterTeardown();
    if (gCancelUtter) return UtterStatus::Canceled;
    // Convex v.bytes() / oversized wrap — do not look like a generic net fail.
    if (code == 413 || code == 502) return UtterStatus::TooLong;
    // fw 53: parent pause / quiet hours — not a network failure. Convex sends
    // X-Pebble-Refused: paused|quiet on 423 (older servers: treat as paused).
    if (code == 423) {
      String lower = hdrs;
      lower.toLowerCase();
      return lower.indexOf("x-pebble-refused: quiet") >= 0 ? UtterStatus::QuietHours
                                                           : UtterStatus::Paused;
    }
    return UtterStatus::Fail;
  }

  String replyHdr, lenStr, ctype, te, streamHdr;
  // Parse fields from the raw hdrs (includes the blank-line CR so the
  // last header still has a terminator). leftover is the body prefix.
  headerLine(hdrs, "x-reply:", &replyHdr);
  headerLine(hdrs, "content-length:", &lenStr);
  headerLine(hdrs, "content-type:", &ctype);
  headerLine(hdrs, "transfer-encoding:", &te);
  headerLine(hdrs, "x-pebble-stream:", &streamHdr);
  ctype.toLowerCase();
  te.toLowerCase();
  const bool stream = ctype.indexOf("application/x-pebble-utter-v1") >= 0 ||
                      streamHdr == "1";

  UtterBody body;
  body.push = leftover;
  if (te.indexOf("chunked") >= 0) {
    body.kind = BodyKind::Chunked;
    body.chunkNeedSize = true;
    body.left = 0;
  } else if (lenStr.length() && lenStr.toInt() > 0) {
    body.kind = BodyKind::Length;
    body.left = lenStr.toInt();
  } else {
    body.kind = BodyKind::Close;
  }

  UtterStatus st;
  timing.stage = "body";
  if (stream) {
    Serial.println("utter stream");
    gReplyAudible = gMute;
    gHoldStreamDisplay = !gMute;
    if (gHoldStreamDisplay) gOrb = OrbMode::Talking;
    const uint32_t talkIdBefore = gTalkNextId;
    st = readUtterStream(&body);
    if (gHoldStreamDisplay) {
      stopOrb();
      const bool seen = gTalkNextId != talkIdBefore && gTalkingSeenId.load() == gTalkNextId;
      Serial.printf("talk frames %lu patch_max_us %lu text %lu lines %d laid %d top %d clear %d blit %d off %d\n",
          (unsigned long)(seen ? gTalkingFrames.load() : 0),
          (unsigned long)(seen ? gTalkingMaxUs.load() : 0),
          (unsigned long)gTalkTextLen, gTalkLinesDone, gTalkLaidN, gTalkLaidTop, gTalkClearRow,
          gTalkBlitRow, gTalkingDisabled ? 1 : 0);
      // #142: which Talking face ran, and why the ribbon stopped if it did.
      const bool ribbonSeen = seen || gTalkRibbonId == gTalkNextId;
      Serial.printf("talk ribbon frames %lu max_us %lu holds %lu end %s\n",
          (unsigned long)(ribbonSeen ? gTalkRibbonFrames : 0),
          (unsigned long)(ribbonSeen ? gTalkRibbonMaxUs : 0),
          (unsigned long)(ribbonSeen ? gTalkRibbonHolds : 0),
          ribbonSeen ? (gTalkRibbonEnd ? gTalkRibbonEnd : (gTalkRibbonOn ? "ribbon" : "text")) : "none");
    }
    gReplyLevel.store(0);
    gHoldStreamDisplay = false;
    gReplyAudible = true;
  } else {
    Serial.println("utter wav");
    st = readLegacyWav(&body, replyHdr);
  }
  utterTeardown();
  // After first successful I2S (gRttHaveMs) and stream/WAV read —
  // never before. pollLatencyReport fires from loop so karaoke /
  // last-reply paint are not behind this TLS. rtt off / absent /
  // mute / cancel / no I2S → no POST.
  gTurnStages.wifi = timing.wifi;
  gTurnStages.tls = timing.tls1 < 0 ? -1 : timing.tls1 + (timing.tls2 > 0 ? timing.tls2 : 0);
  gTurnStages.upload = timing.upload;
  gTurnStages.headers = timing.headers;
  if (!gCancelUtter) queueLatencyReport();
  timing.stage = gCancelUtter ? "canceled" : (st == UtterStatus::Ok ? "ok" : "body-error");
  if (gCancelUtter && st != UtterStatus::Ok) return UtterStatus::Canceled;
  return st;
}

void playWav(const uint8_t *data, size_t len) {
  size_t offset = 0;
  if (len > 44 && memcmp(data, "RIFF", 4) == 0) offset = 44;
  playPcm(data + offset, len - offset);
}

void setup() {
  Serial.begin(115200);
  const esp_partition_t *running = esp_ota_get_running_partition();
  Serial.printf("fw %d %s\n", FW_VERSION, running ? running->label : "?");
  pinMode(BOOT_PIN, INPUT_PULLUP);
  pcm = (int16_t *)ps_malloc(MAX_SAMPLES * sizeof(int16_t));
  if (!pcm) {
    Serial.println("PSRAM alloc failed");
    return;
  }

  loadConfig();
  installWifiDiagnostics();
  if (!gfx->begin()) Serial.println("display begin failed");
  gfx->setRotation(gRot);
  applyBright();
  gfx->fillScreen(RGB565_BLACK);
  present();
  if (rotIsAuto()) Serial.printf("rot auto %d\n", gRot);
  else Serial.printf("rot %d\n", gRot);
  Serial.printf("brt %d vol %d idle %u mute %d\n", (int)gBrt, (int)gVol,
                (unsigned)gIdleSec, gMute ? 1 : 0);
  if (!configured()) {
    waitForUsbProvision();
  }

  // Paint once before task creation so allocation failure still leaves a useful
  // static startup screen. Network/setup never waits for animation completion.
  drawStartupFrame(0);
  startOrb(OrbMode::Startup);
  if (!connectWifi()) {
    // A saved network can be absent (e.g. home while travelling). This is
    // not missing provisioning: finish hardware setup so fallback, settings
    // and cold sleep remain available instead of trapping on the USB face.
    Serial.println("wifi boot offline; saved networks retained");
  }

  if (!initAudio()) {
    stopOrb();
    show(Face::Error, "mic?");
    return;
  }
  gTouchOk = initTouch();
  gBat = readBattery();
  applyBatFlags(gBat);
  gBatMs = millis();
  if (wifiHasIp()) runOta(false);
  else beginMruJoin(); // One bounded awake pass; hold/wake can retry later.
  // Keep the existing worker/phase: readiness starts a visual handoff only.
  // loop() can immediately handle BOOT; capture never waits for the effect.
  noteIdleActivity();
  startOrb(OrbMode::Idle);
}

void loop() {
  if (pollProvisionLine()) {
    delay(200);
    ESP.restart();
  }
  const PwrAct pwr = pollPwrEvent();
  if (pwr != PwrAct::None) handlePwrAct(pwr);
  if (gLastPcm && gLastPcmMs && (millis() - gLastPcmMs) > kPcmIdleMs) {
    freeLastPcm();
    if (!gAsleep && gScreen == Screen::Reply) paintSpeech(false, true);
  }
  if (gAsleep) {
    runAsleepWait();
    return;
  }
  pollAwakeBattery();
  if (gAsleep) {
    runAsleepWait();
    return;
  }
  pollLatencyReport();
  if (gAsleep) {
    runAsleepWait();
    return;
  }
  pollIdleSleep();
  if (gAsleep) {
    runAsleepWait();
    return;
  }
  pollCpuIdle();
  if (gScreen == Screen::Settings) {
    pollSettingsTouch();
  } else if (gScreen == Screen::Reply) {
    pollReplyTouch();
  }
  pollAutoRot();
  pollPhoneRadio();
  pollTlsPreconnect();
  if (gWifiAddOpen) {
    pollWifiAdd();
    // BOOT never talks from here: voice must not run beside Bluetooth.
    if (gWifiAddOpen && digitalRead(BOOT_PIN) == LOW) {
      stopWifiAdd(true);
      showSettings();
      waitBootReleased();
      discardPwrEvents();
      return;
    }
  }
  if (digitalRead(BOOT_PIN) != LOW) {
    advanceWifiJoin();
    if (gScreen == Screen::Settings && gSetPane == SetPane::Device &&
        !gTurnLive && !gAudioPlaying && !gReplaying &&
        wifiSettingsStatus() != gWifiPaintedStatus) paintSettingsMain(false);
  }
  // #95: BOOT that stopped Replay is not tap-from-Reply → idle and
  // not PTT. Stay on last reply; wait for release.
  if (gReplayBootStop) {
    gReplayBootStop = false;
    waitBootReleased();
    discardPwrEvents();
    if (gLastReply.length() || gSpeechBody.length()) showLastReply();
    else goIdle();
    return;
  }
  if (digitalRead(BOOT_PIN) != LOW) {
    if (gScreen == Screen::Idle && gOrb != OrbMode::Idle) {
      startOrb(OrbMode::Idle);
    }
    delay(10);
    return;
  }
  cpuFull();  // #144: before the tap/hold decision and any capture

  // Tap vs hold: from the last reply, tap parks on idle; from idle, tap
  // brings that reply back so they can keep the same thread. Hold talks.
  // Settings is an overlay — BOOT uses the face underneath.
  // During Thinking, BOOT is cancel (see startCancelWatch) — not this path.
  // BOOT+PWR chord (PEK down while GPIO0 is low) opens settings and must
  // not become a tap-toggle or hold-to-talk.
  noteIdleActivity();
  phoneRadioHold();
  armChordIfPwrHeld();
  const uint32_t t0 = millis();
  while (digitalRead(BOOT_PIN) == LOW && millis() - t0 < TAP_MS) {
    const PwrAct chord = pollPwrEvent();
    if (chord != PwrAct::None) {
      handlePwrAct(chord);
      return;
    }
    delay(10);
  }
  if (gChordArmed) {
    const uint32_t c0 = millis();
    while (gChordArmed && millis() - c0 < 2000) {
      const PwrAct chord = pollPwrEvent();
      if (chord != PwrAct::None) {
        handlePwrAct(chord);
        return;
      }
      delay(10);
    }
    gChordArmed = false;
    waitBootReleased();
    return;
  }
  if (digitalRead(BOOT_PIN) != LOW) {
    if (baseScreen() == Screen::Reply) {
      goIdle();
    } else if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }

  const bool newThread = (baseScreen() == Screen::Idle);
  discardPwrEvents();
  if (gBatCrit) {
    Serial.println("bat crit refuse talk");
    drawLowFace();
    delay(800);
    waitBootReleased();
    discardPwrEvents();
    gCritGraceUntil = millis() + kCritGraceMs;
    if (gLastReply.length()) showLastReply();
    else goIdle();
    return;
  }
  startOrb(OrbMode::Listening);
  kickWifiJoin();
  // #104: hide the 0.7-0.85 s TLS handshake inside the child's question.
  maybeStartHoldPreconnect();
  size_t samples = 0;
  uint8_t chunk[1024];
  pebble_mic::Stats mic;  // #143: peak + clipped samples, one compare each
  while (digitalRead(BOOT_PIN) == LOW && samples < MAX_SAMPLES) {
    if (!gPreBusy.load() && gPrePolicy.state == pebble_tls::PreconnectPolicy::State::Empty) {
      maybeStartHoldPreconnect();
    }
    size_t n = i2s.readBytes((char *)chunk, sizeof(chunk));
    size_t add = n / 2;
    if (samples + add > MAX_SAMPLES) add = MAX_SAMPLES - samples;
    memcpy(pcm + samples, chunk, add * 2);
    // fw 59: the ribbon follows the voice. One sum of squares per ~32 ms
    // chunk, published as a single atomic; recording never waits on drawing.
    if (add) {
      mic.add(pcm + samples, add);
      int64_t sq = 0;
      for (size_t i = 0; i < add; i++) { const int32_t v = pcm[samples + i]; sq += v * v; }
      const float rms = sqrtf((float)sq / (float)add) / 32768.0f;
      gMicLevel.store((uint16_t)(pebble_ribbon::levelFromRms(rms) * 1000));
    }
    samples += add;
  }
  gMicLevel.store(0);
  gLastMicStats = mic;
  gLastMicValid = mic.samples > 0;
  Serial.printf("rec peak %d clip %lu of %lu gain %d.%d\n", mic.peak,
                (unsigned long)mic.clipped, (unsigned long)mic.samples,
                pebble_mic::kGainTenthsDb[gMicGain] / 10, pebble_mic::kGainTenthsDb[gMicGain] % 10);
  // fw 35: rtt / tFirstAudioMs is release → first I2S, not
  // button-down. Start when capture ends (BOOT up or max).
  const bool talkReleased = samples < MAX_SAMPLES || digitalRead(BOOT_PIN) != LOW;
  startRttClock();
  if (samples < SAMPLE_RATE / 4) {
    if (!gIdlePreconnect) dropTlsPreconnect();
    clearRttClock();
    discardPwrEvents();
    if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }

  if (!startCancelWatch(talkReleased)) {
    if (!gIdlePreconnect) dropTlsPreconnect();
    clearRttClock();
    restoreAfterCancel();
    return;
  }
  startOrb(OrbMode::Thinking);
  // fw 56: upload IMA ADPCM (4x smaller; Convex decodes back to PCM16)
  // so a weak link spends a quarter of the time on the air. Plain PCM
  // WAV if that buffer cannot be allocated.
  uint32_t dataBytes = samples * 2;
  size_t wavLen = pebble_adpcm::encodedWavBytes(samples);
  uint8_t *wav = (uint8_t *)ps_malloc(wavLen);
  if (wav) {
    pebble_adpcm::encodeWav((const int16_t *)pcm, samples, SAMPLE_RATE, wav);
  } else {
    wavLen = 44 + dataBytes;
    wav = (uint8_t *)ps_malloc(wavLen);
    if (wav) {
      writeWavHeader(wav, dataBytes);
      memcpy(wav + 44, pcm, dataBytes);
    }
  }
  if (!wav) {
    stopCancelWatch();
    stopOrb();
    show(Face::Error, "mem");
    gScreen = Screen::Idle;
    discardPwrEvents();
    return;
  }
  const uint32_t sendStart = millis();
  UtterStatus utter = sendWithAutoRetry(wav, wavLen, newThread, sendStart);
  stopCancelWatch();
  // fw 55: a network failure keeps the recording and offers "tap to try
  // again" (resends the same question — the kid does not repeat it).
  while (utter == UtterStatus::Fail && !gCancelUtter) {
    stopOrb();
    if (!offerRetry()) break;  // BOOT, timeout or sleep → leave
    if (!startCancelWatch(true)) break;
    clearRttClock();
    startRttClock();
    startOrb(OrbMode::Thinking);
    utter = sendWithAutoRetry(wav, wavLen, newThread, millis());
    stopCancelWatch();
  }
  free(wav);
  wav = nullptr;
  if (utter == UtterStatus::Canceled || gCancelUtter) {
    Serial.println("utter canceled");
    restoreAfterCancel();
    return;
  }
  stopOrb();
  // BOOT stopped the reply mid-speech: that press must not become a tap or a
  // new recording once the face is back.
  const bool bootStopped = gBootStoppedReply.exchange(false);
  if (bootStopped) Serial.println("reply stopped by boot, kept");
  if (utter == UtterStatus::Paused || utter == UtterStatus::QuietHours) {
    // fw 53: calm navy face, not the red net? error — a parent paused it.
    show(Face::Idle, utter == UtterStatus::Paused ? "paused" : "quiet time");
    delay(1600);
    discardPwrEvents();
    if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }
  if (utter == UtterStatus::Fail) {
    // Left the retry screen (BOOT / timeout). Restore without the 1.2 s
    // flash; a held BOOT goes straight to a new recording in loop().
    discardPwrEvents();
    if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }
  if (utter != UtterStatus::Ok) {
    // StreamError: S2S died after AUDIO (or fallback died). Partial karaoke
    // is not gLastReply — show a brief face, then the previous last reply.
    show(Face::Error, utter == UtterStatus::StreamError ? "sorry" : "long?");
    delay(1200);
    if (bootStopped) waitBootReleased();
    discardPwrEvents();
    if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }
  gSpeechBody = "";
  gGlassRippleReq.store(true);
  showLastReply();
  if (bootStopped) waitBootReleased();
  discardPwrEvents();
  saveLastReply();
}
