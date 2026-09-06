# Agent notes — grok-pebble

Read this before flashing, provisioning, or changing Convex/auth. Product overview is in `README.md`.

Repo: `~/dev/grok-pebble` (not `~/Projects`). GitHub: `jamesalmeida/grok-pebble`.

## Keep this file up to date

**Always** update **this file** in the same change as pebble firmware and/or the parent app (Next.js, Convex, HTTP). Do not ship a behavior change and leave this document stale.

That includes: new serial/HTTP commands, NVS keys, screens/faces, OTA/`FW_VERSION`, partition/flash steps, Convex routes/tables/env, parent UI that agents must not break, and any hardware/flash/API gotcha you just learned (exact commands, ports, addresses).

1. Write it here first.
2. Put anything a human would need in **`README.md`**.
3. Commit and **push `main`** with the code (and when an issue is done). Do not leave completed work only in the session.

Before compaction or handoff: refresh the **Handoff** snapshot (on-device `FW_VERSION`, `rot`, what’s closed/open). Do that **before** compacting. Do not rely on session memory or chat transcripts.

## Local secrets (fresh clone)

A clone does **not** include `web/.env.local` or `pebble/secrets.h` (both gitignored). Copy from the templates and fill from Convex env / another trusted machine — see README **After cloning / new machine**. Without them: `publish-firmware.py` dies (missing `FIRMWARE_PUBLISH_SECRET`), and a firmware build falls through to `secrets.example.h` (pink `usb`, placeholder Wi-Fi). Never print or commit the real values. On a machine that already has those files, do not ask the human to paste them.

## Handoff (2026-09-06)

Tree is **21** (`-DFW_VERSION=21` in `pebble/platformio.ini`). On-device may still be **20** (or earlier). **#52 standby charge** is in this tree: while asleep (short PWR) **and** `isCharging`, the glass stays dim with a small even-disc + percent (2 s poll; plug/unplug show/hide). Asleep and not charging stays fully off (`displayOff`). Wake / BOOT+PWR / Auto unchanged. **#47 firmware check** is in this tree: settings **fw** row opens a detail pane (current `FW_VERSION` + pill **Check for updates** → `GET /v1/firmware` on Convex). Newer than on-device → Cancel (**no**) / Yes discs; Yes runs the existing OTA path. Up to date → `you're current`. Wi-Fi / HTTP / auth / HMAC failures stay on the pane (`wifi?` / `net?` / `auth?` / `hmac?` / `none` / `bad?`) — they do not close settings. **#46 PWR sleep / BOOT+PWR settings** is in this tree: short PWR is display off + panel suspend (wake = short PWR); **BOOT+PWR** chord opens/closes settings; long-hold PWR stays chip power-off (~4 s). Wake is polled PEK (not ESP deep sleep — AXP_IRQ is not a GPIO). **#45 battery meter** is in this tree: settings shows a `bat` chrome (even-rect icon + percent; `chg` while `isCharging`). AXP2101 fields: `isBatteryConnect`, `getBatteryPercent`, `isCharging`, `isVbusIn`. Read on open and at **2 Hz** while settings is up; only the strip redraws on change. Charge CC is capped at **200 mA**. **#41 Auto rotate** is in this tree: settings rotate row cycles `0 → 90 → 180 → 270 → Auto`; NVS `rot` is 0–3 (fixed) or **4 (Auto)**; live canvas/touch stays `gRot` 0–3. Auto snaps to the nearest quadrant from QMI8658 gravity (I2C `0x6B`, accel-only `ACC_ODR_LOWPOWER_21Hz`, ~15 Hz loop sample, 20° hysteresis past 45° + 300 ms debounce). **#44** retuned `imuToNative` from identity to a 90° CCW remap (`nx=-iy`, `ny=ix`) so gravity → `gRot` matches the aluminum case (fw 16 snapped one quadrant too far clockwise). Last snap is NVS `rotSnap`. Orientation **freezes** during hold-to-talk (`Listening`) and reply playback/karaoke/Replay (`gAudioPlaying` / `gReplaying` / `gTurnLive`). Flat-on-desk (|XY| < 0.35 g) keeps the last snap. `VER` prints `rot auto` or `rot 0|1|2|3` plus `mute`, `bat`, and `sleep 0|1`. Serial `ROT` cycles including Auto; `ROT 4` / `ROT AUTO` selects Auto. **#1 scroll + repeat** still in this tree: swipe up/down on the last-reply face; one bottom **round** Stop/Replay disc (`fillEvenDisc`). **fw 15** circular idle / listen / think orbs. Stream keep is **60 s**. `rot=1` (90° CW) is still the fixed default. Rebuild with real `pebble/secrets.h` (gitignored) — never publish a bin built from `secrets.example.h` or the puck sticks on pink `usb`. Stuck on `usb` → USB `scripts/flash-pebble.py` (cannot OTA from that face).

| Closed | Open (suggested next) |
| --- | --- |
| #3 save feedback, #4 rotate, #6 dup of #11, #10 History threads, #11 Wi-Fi v1, #12 OTA v1, #13 child-name, **#9 PWR tap settings** (rotate row now writes NVS `rot` via AMOLED tap), **#8 BOOT cancel** (flag-only watch; teardown on HTTP task), **#2 parent flags** (in-app badge; Convex only), **fw 10 no you-pause + mute**, **#5 rename friend** (Convex `settings.assistantName`; default Ara; kid tool + parent desk; flag only on blocked names), **#21 Convex stream + mute (PR #23)**, **#21 fw stream client (fw 11)**, **fw 12 karaoke sync** (no idle-socket paint gate; PCM-proportional reveal), **#21 REPLY_DELTA not behind AUDIO mutations**, **#26 parent Devices** (inline rename + collapsed Add pebble; no Kitchen pebble default), **#7 AI memory** (Convex `memories`; `remember` tool; ~2k char budget; parent list/delete only), **#1 Convex/web reply length** (stories allowed; stream soft cap ~60s; full WAV ~30s / 1 MB, truncate not 502), **#1 scroll+repeat** (fw 13; swipe + Stop/Replay + 60 s PSRAM keep), **#1 Stop/Replay chrome** (fw 14; round disc + geometric play/stop, no font glyphs), **fw 15 circular orbs** (idle / listen / think discs via `fillEvenDisc`), **#38 History titles** (optional `threads.title` after History write; timestamp stays), **#1 math symbols** (CRITICAL restatement + `normalizeSpokenMath` on karaoke/History), **#41 Auto rotate** (fw 16; NVS `rot=4` + `rotSnap`; QMI8658 gravity snap), **#44 Auto quadrant** (fw 17; `imuToNative` 90° CCW), **parent desk mobile zoom** (viewport lock + `desk-gutter` + ≥16px inputs), **#45 settings battery** (fw 18; AXP2101 percent + `chg`; 200 mA CC cap), **#46 PWR sleep** (fw 19; short PWR = suspend; BOOT+PWR = settings), **#47 firmware check** (fw 20; settings fw row → `GET /v1/firmware` + Cancel/Yes OTA), **#52 standby charge** (fw 21; asleep + charging → dim disc + percent; unplug → off) | #7 v1.1 parent-add / speech forget. PWR settings follow-ups: Wi-Fi list, brightness. #8 v1.1 cancel API (drop History row) still later. #11 v1.1 web Wi-Fi manager still later. |

Serial (app alive, DTR/RTS off; open may still USB-reset): `VER` (prints `fw` / `rot auto|0-3` / `mute` / `bat` / `sleep`), `OTA` / `OTA FORCE`, `ROT` / `ROT 0-3` / `ROT 4` / `ROT AUTO`, `P`/`W`/`WDEL`. Provision/flash: `/tmp/espvenv/bin/python` (pyserial). Build: `/tmp/piovenv/bin/pio`.

## What we are building

Kid voice pebble: hold **BOOT** to talk, release to send a 16 kHz WAV to Convex, play Grok’s spoken reply. Last reply **stays on screen**. Swipe the glass to read a tall story. One bottom **round** control: **Stop** while it is speaking, **Replay** when idle (local PSRAM, no Convex). Tap BOOT from the reply → idle bead ring. Tap from idle → last reply again (same thread). Hold BOOT from either screen → record the next turn. Any BOOT press during Thinking cancels that in-flight send. Parent web app (Next.js + Convex) for history/settings. iOS later against the same Convex deployment. **Replace** Waveshare ESP-Brookesia; do not add a launcher app.

xAI key is Convex env `XAI_API_KEY` only. Never on the pebble, never in the Next.js bundle, never in git.

## Hardware (ESP32-S3-Touch-AMOLED-1.75C)

Bought as Amazon `B0GGXHXMRW`:
https://www.amazon.com/dp/B0GGXHXMRW

This is the **C** (aluminum case) board, not the open 1.75 or 1.75-B. Listing matches: ESP32-S3R8 @ 240 MHz, 512 KB SRAM / 384 KB ROM / 8 MB PSRAM / 32 MB flash, 1.75″ 466×466 AMOLED, Type-C, QMI8658 IMU, dual mics, AXP2101.

| | |
| --- | --- |
| MCU | ESP32-S3R8, rev v0.2, 8 MB OPI PSRAM, **32 MB** flash (`c8:4019`) |
| USB | Native USB-Serial/JTAG `303a:1001` → usually `/dev/ttyACM0` |
| MAC | `28:84:85:55:1F:20` (USB serial) |
| Display | 466×466 AMOLED, CO5300 QSPI |
| Touch | CST9217 I2C |
| Mics | ES7210; speaker ES8311; PA GPIO 46 |
| PMU | AXP2101; PWR is power, not a safe PTT |
| Case | 55 mm, no SD, no GPIO header |

**Pins (C variant — not the non-C 1.75):** QSPI D0–D3 = 4,5,6,7; CLK 38; CS 12; LCD RST **1**; I2C 15/14; touch INT 11 RST **2**; I2S BCLK 9, LRCK 45, DIN 10, MCLK 16, DOUT 8. See `pebble/include/pin_config.h`.

**BOOT (GPIO0)** = PTT + tap. Arduino-ESP32 already defines `BOOT_PIN`; do not redeclare it. **PWR** = AXP2101 PEK: short tap sleeps / wakes the glass; **BOOT+PWR** together opens settings; long hold (~4 s, chip default) is hardware power-off. Not a GPIO — see **PWR / AXP2101** below.

## USB / serial (this machine)

- Port is `root:uucp`. User `james` is **not** in `uucp`. `pkexec chmod a+rw /dev/ttyACM0` for the session, or `usermod -aG uucp james` and re-login.
- After a USB drop, CDC often reappears as **`/dev/ttyACM1`** (or ACM0 with a new inode). Always `ls /dev/ttyACM*` and pass `--port` to the flasher. A chmod watcher on ACM0 does **not** cover ACM1.
- Cheap chmod watcher (ACM0 only):

  ```bash
  pkexec bash -c 'while sleep 0.15; do [ -e /dev/ttyACM0 ] && chmod a+rw /dev/ttyACM0 2>/dev/null; done'
  ```

- USB-JTAG **stub upload is flaky** (`Serial data stream stopped`). Prefer `--no-stub`. ROM loader **cannot read/write past 16 MB**.
- **Do not** `pio run -t upload`. Default 1 KiB `FLASH_DATA` blocks die after ~4 KiB and leave a **black screen** (bootloader/app half-written).
- Flash with `scripts/flash-pebble.py`: 64-byte USB-JTAG packets, 4 KiB sectors, **in-process**, `scripts/esptool.cfg` timeout **2 s**. A 30 s timeout made old flashes take ~30 min (50 USB drops × 30 s). Do not spawn a new esptool process per sector.

  ```bash
  /tmp/piovenv/bin/pio run -e esp32s3_175c          # build, from pebble/
  /tmp/espvenv/bin/python scripts/flash-pebble.py --port /dev/ttyACM0
  ```

  App-only default (`firmware.bin` @ `0x10000` plus **otadata** `boot_app0.bin` @ `0xe000` so a previous OTA cannot keep booting `ota_1`). Typically ~289 4 KiB sectors, ~1.1 MB app. `--full` also rewrites bootloader/partitions. End of a good flash: `watchdog reset` / `Hard resetting` / `done`.
- **EPROTO lock leak (most common stall):** USB drops with `No more data to read from the serial port`, then `[Errno 71] Protocol error`, then `Could not exclusively lock port … Resource temporarily unavailable`. The **same Python process** cannot reopen ACM. **Kill it**, wait until `ls /dev/ttyACM*` shows a port, chmod, resume at the **failed** address (the last line that did **not** print `Hash of data verified`):

  ```bash
  /tmp/espvenv/bin/python scripts/flash-pebble.py --port /dev/ttyACM0 --from-addr 0x0fa000
  ```

  If write succeeded but verify failed, rewrite that same address. Do not restart from `0x10000` unless you intend to.
- A half-finished app write blacks the screen until `firmware.bin` at `0x10000` is complete. Bootloader can stay. Interrupted flash → black screen + USB crash-loop (ACM appears ~2s, then disconnect). Hold **BOOT** (GPIO0, not PWR) so ROM download mode stays up, then resume.
- Factory dump of this unit did not complete; restore with Waveshare official image in `factory-firmware/official/` (`./scripts/restore-factory.sh /dev/ttyACM0`) — also needs the 64-byte wrapper.
- After flash, CDC may re-enumerate and drop world-writable; chmod again. Confirm `test -w /dev/ttyACM0` (or ACM1) before the next write.

## Firmware

Arduino 3 via **pioarduino**, not stock PlatformIO `espressif32` 6.x (`ESP_I2S.h` needs Arduino 3).

```ini
platform = https://github.com/pioarduino/platform-espressif32/releases/download/stable/platform-espressif32.zip
```

- Env name cannot contain `.` → `[env:esp32s3_175c]`
- `lib_ldf_mode = chain+` and `lib_compat_mode = off`. Still add `-I…/libraries/Network/src` or WiFi fails with `Network.h: No such file or directory`
- PIO board `esp32-s3-devkitc-1` **lies**: it prints 8 MB flash / no PSRAM. Chip is 32 MB + 8 MB PSRAM. Keep `-DBOARD_HAS_PSRAM` and `qio_opi`.
- PIO CLI: `/tmp/piovenv/bin/pio`. Packages in `~/.platformio`.
- Drivers under `pebble/lib/` are copies of Waveshare 1.75C Arduino examples. CST9217 uses PIO `lewisxhe/SensorLib@0.3.3` (same version Waveshare bundles) — `TouchDrvCST92xx`, I2C `0x5A`. QMI8658 is the same library (`SensorQMI8658.hpp`) on that I2C bus at `QMI8658_L_SLAVE_ADDRESS` (`0x6B`). Init after `Wire.begin` + AXP2101, before the codecs: `begin(Wire, addr, IIC_SDA, IIC_SCL)`, `disableGyroscope()`, `configAccelerometer(ACC_RANGE_4G, ACC_ODR_LOWPOWER_21Hz, LPF_MODE_0)`, `enableAccelerometer()`. Do not enable the gyro. Poll `getDataReady` / `getAccelerometer` from the **loop task only** (shared I2C with touch/PMU/audio).
- CO5300 QSPI: every update window x, y, w, h must be **even** or the panel tears/shifts. Do not `fillCircle()` (odd scanlines). `fillScreen` on 466×466 is even; the round glass already clips. Center text on even coordinates.
- **Rotation:** CO5300 MADCTL has MX/MY only (0°/180°/mirrors) — **no 90° hardware**. Faces draw into a PSRAM `Arduino_Canvas` and `flush()` a 466×466 even blit. Live `gRot` is always 0–3 (0/90/180/270° clockwise) for `setRotation` and `nativeToLogical`. NVS `rot` is 0–3 (fixed) or **4 (Auto)**; **default 1 (90° CW)** so BOOT/PWR sit at the top when the reply is upright. Serial `ROT` cycles `0→1→2→3→Auto→0`, `ROT n` sets 0–3, `ROT 4` / `ROT AUTO` selects Auto (still goes idle). **Settings rotate and mute rows are tappable:** CST9217 (I2C 15/14, INT 11, RST 2, SensorLib `TouchDrvCST92xx` @ `0x5A`, same pattern as Waveshare 1.75C Arduino / `setMirrorXY(true,true)`). While `Screen::Settings` is up, the loop polls `getPoint`, maps native coords through the same `gRot` as `Arduino_Canvas::writePixelPreclipped` (logical 466×466), and hit-tests even `fillRect` rows. Tap rotate → cycle preference (0/90/180/270/Auto), persist NVS `rot`, `setRotation(gRot)`, redraw the row (`auto` when Auto), stay in settings. Tap mute → toggle NVS `mute` (bool, default false), redraw `on`/`off`, stay in settings. Tap **fw** → firmware detail pane (#47). Tap back or empty chrome → `hideSettings()`. wifi/bat stay labels. USB-C stays on the rim; only the picture rotates. Reply swipe (#1) uses this `gRot` map.
- **#45 settings battery (fw 18):** under the settings title, not a tappable row. Even-rect body + nub (`fillEven` only) and a percent label; `chg` while `gPmu.isCharging()`. Reads the existing `gPmu` (same I2C as PWR): `isBatteryConnect`, `getBatteryPercent`, `isCharging`, `isVbusIn`. Open + **2 Hz** poll; `present()` the strip only when the snap changes. `--` if no cell; `pmu?` if `begin` failed. `initPmu` enables batt/VBUS ADC and **caps CC at 200 mA** — do not retune rails or charge voltage. `VER` prints `bat`.
- **#46 PWR sleep / BOOT+PWR settings (fw 19):** short PEK is **sleep/wake**, not settings. `enterSleep` stops the orb (core 0) and keeps `gScreen` so wake restores the face. Not charging → black even blit, `setBrightness(0)`, `displayOff()` (CO5300 DISPOFF + SLPIN). **#52:** charging → dim charge chrome instead of `displayOff` (see below). Wake is another short PEK: `displayOn` + restore idle orb / last reply / settings. This is **panel suspend**, not ESP deep/light sleep — AXP_IRQ is not routed, so the loop polls INTSTS (~50 Hz) while `gAsleep`. BOOT tap/hold and touch are ignored until wake. **BOOT+PWR chord** opens settings (toggles closed if already up): arm when `isPekeyNegativeIrq` and GPIO0 is LOW, or when BOOT is already LOW and PEK is held (`gPwrHeld`), or when the short IRQ fires with BOOT still down. During the TAP_MS window a chord must not become idle/reply tap or PTT; wait for BOOT release after opening settings. Sequential BOOT-then-PWR (no overlap) is sleep, not settings. Listen / think still `discardPwrEvents()`. Long-hold PEK remains chip power-off (~4 s) — do not enable `PKEY_LONG_IRQ` or change `setPowerKeyPressOffTime`. `VER` prints `sleep 0|1`.
- **#52 standby charge (fw 21):** while `gAsleep` **and** `gPmu.isCharging()`, keep the panel on at brightness **28** and paint a minimal even-disc + percent (same AXP2101 snap as #45: `isCharging` / `getBatteryPercent` / `isBatteryConnect`). Not charging → fully off (`sleepPanelOff`: black blit, brightness 0, `displayOff`). Loop polls the snap every **2 s** (`kSleepBatPollMs`) while asleep — `present()` only when charge state or percent changes (plug/unplug show/hide; percent ticks while charging). Still `gAsleep`: BOOT / touch / Auto stay ignored; short PWR wakes the previous face; BOOT+PWR still opens settings (`ensureAwake`). Do not start the orb. Even `fillEvenDisc` + `drawCentered` only. Serial `VER` / `sleep` unchanged.
- **#47 firmware check (fw 20):** tap the settings **fw** row (`SetPane::Fw`, still `Screen::Settings` so BOOT overlay / short PWR sleep / BOOT+PWR close stay the same). Detail pane: large on-device `FW_VERSION`, back row, pill **Check for updates** (`fillEvenPill` = even end-discs + mid rect). Pill calls `fetchManifest` → existing Convex **`GET /v1/firmware`** (Bearer device token, HMAC-SHA256 of `version\\nsha256\\nsize`, same as boot/serial OTA). Newer than `FW_VERSION` → `fw N` + `update?` and two `fillEvenDisc` buttons (**no** = Cancel, **yes** = `runOta(false)`). Equal/older → `you're current` and the pill stays for a retry. Failures stay on the pane and do **not** hide settings: `wifi?` (not joined), `net?` (begin / timeout / other HTTP), `auth?` (unprovisioned or 401), `hmac?` (local key / 503 / bad HMAC), `none` (404, nothing published), `bad?` (unreadable manifest). Check and OTA run on the loop task (core 1); stop the orb before painting; `discardPwrEvents` after the GET. Auto snap / sleep wake redraw the current pane. Serial `OTA` / boot check unchanged. Do not add a Convex route.
- **#41 Auto rotate (fw 16 / #44 fw 17):** when NVS `rot=4`, the loop samples QMI8658 accel at ~15 Hz (`pollAutoRot`; chip ODR `ACC_ODR_LOWPOWER_21Hz`, gyro off). Gravity in the glass plane (`atan2` of IMU X/Y after `imuToNative`) picks the nearest of the four `gRot` values — **snap, not continuous framebuffer spin**. **#44:** `imuToNative` is a 90° CCW remap `(ix, iy) → (-iy, ix)` so the QMI8658 axes match the aluminum 1.75C (fw 16 identity landed one quadrant too far clockwise). Do not invent a fifth canvas angle. Hysteresis: stay until ~20° past the 45° boundary (65° from the current center). Debounce 300 ms of a stable new quadrant. If the puck is flat (|in-plane g| < 0.35) keep the last snap (accel cannot see a twist on the desk). Last live snap is NVS `rotSnap` so reboot in Auto does not jump. **Freeze** while `Listening` (hold-to-talk) or while `gAudioPlaying` / `gReplaying` / `gTurnLive` (karaoke, first play, Replay) — a twist mid-utterance must not fight the UI. Record / HTTP / stream playback also block `loop()`, so snaps only run on idle / last-reply / settings. Each snap `stopOrb()`, `setRotation`, redraw the current face (settings main or #47 fw pane / reply / restart orb); touch hit-testing follows live `gRot` immediately. `VER` prints `rot auto`. Fixed 0–3 are unchanged when Auto is off.
- Faces: idle = slow breathing **circular** bead ring; hold = expanding radar rings of discs; thinking = three orbiting **discs**; talking = wrapped assistant reply only — do not paint the kid’s question / `USER_TRANSCRIPT` / `X-Transcript` / `you` eyebrow. **fw 12 stream client (#21 karaoke):** POST `/v1/utter` always sends `X-Pebble-Stream: 1`. On `Content-Type: application/x-pebble-utter-v1`, parse `[u8 type][u32 be len][payload]` as bytes arrive (chunked / Content-Length / Connection: close). First `AUDIO` (`pcm_s16le` mono 16 kHz, max 4096) goes to `i2s.write` immediately — do not wait for `END` or text. `REPLY_DELTA` appends into a live string (Convex already ships one type=3 per xAI `transcript.delta`; xAI itself may be multi-word). `showSpeech` paints a **prefix** of that string in proportion to heard PCM (`min(pcmWritten, elapsedMs*32)`, ~14 chars/s, word-boundary snap, +4 char lead) after ~100 ms of PCM is queued (or immediately if muted / on `END`). Never gate paint on socket idle — fw 11’s `!rawPending` wait coalesced paints into late sentence blobs. Paint between frames at ~50 ms; never run gfx before the first `i2s.write`. Deltas may still arrive early or late vs audio (Convex AUDIO mutations can block later type=3 until GPA’s separate fix); the prefix clock is the hedge. Stop the orb before painting (gfx is core 0). `END` JSON `reply` becomes `gLastReply` for tap-to-restore (full text, not the in-flight prefix). Mute still sends `X-Pebble-Mute: 1` and skips I2S when there is no/empty `AUDIO` (META + text + END; Convex skips Realtime / TTS) and paints the full live string promptly. If the server returns `audio/wav` (no stream), keep the fw 10 full-WAV + `X-Reply` path so a misdeployed backend does not brick the turn. After playback (or mute skip) the last reply stays. BOOT tap from reply → idle (next hold is a **new** thread); tap from idle restores that reply (next hold **continues**); hold from either records. **Any BOOT press during Thinking** cancels the in-flight `/v1/utter` (tap or hold — do not start a recording), including mid-stream. Watch task **only sets `gCancelUtter`** — never `WiFiClientSecure::stop()` / HTTPClient from GPIO. Loop/`postUtterance` observes the flag (before connect, between writes, while waiting for headers/frames) and tears the socket down **on that task only**. Free the outbound WAV, drop any partial stream, do not commit `gLastReply` unless `END` already landed, stop the orb, brief `canceled` text, then last reply if any else idle. Never `ESP.restart()`, `runOta`, or the pink `usb` face on cancel. Wait for BOOT release before returning to `loop()` so a held cancel cannot start PTT. Next hold-to-talk is normal (idle = new thread, reply = continue). **Short PWR** from idle / last-reply / settings → sleep (`gAsleep`); not charging → display off + CO5300 suspend (`displayOff` + brightness 0); charging → dim #52 charge disc + percent (still asleep). Short PWR again wakes the same face. **BOOT+PWR** (overlap: PEK negative while GPIO0 is low, or BOOT still down when the short IRQ fires) opens settings, or closes it if already up. Battery strip updates at ~2 Hz without redrawing the pane. Stop the orb before drawing settings, sleep, or cancel UI. While asleep, ignore BOOT tap/hold and touch (wake is short PWR, or BOOT+PWR which wakes and opens settings). Even `fillRect`s only. Animation on **core 0**; HTTP/I2S on core 1; cancel watch is GPIO + flag only (core 1). **Do not touch `gfx` from both cores at once.** OTA still uses `HTTPClient` (`collectHeaders` **before** GET). Tap vs hold threshold is `TAP_MS` (280 ms) in `pebble/src/main.cpp`.
- **fw 15 circular orbs:** idle / listening / thinking chrome is discs, not squares. Same `fillEvenDisc` as the fw 14 Stop/Replay button: even 2 px scanlines, half-width `sqrt(r²-yMid²)` floored to even; never `fillCircle()`. `beadRing` draws each bead as a disc (`s/2` radius; `s` even, min 8). Idle center core r=10; listening center r=12; thinking orbs r=16 + center r=8. Settings rows, OTA bar, scroll ticks, and the Stop **icon** stay even rects. Animation still core 0 only; stop the orb before text. BOOT / mute / swipe / Stop-Replay hit targets unchanged.
- **#1 scroll + repeat (fw 13 / chrome fw 14):** `showSpeech` keeps the full wrap (up to 240 lines, ~13 visible). Karaoke still auto-follows the latest lines; after `END` the last-reply face starts at the top. While `Screen::Reply`, the loop polls CST9217 (same `nativeToLogical` / `gRot` as settings). Swipe up/down scrolls; a small even tick marks more text above/below. Bottom control is one **filled disc** (`kBtnCx=232`, `kBtnCy=396`, `kBtnR=32`): **Stop** (20×20 even square) while I2S is live (first play or replay), **Replay** (right-pointing play triangle) when idle with a keep. Same dual-mode hit target as fw 13; mute still hides it. Icons are even `fillRect` geometry — **not** font glyphs (fw 13’s C-arrow read broken). The disc is `fillEvenDisc`: even 2 px scanlines, half-width `sqrt(r²-yMid²)` floored to even; never `fillCircle()`. Hit test is circular (`dx²+dy² ≤ (r+4)²`), not the old 94×56 square. Tap Stop sets `gStopPlay` and skips further `i2s.write` (stream still reads frames / commits keep; do not show Replay of the previous turn while `gTurnLive`). Tap Replay plays `gLastPcm` in 512-byte chunks. BOOT tap still parks idle and aborts an in-progress replay; hold still records. During Thinking, BOOT is still cancel — not this button. Do not steal GPIO0. Last PCM lives in PSRAM until the next successful utter (`END` or legacy WAV) or **10 min** idle (text stays). Stream copies each `AUDIO` frame into a **pending** buffer and commits on `END` only — cancel / `ERROR` / fail frees pending and keeps the previous keep. Cap is **60 s** (1,920,000 bytes). Play continues after the cap; keep stops appending. If 60 s `ps_malloc` fails, retry 30 s. Mute: no `AUDIO` → no keep → hide the control. Legacy `audio/wav` keep is the PCM after the 44-byte header, up to Convex `v.bytes()` ~1 MB (~30 s) — do **not** shrink a large WAV to 64 KB. HTTP 413/502 paints `long?` then the previous last reply. `kReplyMax` is 4096; stream body budget `kBodyTotalMs` is 140 s so a 60 s reply plus the S2S gap does not look like `net?`.
- WAV is 16 kHz 16-bit mono. xAI TTS WAV sometimes has a bogus `data` size (`0x7FFFFFFF`); Convex `pcmFromWav` clamps to file length. Pebble-recorded WAVs are a normal 44-byte header.

**Provisioning:** never paste onto the round screen. After a blank-NVS flash the pebble shows `usb`.

```bash
python3 scripts/provision-pebble.py
```


- `P\tssid\tpassword\ttoken[\tsite]` — upsert this network (does **not** erase other SSIDs) and set identity.
- `W\tssid\tpassword` — add/update Wi-Fi only (token already on device). Blank token prompt in the script sends this.
- `WDEL\tssid` — drop one network.
- Up to **16** networks in NVS (`ws0`/`wp0` …). Boot scans and joins the first saved SSID that is in range (MRU order). Old single `ssid`/`pass` keys migrate once. NVS `mute` is a bool (default false) — speaker-off; survives OTA and app-only USB like `rot` / Wi-Fi / token. NVS `rot` is 0–3 or 4 (Auto); Auto also writes `rotSnap` (last live 0–3).
- Compile-time `pebble/secrets.h` is **gitignored** (required for a real device). `secrets.example.h` is the public template only — do not flash/OTA a bin built from it. Convex site URL is `https://industrious-peacock-158.convex.site` (dev). Fresh clone: README **After cloning**.

If the parent UI token is gone, it is hashed in Convex and cannot be recovered — **Add pebble** again.

## Firmware update — OTA vs USB

**Day-to-day:** OTA over Wi-Fi. The running app writes the idle OTA slot (`default_16MB.csv` `app0`/`app1`), paints a percent bar (even `fillRect`s, orb stopped), then reboots. Fail → old app still boots; screen `update?`, not a black panel.

**Brick / no Wi-Fi / bootloader:** USB ROM `scripts/flash-pebble.py`. The Arduino app is **not** running, so the AMOLED cannot show live %. Do not claim on-device status during a ROM flash. Interrupted ROM write still blacks the glass until `firmware.bin` @ `0x10000` is complete.

| Job | Tool |
| --- | --- |
| New firmware + on-screen % | OTA (`GET /v1/firmware` + `/v1/firmware.bin`) |
| No Wi-Fi, first flash, black screen, after OTA USB must boot ota_0 | USB ROM `flash-pebble.py` (app + otadata) |
| Dead bootloader / factory | `--full` or `restore-factory.sh` |

Publish a build (Convex **dev** `industrious-peacock-158`):

```bash
cd pebble && /tmp/piovenv/bin/pio run -e esp32s3_175c
/tmp/espvenv/bin/python scripts/publish-firmware.py   # reads FIRMWARE_PUBLISH_SECRET from web/.env.local
/tmp/espvenv/bin/python scripts/ota-pebble.py --port /dev/ttyACM0
# or --force to rewrite the other slot even if version is equal
```

Pebble checks Convex on boot if the published `version` > `FW_VERSION` (`-DFW_VERSION` in `pebble/platformio.ini`). Settings **fw** row (#47, fw 20) is the on-glass check: same `GET /v1/firmware` (device Bearer token) before Yes runs `runOta`. USB serial `OTA` / `OTA FORCE` / `VER`. Manifest is HMAC-SHA256 (`FIRMWARE_HMAC_KEY` in gitignored `secrets.h` + Convex env); the bin is SHA-256 matched while writing. `setInsecure()` is still used for TLS (same as `/v1/utter`); **HMAC + hash** are the integrity check — do not OTA without them. NVS Wi-Fi/token survive OTA and app-only USB. `--full` USB can wipe NVS.

**Do not ask the human to paste `FIRMWARE_PUBLISH_SECRET` or `FIRMWARE_HMAC_KEY` into chat.** On a machine that already has them: publish secret is in gitignored `web/.env.local` (and Convex env on `industrious-peacock-158`); HMAC key is in gitignored `pebble/secrets.h`. `scripts/publish-firmware.py` loads `.env.local` itself. On a **fresh clone** those files are missing — copy the templates (README **After cloning**) and fill from Convex env / another trusted checkout; still never echo the values. If publish fails with 401/503, check that `.env.local` still has `FIRMWARE_PUBLISH_SECRET` and Convex env still has both keys.

`GET /v1/firmware.bin` on `*.convex.site` is cached by Cloudflare (`public, max-age=14400`) even if the handler sends `Cache-Control: no-store`. The pebble must fetch `/v1/firmware.bin?v=<version>&h=<sha8>` or it can download a stale image. Size mismatch + SHA-256 abort keeps the old slot.

First OTA-capable image still needs **one USB flash**. After that, prefer OTA. Keep this USB section; do not delete `flash-pebble.py`.

## PWR / AXP2101 (#9 + #46)

PWR is the AXP2101 power key (PEK), **not** `digitalRead` like BOOT/GPIO0.

- **Short tap (fw 19 / #46, charge chrome fw 21 / #52):** sleep / wake, then the same tap wakes. Works from idle, last-reply, or settings — does **not** open settings. `enterSleep` stops the orb. Not charging → even black blit, `setBrightness(0)`, `panel->displayOff()`. Charging → dim even-disc + percent (brightness 28); 2 s AXP poll while asleep; unplug goes fully off. `gScreen` stays so wake restores that face. Not ESP deep sleep (PEK is not a wake GPIO). While `gAsleep`, the loop polls PEK ~50 Hz and ignores BOOT tap/hold, touch, and Auto rotate. Replay/Stop: a short PWR aborts I2S (`gStopPlay`) and sleeps.
- **BOOT+PWR chord:** opens the settings pane (or closes it if already up). Arm when PEK goes down (`isPekeyNegativeIrq`) while BOOT is LOW, when BOOT goes down while PEK is still held (`gPwrHeld`), or when the short IRQ fires with BOOT still LOW. After the chord, wait for BOOT release so it cannot become PTT or an idle/reply tap. Sequential BOOT then PWR with no overlap is sleep, not settings. Back row / empty chrome still dismisses (label is `tap`, not `pwr`).
- **Settings chrome (unchanged from #9 / #45):** even `fillRect` rows. **Battery chrome** sits under the title: even-rect icon + percent, `chg` while charging. Not a row — tap does not dismiss. Read on open and at **2 Hz**; only that strip `present()`s when percent or charge state changes. **Rotate row** is tappable (CST9217): cycles 0 / 90 / 180 / 270 / **Auto**, writes NVS `rot` (4 = Auto), `setRotation` of live `gRot`, redraws the label, stays in settings. Auto then snaps from the QMI8658 while settings/idle/reply are up (see **#41**). **Mute row** is tappable: toggles NVS `mute` (bool, default false), redraws `on`/`off`, stays in settings. When mute is on, the POST sends `X-Pebble-Mute: 1`; Convex skips Realtime audio / TTS; firmware skips I2S (`playPcm` / `playWav`) if the stream has no/empty `AUDIO` or the WAV fallback is silent/tiny. Reply text still lands from `REPLY_DELTA` / `END` (or `X-Reply`). wifi/bat stay labels. **fw** row opens the #47 check pane. Serial `ROT` / `ROT AUTO` still work. `VER` prints `rot auto|0-3`, `mute 0|1`, `bat`, and `sleep 0|1`.
- **Long hold:** leave the chip default (~4 s) power-off. Do not call `disableLongPressShutdown()` or change `setPowerKeyPressOffTime`. Do not enable `PKEY_LONG_IRQ`.
- **During listen / think / HTTP:** ignore. `discardPwrEvents()` clears INTSTS and chord flags so a bump mid-turn does not sleep or open settings afterward. Cancel is **BOOT** only — do not steal PWR.
- **BOOT** tap/hold on idle/reply is unchanged when not chording and not asleep. Settings is an overlay: BOOT uses the face underneath (idle = new thread, reply = continue). During Thinking, BOOT is cancel (see **Cancel in-flight utter (#8)**).

**How the key is read:** after `Wire.begin(IIC_SDA, IIC_SCL)` (15/14), `XPowersPMU::begin` on `AXP2101_SLAVE_ADDRESS` (`lewisxhe/XPowersLib`). Enable `XPOWERS_AXP2101_PKEY_SHORT_IRQ | PKEY_NEGATIVE_IRQ | PKEY_POSITIVE_IRQ`. The main loop polls `getIrqStatus()` / `isPekeyShortPressIrq()` / `isPekeyNegativeIrq()` / `isPekeyPositiveIrq()` and `clearIrqStatus()`. I2C is shared with ES7210/ES8311/touch/QMI8658 — PMU init is right after `Wire.begin`, then the IMU, then the codecs. Do not attach a GPIO ISR: the 1.75**C** schematic labels `AXP_IRQ` at the PMU (chip pin 38) but does **not** route it to a usable ESP32 GPIO (GPIO26–35 are OPI PSRAM). Waveshare’s 1.75C `pin_config.h` has no PMU IRQ pin.

**#45 battery meter (fw 18):** same `gPmu` as PWR. `initPmu` enables `enableBattDetection` + `enableBattVoltageMeasure` + `enableVbusVoltageMeasure` and sets `setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_200MA)`. Do not retune rails or charge voltage; leave PEK long-press at the chip default. Settings reads `isBatteryConnect`, `getBatteryPercent` (clamp 0–100; `-1` / `--` if no cell), `isCharging` (`chg` suffix), and `isVbusIn` (snap only — do not paint `usb`). Fuel gauge can be coarse until a charge cycle.

Flash/test: `/tmp/piovenv/bin/pio run -e esp32s3_175c` then `scripts/flash-pebble.py` (not `pio upload`). After boot, short-tap PWR from the bead ring and from a last reply — glass goes black if not charging, tap again to wake the same face. Plug USB while asleep: dim disc + percent; unplug: fully off. Press BOOT and PWR together to open settings; chord again or tap back to leave. Long-hold still powers off. Serial `VER` prints `fw 21` and `rot auto` or `rot 0-3` plus `mute 0|1`, `bat`, and `sleep 0|1` on this stack. Settings should show the even-rect battery + percent; plug USB to see `chg` if the cell is taking current. Tap the rotate row through Auto; tap mute to toggle. Tap **fw** → version + **Check for updates**; with Wi-Fi + a published image equal to 21 expect `you're current`; with Wi-Fi down expect `wifi?` (settings stays open). Short PWR from that pane still sleeps; BOOT+PWR still closes settings.

## Cancel in-flight utter (#8)

While the Thinking orb is up and `POST /v1/utter` is in flight, **any BOOT press** (GPIO0, tap or hold) cancels that send. PWR is not used (short = sleep when idle/reply; BOOT+PWR = settings; long = AXP power-off). `discardPwrEvents()` still runs on this path.

**Safer abort (fw 9):** the core-1 watch task **only** sets `gCancelUtter`. Do **not** call `gUtterTls.stop()` or touch HTTPClient from that task — concurrent `WiFiClientSecure::stop()` while the loop is in mbedtls/HTTP is a panic/watchdog (James: cancel felt like a reboot to startup / pink `usb`). `postUtterance` (loop task) owns the socket: check the flag before connect, between body writes, and in the header / frame / WAV wait; `stop()` only there. Mid-stream cancel (fw 11) is the same flag — do not `stop()` from the watch task while I2S is writing PCM. Canceled path: brief `canceled`, then last reply if any else idle bead ring (`gLastReply` is not replaced unless `END` already committed). Never `ESP.restart()`, never re-enter `runOta`/`setup`, never the pink `usb` face. If the HTTP path errors after the flag, treat it as cancel UI, not `net?`.

There is **no** Convex cancel route yet.

**Known limitation:** if Convex already finished transcription / the voice turn before the TCP drop, a History row may still appear. A later v1.1 `requestId` + cancel API can drop that row. Documented so parents are not surprised.

Idle/Reply BOOT tap/hold is unchanged when not Thinking. After cancel, wait for BOOT release so the next hold records a new turn.

## Stream /v1/utter client (fw 12, #21)

Hardware owns the puck parser/player. Convex/HTTP writer is on **main** (PR #23 / `828482f`). fw 12 still understands legacy `audio/wav` + `X-Reply`.

Request (same path / auth / WAV body as today):

- Always `X-Pebble-Stream: 1`
- Also `X-Pebble-Mute: 1` when NVS `mute` is on

Response when streaming: `Content-Type: application/x-pebble-utter-v1`. Frames are `[u8 type][u32 big-endian len][payload]`. No WAV header.

| type | name | firmware |
| --- | --- | --- |
| 1 | META | ignore (format is locked: 16 kHz s16le mono) |
| 2 | USER_TRANSCRIPT | **ignore** — never paint the kid’s question |
| 3 | REPLY_DELTA | UTF-8 karaoke, best-effort; accumulate immediately; never block audio |
| 4 | AUDIO | raw PCM; `i2s.write` on first frame (skip if muted); copy into pending PSRAM keep (fw 13, first 60 s) |
| 5 | END | JSON `{reply,transcript,ok}` — persist `reply` as last text |
| 6 | ERROR | JSON `{message}` — fail the turn, **do not** commit karaoke; keep previous last reply |

Parse incrementally as HTTP body bytes arrive (chunked, Content-Length, or Connection: close). Do not buffer the whole response before playing. Unknown frame types: skip (soft headers). Mute path: META + text + END, no AUDIO — skip I2S, paint the full live reply promptly (no PCM clock).

**Karaoke (fw 12):** do **not** wait for the socket to go idle before `showSpeech`. A hot AUDIO+DELTA stream never has `!rawPending`, so fw 11 only painted in rare gaps (late ~2-sentence blobs). After each complete frame (AUDIO first, then maybe paint): if muted or `END`, show all of `live`; else reveal `live[0, spoken]` where heard PCM is `min(pcmWritten, (millis()-firstAudio)*32)` and `spoken ≈ heard * 14 / 32000 + 4` (16 kHz s16le mono), snap back to the last space when that is not the first word, and UTF-8-floor the cut. Rate-limit blit to ~50 ms so gfx cannot starve `i2s.write`. First paint still waits until ~100 ms of PCM is queued (`kPaintAfterPcm = 3200`) unless mute/`END`.

GPA (2026-09-06): Convex does **not** coalesce type=3 — each xAI `response.output_audio_transcript.delta` is its own frame. `streamWriter` allocates monotonic `seq` before any await; `REPLY_DELTA` / `USER_TRANSCRIPT` `push` immediately and must **not** sit on the AUDIO mutation chain. xAI may still send multi-word or sentence-sized deltas, and the protocol has **no** phoneme/word timestamps. Firmware paint coalesce is still a real bug and must stay fixed; PCM-progress reveal is the hedge for early/late/bursty text.

Convex #23 writes META immediately, then pumps frames from ephemeral tables on a ~20 ms poll into a `TransformStream`. Expect a gap before first `AUDIO` (S2S, or STT→chat→TTS if S2S dies **before** any PCM). Start I2S on the first `AUDIO` frame anyway — do not wait for more text. If S2S dies **after** AUDIO started, the next frame is `ERROR` (no STT mix-in): stop feeding I2S, do not treat karaoke as last reply, brief `sorry`, then the previous last reply (or idle). Fallback frames before any AUDIO are parsed the same as a normal stream.

## Web / Convex

- App: `web/` Next.js. Local: `localhost:3000`. Hosted: **https://grok-pebble.vercel.app** — Vercel team **GSV** (`team_gp1cUmGzNlWDjibIfMYzNqkJ` / slug `gsv-2`), project **grok-pebble** (`prj_2miLBZZYPg2CEs83w4LWiRxQmuQR`), GitHub `jamesalmeida/grok-pebble`, **root directory `web/`**. Push to `main` deploys. Public Convex URLs are defaults in `web/next.config.ts`. The pebble does **not** go through Vercel — it still POSTs to `*.convex.site`. Vercel SSO is on for non-custom domains except production aliases that already serve the Convex sign-in page.
- **Parent desk mobile:** `viewport` in `web/app/layout.tsx` is `width=device-width, initial-scale=1, minimum-scale=1, maximum-scale=1, user-scalable=no, viewport-fit=cover` (pinch-zoom off on purpose). Desk + sign-in use `.desk-gutter` (32px + `env(safe-area-inset-*)`). Form controls are **≥16px** so iOS Safari does not auto-zoom on focus and leave the page scaled. `html` also sets `-webkit-text-size-adjust: 100%` (inline — Lightning CSS drops the prefix). Firmware unchanged.
- Convex project: `grok-pebble`, team `gsv`, **dev** deployment `industrious-peacock-158` (`CONVEX_DEPLOYMENT=dev:industrious-peacock-158`). No prod deployment yet. Env vars are per-deployment — `XAI_API_KEY` is on **dev only**.
- Cloud URL: `https://industrious-peacock-158.convex.cloud`
- HTTP (pebble): `https://industrious-peacock-158.convex.site` — `POST /v1/utter` with `Authorization: Bearer pb_…`, `audio/wav`, `X-Pebble-Stream: 1` (fw 11+ always sends this), optional `X-Pebble-Mute: 1`, and `X-Thread: new` (hold from idle, no restore) or `continue` (reply still up, or tap-idle then restore). Same calendar **UTC** day continues unless `new`. Parent History threads use optional `threads.title` (3–6 words, generated after the first successful History write) as the primary label and `startedAt` in the browser timezone as the subtitle. Threads without a title keep the timestamp-only look. Recap for Grok is that thread only. Old messages without `threadId` show under **Earlier**. Firmware parse/play: **Stream /v1/utter client** above.
- **`/v1/utter` stream (#21, Convex writer):** **product path** is framed PCM + mute. Soft landing flag `X-Pebble-Stream: 1` → chunked `Content-Type: application/x-pebble-utter-v1`. One puck — do **not** keep a second permanent voice pipeline for old clients. **Absent** header is a thin fallback: same `voiceTurnStream` turn, wrap `AUDIO` + `END` as `audio/wav` + `X-Transcript` / `X-Reply` (fw 11+ always sends the flag). Auth / paused / `X-Thread` unchanged. Frames are `[u8 type][u32 be len][payload]`. No WAV header on the stream (raw PCM only). Hardware owns firmware parse/play.

  | `type` | Name | Payload |
  | --- | --- | --- |
  | `1` | `META` | UTF-8 JSON early: `{ "v":1, "sampleRate":16000, "channels":1, "encoding":"pcm_s16le" }` |
  | `2` | `USER_TRANSCRIPT` | UTF-8 when known (firmware ignores; History still stores it) |
  | `3` | `REPLY_DELTA` | UTF-8 text deltas (one xAI `output_audio_transcript.delta` → one frame; Convex may rewrite spoken math to symbols); **never** delay `AUDIO` for these |
  | `4` | `AUDIO` | raw PCM s16le mono 16 kHz; max payload **4096**; prefer flush at ~1024–2048 when hot; first frame ASAP |
  | `5` | `END` | UTF-8 JSON `{ "reply","transcript","ok":true }` after History/flags/name notes |
  | `6` | `ERROR` | UTF-8 JSON `{ "message" }` then the connection closes |

  Node S2S (`xai.voiceTurnStream`) pushes frames into ephemeral `utterStreams` / `utterStreamFrames` as `response.output_audio.delta` arrives; the httpAction pumps them into a `TransformStream`. `streamWriter` allocates monotonic `seq` synchronously (`allocUtterSeq` before any await), then `REPLY_DELTA` / `USER_TRANSCRIPT` `push` immediately — they must **not** sit on the AUDIO mutation chain (that backlog made karaoke arrive in late chunks). AUDIO stays on its own serialized chain. `flushAudio` / `end` / `error` / `wait` still await outstanding pushes; `END`/`ERROR` only after those land. The HTTP pump emits a row as soon as it exists, even if a lower AUDIO `seq` is still in flight (firmware ignores seq). Tool rounds still discard unsent audio (same as today). If S2S dies after `AUDIO` started, emit `ERROR` (no STT/chat/TTS mix-in). If S2S dies before any `AUDIO`, fall back to STT → chat → TTS and emit those as frames. `autoPauseOnFlag` appends extra TTS of the unpause ask when audio already streamed (not when muted). Tables are deleted when the stream ends.
- **Reply length (#1, Convex/web):** `voiceInstructions` (`VOICE_STYLE_RULES`) and `DEFAULT_SYSTEM_PROMPT` allow a story or “say more” to run longer than 1–2 sentences — still kid-safe, spoken-word only. Write numbers as **digits** (`5`, `20`) and math operators as **symbols** (`+`, `−`/`-`, `×`/`*`, `÷`/`/`, `=`) — `35 + 27 = 62`, not spelled-out words — so firmware karaoke (char/PCM prefix) stays simple. The symbol rule is restated under **CRITICAL INSTRUCTIONS** (`VOICE_CRITICAL_MATH`) — grok-voice ignored it when it only sat under Voice & Communication Style. Convex also runs `normalizeSpokenMath` on assistant text before REPLY_DELTA / END / History / chat TTS (`2026 plus 57 is 2083` → `2026 + 57 = 2083`); ordinary English is unchanged. S2S still injects current `lib.ts` constants every turn (not the stored parent `systemPrompt` alone). Soft cap on the **stream** path is **~60 s** of 16 kHz s16le PCM (`STREAM_PCM_SOFT_CAP_BYTES` in `utterStream.ts`); extra AUDIO is dropped and S2S may close early. HTTP pump timeout is **90 s** (`STREAM_TIMEOUT_MS`); S2S socket timeout is **75 s** (`VOICE_TIMEOUT_MS`) so a minute-long story does not 502. If a **full WAV** must be assembled (legacy no-header wrap, mute TTS wrap, `voiceTurn` / `speak` `v.bytes()`), clamp to **~30 s / 1 MB** (`FULL_WAV_PCM_CAP_BYTES`) and return that instead of 502. Mute still ships a tiny silent WAV. Firmware owns swipe-scroll and the Stop/Replay control (local PSRAM replay) — do not put those on Convex.
- **`X-Pebble-Mute: 1`** (product, next to stream): still run STT + reply text + History / flags / child-name / assistant-name / remember tools; **skip** Realtime audio output and TTS. Stream → META + `USER_TRANSCRIPT` / `REPLY_DELTA` + END, **no `AUDIO` frames**. Thin WAV fallback → tiny silent WAV + `X-Transcript` / `X-Reply`. Absent → generate audio as usual. Independent of `X-Pebble-Stream`. Firmware skips I2S when NVS `mute` is on.
- **Devices (#26):** `devices.rename` is owner-only (same “Device not found” as settings). Trim; empty/whitespace → `"Pebble"` (same as `devices.create`). Parent desk Devices: selected chip stays highlighted; pencil or click-to-edit on the selected name, then Save / Enter / blur. **Add pebble** is a single button; click expands a **blank** name field (placeholder “Name this pebble” — never “Kitchen pebble”) + Add / Cancel. Create still shows the one-time `pb_…` token panel, then collapses the form and selects the new device. Firmware unchanged.
- **Child name (#13):** `settings.childName` is a required string; empty `""` means no name. Parent desk Save **trims** and persists empty (whitespace-only is a real clear — same Saved feedback as #3). `/v1/utter` injects `childNameInstruction`: if set, “The child's name is X” and settings wins over history; if empty, **do not** use a personal name even if older turns mentioned one. Speech tools `set_child_name` / `clear_child_name` on S2S (and chat fallback) patch the same field in Convex (`applyChildNameFromSpeech`). Allowed spoken names: 1–2 words, letters/spaces/hyphens, max 20 chars; adult/violent/insult/impersonation tokens are refused and not written. Successful kid set/clear inserts a `messages.role = "system"` Note in that thread (visible in parent History). Voice recap skips system notes. Firmware unchanged. **Not** the voice friend's name — that is `assistantName` (#5).
- **Assistant name (#5):** optional `settings.assistantName` (per **device**, not account-wide). Unset or `""` → spoken default **Ara**. Never say Grok unless that is the saved name. Parent desk field next to child name / voice; same Save trim + Saved feedback as #3 (blank writes `""` → Ara). S2S / stream / chat tool `set_assistant_name({ name })` in Convex (`assistantName.ts`, `deviceInternal.applyAssistantNameFromSpeech`) — same format checks as child name; **Grok is allowed**; adult/violent/insult/impersonation (parent/doctor/police/…) is refused. Allowed kid rename patches settings + spoken confirm + a `system` History note; **no** parent flag. Blocked attempt: refuse out loud, no write, `flag_for_parent` reason `inappropriate_assistant_name`. Name lives in Convex only — not pebble NVS. Both `X-Pebble-Stream: 1` and the no-header WAV wrap run the same `voiceTurnStream` tool handler. Firmware unchanged.
- **Flags (#2, v1 in-app only):** S2S/chat tool `flag_for_parent({ reason, severity })` in Convex (`web/convex/flag.ts`) plus a heuristic fallback for health / strangers / passwords / self-harm / adult / “ask a grown-up.” Do **not** flag pretend play, dragons, or stories. Persist optional `messages.flagged`, `flagReason`, `flagSeverity`, `flaggedAt` on the user + assistant rows (existing rows stay valid). Parent History (device owner only) shows a rose badge, thread “Flagged”, unread count in the header, and **Mark flags seen** (`flagSeenAt`). Default: a flag does **not** pause. Optional Settings toggle `autoPauseOnFlag` (off by default) also sets `paused` and the spoken path appends “Ask a parent to unpause me…” (re-TTS if the S2S audio lacked it; stream path appends extra `AUDIO` for that sentence unless `X-Pebble-Mute: 1`). Never tell the kid “I flagged this.” Product clients get frames (#21); no-header is the same turn wrapped as WAV. No email/push in v1.
- **Memory (#7):** per-device `memories` `{ deviceId, text, source: "model" | "parent", createdAt }` with `by_device`. Cap is **~2000 characters total** across `text` (not a row count); each fact max 200 chars. S2S/stream/chat tool `remember({ fact })` in Convex (`memory.ts`, `deviceInternal.applyRememberFromSpeech`) on the same `voiceTurnStream` path as flags/name tools. Over budget: **refuse out loud**, do not drop oldest. Safety: no passwords/addresses/school location/health/stranger-danger/adult; those are not stored and may `#2` flag. Do **not** duplicate `childName` / `assistantName` — those stay `#13` / `#5`. `/v1/utter` injects a compact `Known facts:` block (stream + legacy WAV wrap). Parent desk: **list/delete one / clear all** only — no manual add. Speech `forget` is **not** in v1. Paused still 423s utter before memories are spoken. Firmware unchanged.
- **History titles (#38):** optional `threads.title`. After `persistUtterTurn` (History write, after AUDIO), schedule `xai.generateThreadTitle` if title is empty. Cheap `grok-4-fast-non-reasoning` from the first usable user+assistant texts; sanitize to 3–6 kid-safe words; patch only if still empty. Fail soft → timestamp only. Parent desk: title primary, `startedAt` subtitle. Firmware unchanged.
- OTA: `GET /v1/firmware` (HMAC manifest) and `GET /v1/firmware.bin` (same device token). `PUT /v1/firmware` is the laptop publish path (`FIRMWARE_PUBLISH_SECRET`, header `X-Firmware-Version`).
- Auth: `@convex-dev/auth` Password. Requires Convex env:
  - `SITE_URL=http://localhost:3000`
  - `JWT_PRIVATE_KEY` (PEM, one line)
  - `JWKS` (JSON)
  Set with `npx convex env set NAME --from-file file` — a raw PEM on the CLI is parsed as flags.
- Voice loop (Convex Node action, `"use node"` + `ws`): `wss://api.x.ai/v1/realtime?model=grok-voice-latest&reasoning.effort=none`. Session: voice `eve` (or settings `voiceId`), PCM 16 kHz in/out, `turn_detection: null` (PTT, not live VAD), `audio.input.transcription.model = grok-transcribe`. Append PCM, `input_audio_buffer.commit`, wait for `committed`, then `response.create`. Put prior turns in **instructions**, not `conversation.item.create` — seeding history as items raced an empty `response.done` and closed the socket before audio. Fallback if S2S fails: STT → `grok-4-fast-non-reasoning` chat → TTS wav 16 kHz. `X-Pebble-Mute: 1` skips the Realtime socket and TTS and uses STT + chat only.
- Laptop check of S2S (after deploy): ~2.8 s for “what is two plus two?” → “Two plus two is four.” Device-side add recording + Wi-Fi upload.
- `npx convex dev --once` from `web/` to push. Announce target first: `dev (industrious-peacock-158, personal dev)`. Do not `convex deploy` to prod without a fresh yes.
- Vercel Next build needs `web/convex/_generated/` (api/server/dataModel). Those files are **committed** so a git deploy works without `CONVEX_DEPLOY_KEY`. After changing Convex functions, run `npx convex codegen` (or `convex dev --once`) and commit the generated files. Ignore `web/convex/_generated/ai/`.

## Do not

- Flash firmware copied from ESP32-S3-Touch-AMOLED-**1.75** (non-C) — reset pins differ.
- `pio run -t upload` on this USB-JTAG.
- OTA a bin without HMAC + SHA256 (do not treat `setInsecure()` as the firmware check).
- Drop USB ROM recovery once OTA exists. ROM still cannot paint.
- Put `XAI_API_KEY`, Wi-Fi password, `DEVICE_TOKEN`, `FIRMWARE_HMAC_KEY`, or `FIRMWARE_PUBLISH_SECRET` in git.
- Ask the human to paste `FIRMWARE_PUBLISH_SECRET` / `FIRMWARE_HMAC_KEY` / `XAI_API_KEY` / device token. Read gitignored local files or Convex env instead; never echo them.
- Use PWR as hold-to-talk (short tap is sleep/wake; BOOT+PWR is settings; long hold stays AXP power-off).
- Commit `web/.env.local` or `pebble/secrets.h`.
- Keep retrying flash in a process that already hit EPROTO — kill, chmod, `--from-addr`.
- Assume GitHub `gh` or serial access without checking (`gh auth status`, `ls /dev/ttyACM*`, `test -w` that port).
