#include <Arduino.h>
#include <math.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include "Arduino_GFX_Library.h"
#include "pin_config.h"
#include "es7210.h"
#include "es8311.h"
#include "audio_hal.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

static const int SAMPLE_RATE = 16000;
static const int MAX_SECONDS = 12;
static const size_t MAX_SAMPLES = SAMPLE_RATE * MAX_SECONDS;

Arduino_DataBus *bus = new Arduino_ESP32QSPI(
    LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_CO5300 *gfx = new Arduino_CO5300(
    bus, LCD_RESET, 0, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);

I2SClass i2s;
Preferences prefs;
int16_t *pcm = nullptr;

String gToken, gSite;

static const int MAX_WIFI = 16;
struct WifiNet {
  String ssid;
  String pass;
};
static WifiNet gWifi[MAX_WIFI];
static int gWifiN = 0;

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

// Large even beads — AMOLED likes a few big pixels, not a 3D globe.
static void beadRing(int16_t cx, int16_t cy, int16_t r, int n, int16_t s,
                     uint16_t color) {
  r &= ~1;
  s &= ~1;
  if (s < 4) s = 4;
  if (n < 3) n = 3;
  for (int i = 0; i < n; i++) {
    const float a = i * 6.283185f / n;
    const int16_t x = (int16_t)(cx + r * cosf(a)) & ~1;
    const int16_t y = (int16_t)(cy + r * sinf(a)) & ~1;
    fillEven(x - s / 2, y - s / 2, s, s, color);
  }
}

enum class OrbMode : uint8_t { Off, Idle, Listening, Thinking };

static void drawIdleFrame(uint32_t ms) {
  const float t = ms * 0.001f;
  const float breathe = 0.5f + 0.5f * sinf(t * 1.15f);
  gfx->fillScreen(gfx->color565(0, 8, 28));
  gfx->setBrightness((uint8_t)(90 + breathe * 70));
  const int16_t r = (int16_t)(118 + breathe * 28) & ~1;
  beadRing(232, 232, r, 16, 18, gfx->color565(80, 160, 255));
  fillEven(232 - 10, 232 - 10, 20, 20, gfx->color565(180, 220, 255));
}

static void drawListeningFrame(uint32_t ms) {
  gfx->fillScreen(RGB565_BLACK);
  gfx->setBrightness(200);
  const float t = ms * 0.001f;
  for (int k = 0; k < 3; k++) {
    const int16_t r = (int16_t)fmodf(t * 110.0f + k * 58.0f, 190.0f) & ~1;
    const uint8_t v = (uint8_t)(220 - k * 50);
    beadRing(232, 232, r < 20 ? 20 : r, 18, 12, gfx->color565(40, v, 255));
  }
  fillEven(232 - 12, 232 - 12, 24, 24, gfx->color565(255, 255, 255));
}

static void drawThinkingFrame(uint32_t ms) {
  gfx->fillScreen(gfx->color565(18, 10, 0));
  gfx->setBrightness(190);
  const float t = ms * 0.001f;
  const float spin = t * 1.7f;
  for (int i = 0; i < 3; i++) {
    const float a = spin + i * 2.0944f;
    const int16_t x = (int16_t)(232 + 96 * cosf(a)) & ~1;
    const int16_t y = (int16_t)(232 + 96 * sinf(a)) & ~1;
    fillEven(x - 16, y - 16, 32, 32, gfx->color565(255, 170, 40));
  }
  fillEven(232 - 8, 232 - 8, 16, 16, gfx->color565(255, 220, 120));
}

static volatile OrbMode gOrb = OrbMode::Off;
static TaskHandle_t gOrbTask = nullptr;

static void orbTask(void *) {
  const uint32_t t0 = millis();
  while (gOrb != OrbMode::Off) {
    const uint32_t dt = millis() - t0;
    if (gOrb == OrbMode::Listening) {
      drawListeningFrame(dt);
    } else if (gOrb == OrbMode::Thinking) {
      drawThinkingFrame(dt);
    } else {
      drawIdleFrame(dt);
    }
    vTaskDelay(pdMS_TO_TICKS(40));
  }
  gOrbTask = nullptr;
  vTaskDelete(nullptr);
}

static void startOrb(OrbMode mode) {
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
  gfx->setBrightness(180);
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

static void showSpeech(const String &eyebrow, const String &body) {
  stopOrb();
  gfx->setBrightness(200);
  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextSize(2);
  gfx->setTextWrap(false);

  const int16_t left = 78;
  const int16_t maxW = 310;
  const int16_t lineH = 20;
  const int16_t maxLines = 12;
  String lines[12];
  int n = 0;
  if (eyebrow.length()) {
    lines[n++] = eyebrow;
  }
  String word, line;
  for (unsigned i = 0; i <= body.length(); i++) {
    const char ch = i < body.length() ? body[i] : ' ';
    if (ch == ' ' || ch == '\n' || i == body.length()) {
      String trial = line.length() ? line + " " + word : word;
      int16_t x1, y1;
      uint16_t tw, th;
      gfx->getTextBounds(trial.c_str(), 0, 0, &x1, &y1, &tw, &th);
      if (tw > maxW && line.length()) {
        if (n < maxLines) lines[n++] = line;
        line = word;
      } else {
        line = trial;
      }
      word = "";
      if (ch == '\n' && line.length() && n < maxLines) {
        lines[n++] = line;
        line = "";
      }
    } else {
      word += ch;
    }
  }
  if (line.length() && n < maxLines) lines[n++] = line;

  const int16_t totalH = n * lineH;
  int16_t y = ((LCD_HEIGHT - totalH) / 2) & ~1;
  for (int i = 0; i < n; i++) {
    int16_t x1, y1;
    uint16_t tw, th;
    gfx->setTextColor(i == 0 && eyebrow.length() ? gfx->color565(120, 180, 255)
                                                 : RGB565_WHITE);
    gfx->getTextBounds(lines[i].c_str(), 0, 0, &x1, &y1, &tw, &th);
    int16_t x = ((LCD_WIDTH - (int16_t)tw) / 2) & ~1;
    if (x < left) x = left;
    gfx->setCursor(x, y);
    gfx->print(lines[i]);
    y += lineH;
  }
}

static String gLastUser;
static String gLastReply;

enum class Screen : uint8_t { Idle, Reply };
static Screen gScreen = Screen::Idle;
static const uint32_t TAP_MS = 280;

static void showLastReply() {
  if (!gLastReply.length()) {
    gScreen = Screen::Idle;
    startOrb(OrbMode::Idle);
    return;
  }
  showSpeech("", gLastReply);
  gScreen = Screen::Reply;
}

static void goIdle() {
  gScreen = Screen::Idle;
  startOrb(OrbMode::Idle);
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
  if (!looksReal(ssid)) return false;
  int found = -1;
  for (int i = 0; i < gWifiN; i++) {
    if (gWifi[i].ssid == ssid) {
      found = i;
      break;
    }
  }
  WifiNet net{ssid, pass};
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

void loadConfig() {
  prefs.begin("pebble", false);
  gToken = prefs.getString("token", "");
  gSite = prefs.getString("site", "");
  gWifiN = prefs.getUChar("nWifi", 0);
  if (gWifiN > MAX_WIFI) gWifiN = MAX_WIFI;
  for (int i = 0; i < gWifiN; i++) {
    gWifi[i].ssid = prefs.getString(wifiKey("ws", i).c_str(), "");
    gWifi[i].pass = prefs.getString(wifiKey("wp", i).c_str(), "");
  }
  int kept = 0;
  for (int i = 0; i < gWifiN; i++) {
    if (looksReal(gWifi[i].ssid)) gWifi[kept++] = gWifi[i];
  }
  gWifiN = kept;

  // One-time migrate from the old single ssid/pass keys.
  const String oldSsid = prefs.getString("ssid", "");
  const String oldPass = prefs.getString("pass", "");
  if (looksReal(oldSsid)) {
    upsertWifi(oldSsid, oldPass);
    prefs.remove("ssid");
    prefs.remove("pass");
  }

  if (gWifiN == 0 && looksReal(String(WIFI_SSID))) {
    upsertWifi(WIFI_SSID, WIFI_PASSWORD);
  }
  if (!looksReal(gToken)) gToken = DEVICE_TOKEN;
  if (!looksReal(gSite)) gSite = CONVEX_SITE_URL;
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

// USB lines (never echo passwords):
//   P<TAB>ssid<TAB>password<TAB>token[TAB>site]  — upsert wifi + identity
//   W<TAB>ssid<TAB>password                      — upsert wifi only
//   WDEL<TAB>ssid                                — drop one network
bool pollProvisionLine() {
  if (!Serial.available()) return false;
  String line = Serial.readStringUntil('\n');
  line.trim();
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

static void showTrying(const String &ssid) {
  char buf[12];
  int n = ssid.length();
  if (n > 10) n = 10;
  memcpy(buf, ssid.c_str(), n);
  buf[n] = 0;
  show(Face::Idle, buf);
}

static bool connectWifi() {
  show(Face::Idle, "wifi");
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  const int nscan = WiFi.scanNetworks(false, true);
  bool tried = false;
  for (int i = 0; i < gWifiN; i++) {
    if (nscan > 0 && !ssidInScan(gWifi[i].ssid, nscan)) continue;
    tried = true;
    showTrying(gWifi[i].ssid);
    if (tryJoin(gWifi[i].ssid, gWifi[i].pass, 10000)) {
      if (i > 0) upsertWifi(gWifi[i].ssid, gWifi[i].pass);
      WiFi.scanDelete();
      return true;
    }
  }
  if (!tried && gWifiN > 0) {
    showTrying(gWifi[0].ssid);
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
  pinMode(PA, OUTPUT);
  digitalWrite(PA, HIGH);

  i2s.setPins(PIN_ES7210_BCLK, PIN_ES7210_LRCK, PIN_ES8311_DOUT, PIN_ES7210_DIN,
              PIN_ES7210_MCLK);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT,
                 I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
    Serial.println("I2S begin failed");
    return false;
  }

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
                      GAIN_37_5DB);
  es7210_adc_ctrl_state(cfg.codec_mode, AUDIO_HAL_CTRL_START);

  es8311_handle_t es = es8311_create(0, ES8311_ADDRRES_0);
  if (!es) {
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
  es8311_init(es, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16);
  es8311_voice_volume_set(es, 80, nullptr);
  return true;
}

bool postUtterance(const uint8_t *wav, size_t len, uint8_t **out, size_t *outLen) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  String url = gSite + "/v1/utter";
  if (!http.begin(client, url)) return false;
  const char *keys[] = {"X-Reply", "X-Transcript"};
  http.collectHeaders(keys, 2);
  http.addHeader("Authorization", String("Bearer ") + gToken);
  http.addHeader("Content-Type", "audio/wav");
  http.setTimeout(60000);
  int code = http.POST(const_cast<uint8_t *>(wav), len);
  if (code != 200) {
    Serial.printf("utter HTTP %d %s\n", code, http.getString().c_str());
    http.end();
    return false;
  }
  gLastReply = urlDecode(http.header("X-Reply"));
  gLastUser = urlDecode(http.header("X-Transcript"));
  WiFiClient *stream = http.getStreamPtr();
  int size = http.getSize();
  if (size <= 0) size = 64 * 1024;
  *out = (uint8_t *)ps_malloc(size);
  if (!*out) {
    http.end();
    return false;
  }
  size_t got = 0;
  unsigned long start = millis();
  while (http.connected() && got < (size_t)size && millis() - start < 30000) {
    size_t avail = stream->available();
    if (!avail) {
      delay(5);
      continue;
    }
    got += stream->readBytes(*out + got, avail);
  }
  *outLen = got;
  http.end();
  return got > 44;
}

void playWav(const uint8_t *data, size_t len) {
  size_t offset = 0;
  if (len > 44 && memcmp(data, "RIFF", 4) == 0) offset = 44;
  i2s.write(data + offset, len - offset);
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  pcm = (int16_t *)ps_malloc(MAX_SAMPLES * sizeof(int16_t));
  if (!pcm) {
    Serial.println("PSRAM alloc failed");
    return;
  }

  if (!gfx->begin()) Serial.println("display begin failed");
  gfx->fillScreen(RGB565_BLACK);
  gfx->setBrightness(160);

  loadConfig();
  if (!configured()) {
    waitForUsbProvision();
  }

  if (!connectWifi()) {
    show(Face::Error, "wifi?");
    waitForUsbProvision();
  }

  if (!initAudio()) {
    show(Face::Error, "mic?");
    return;
  }
  startOrb(OrbMode::Idle);
}

void loop() {
  if (pollProvisionLine()) {
    delay(200);
    ESP.restart();
  }
  if (digitalRead(BOOT_PIN) != LOW) {
    if (gScreen == Screen::Idle && gOrb != OrbMode::Idle) {
      startOrb(OrbMode::Idle);
    }
    delay(10);
    return;
  }

  // Tap vs hold: from the last reply, tap parks on idle; from idle, tap
  // brings that reply back so they can keep the same thread. Hold talks.
  const uint32_t t0 = millis();
  while (digitalRead(BOOT_PIN) == LOW && millis() - t0 < TAP_MS) {
    delay(10);
  }
  if (digitalRead(BOOT_PIN) != LOW) {
    if (gScreen == Screen::Reply) {
      goIdle();
    } else if (gLastReply.length()) {
      showLastReply();
    }
    return;
  }

  startOrb(OrbMode::Listening);
  size_t samples = 0;
  uint8_t chunk[1024];
  while (digitalRead(BOOT_PIN) == LOW && samples < MAX_SAMPLES) {
    size_t n = i2s.readBytes((char *)chunk, sizeof(chunk));
    size_t add = n / 2;
    if (samples + add > MAX_SAMPLES) add = MAX_SAMPLES - samples;
    memcpy(pcm + samples, chunk, add * 2);
    samples += add;
  }
  if (samples < SAMPLE_RATE / 4) {
    if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }

  startOrb(OrbMode::Thinking);
  uint32_t dataBytes = samples * 2;
  uint8_t *wav = (uint8_t *)ps_malloc(44 + dataBytes);
  if (!wav) {
    stopOrb();
    show(Face::Error, "mem");
    gScreen = Screen::Idle;
    return;
  }
  writeWavHeader(wav, dataBytes);
  memcpy(wav + 44, pcm, dataBytes);

  uint8_t *reply = nullptr;
  size_t replyLen = 0;
  bool ok = postUtterance(wav, 44 + dataBytes, &reply, &replyLen);
  free(wav);
  stopOrb();
  if (!ok || !reply) {
    show(Face::Error, "net?");
    delay(1200);
    if (gLastReply.length()) {
      showLastReply();
    } else {
      goIdle();
    }
    return;
  }
  if (gLastUser.length() && gLastUser != "I didn't catch that.") {
    showSpeech("you", gLastUser);
    delay(900);
  }
  showLastReply();
  playWav(reply, replyLen);
  free(reply);
}
