# Pebble firmware

Arduino / PlatformIO firmware for the Waveshare **ESP32-S3-Touch-AMOLED-1.75C**.

Hold **BOOT** to record. Release to POST a WAV to Convex (`/v1/utter`) with `X-Pebble-Stream: 1` and `X-Pebble-Firmware: <FW_VERSION>`. On a framed `application/x-pebble-utter-v1` body, start the speaker on the first `AUDIO` PCM chunk and grow the on-screen reply from accumulated `REPLY_DELTA` in step with heard PCM (word-boundary prefix; full text on `END` / mute) — never paint the kid’s question, and never wait on text or an idle socket before audio. Deltas may arrive early or late versus speech; the prefix clock is the hedge (no word timestamps in the protocol). `END` keeps the last reply for tap-to-restore. If the server still returns `audio/wav`, play that full WAV (fw 10 path). Mute sends `X-Pebble-Mute: 1` and skips I2S when there is no audio. First `AUDIO` may lag `META` (Convex polls a table into the HTTP stream) — start the speaker on that chunk anyway. If the stream sends `ERROR` after audio has started (S2S died; no STT mix-in), do not keep the partial reply; show `sorry` and restore the previous last text. During Thinking (including mid-stream), any BOOT press cancels that in-flight send (no new reply commits unless `END` already landed; a History row may still appear if Convex already finished). Cancel must not reboot — the watch task only sets a flag; the HTTP task tears down the socket. **PWR short tap** light-sleeps the MCU (fw 24 / #72; AXP_IRQ is not a GPIO, so PEK is latched INTSTS after a 200 ms timer / BOOT / touch-INT wake — no 50 Hz poll). CO5300 suspend when not charging; dim battery icon + percent underneath while charging (refreshed on plug/unplug, not a 2 s poll); tap PWR again, **short BOOT**, or a **deliberate glass tap** (fw 27 / #61; 100 ms hold, ignore residual finger) to wake the same face. Press **BOOT+PWR** together to open settings; tap the **rotate** row on the glass to cycle 0 / 90 / 180 / 270 / **Auto** (NVS `rot` 0–3 or 4; same as serial `ROT` / `ROT AUTO`). Auto uses the QMI8658 to keep the UI right-side-up (nearest quadrant; frozen while you hold-to-talk, while a reply plays, or while asleep). Gravity is remapped 90° CCW in `imuToNative` (`nx=-iy`, `ny=ix`) so the snap matches the aluminum case (fw 17 / #44). Tap **mute** to toggle speaker-off (NVS `mute`; reply text still shows, no I2S). Tap **bright** / **vol** / **idle** to step those values (NVS `brt` 10–100, `vol` 0–100, `idle` 0–60 minutes default 5; `off` disables auto-sleep). Each row draws ← value → ; left arrow steps down, right arrow up (bright/vol −10/+10, idle −5/+5; clamp, no wrap). From `60m` the left arrow goes to `55m`. After that many minutes with no touch or button the puck takes the same short-PWR sleep. A **bat** chrome under the title shows AXP2101 percent and `chg` while charging (even-rect icon; updates at ~2 Hz). At **≤15%** not charging, idle and last-reply show a `low` pill; at **≤5%** the puck auto-sleeps (charging clears). Tap the **fw** row for the on-device update pane (current version, **Check for updates** → `GET /v1/firmware`; Cancel/Yes discs when newer). Tap back / empty chrome or BOOT+PWR again to leave. Wi-Fi and bat stay labels. **PWR long hold** (~4 s) is still AXP2101 power-off. Charge current is capped at **200 mA**.

## Setup

You never paste onto the round screen. The laptop sends Wi-Fi + token over USB.

```bash
# 1. Build
/tmp/piovenv/bin/pio run -e esp32s3_175c

# 2a. Everyday: publish + OTA (screen shows %). Needs Wi-Fi and a running app.
/tmp/espvenv/bin/python ../scripts/publish-firmware.py
/tmp/espvenv/bin/python ../scripts/ota-pebble.py --port /dev/ttyACM0

# 2b. Recovery / first flash. Do NOT pio upload on this USB-JTAG.
# ROM loader cannot paint the AMOLED. Also resets otadata so ota_0 boots.
/tmp/espvenv/bin/python ../scripts/flash-pebble.py --port /dev/ttyACM0

# If USB dies mid-write: kill the flasher, ls /dev/ttyACM*, chmod, resume:
# /tmp/espvenv/bin/python ../scripts/flash-pebble.py --port /dev/ttyACM0 --from-addr 0xNNNNN

# 3. Pebble shows "usb" on a blank NVS. On the laptop:
python3 ../scripts/provision-pebble.py
# Wi-Fi name, password, and pb_ token (blank token = add this network only)
```

Bump `-DFW_VERSION` in `platformio.ini` before publishing so boot will pull a newer image. USB serial: `VER` (prints `rot auto` or `rot 0-3`, `mute`, `brt`, `vol`, `idle`, `bat`, `sleep 0|1`, and `low 0|1|2`), `OTA`, `OTA FORCE`, `ROT` / `ROT 0-3` / `ROT 4` / `ROT AUTO` (90° steps plus Auto; default 1), `BRT` / `BRT n` (10–100), `VOL` / `VOL n` (0–100), `IDLE` / `IDLE n` / `IDLE OFF` (0–60 minutes; 0 = off). PWR short-press is AXP2101 PEK INTSTS over I2C (not a GPIO). **fw 24 / #72** light-sleeps the CPU while asleep (200 ms timer + BOOT GPIO-wake, then one I2C read); **fw 27 / #61** also GPIO-wakes on CST9217 INT (GPIO 11) and treats short BOOT / a debounced glass tap as PWR-wake (BOOT+PWR is still the settings chord). While asleep and charging (fw 21 / #52, chrome #69 / fw 22), a dim settings-style battery icon + percent underneath stays on the glass (no disc); unplug goes fully off. fw 24 paints that chrome on enter and on VBUS insert/remove — not a 2 s poll. Displayed % is smoothed so the AXP gauge does not snap. At ≤15% not charging (fw 22 / #59) idle and last-reply show a `low` pill; at ≤5% the puck auto-sleeps (charging clears; long Replay / a new hold-to-talk are refused). The settings fw row checks Convex `GET /v1/firmware` (fw 20 / #47). **fw 23 / #57** stores brightness and volume in NVS (`brt`, `vol`) and exposes them as settings rows. Parent desk (#58) writes Convex `settings.brightness` / `volume`; the next `/v1/utter` META JSON includes `brt` / `vol` (ints). **fw 25 / #58** applies those to the same NVS keys (clamp; persist + apply if changed; missing keys keep NVS) before first AUDIO. **fw 26 / #60** auto-sleeps after NVS `idle` minutes of no user activity (default 5; same `enterSleep` as short PWR; settings **idle** row). **fw 27 / #61** wakes that same sleep from short BOOT or a deliberate AMOLED tap (debounced; CST9217 INT GPIO-wake; does not keep the panel bright). **fw 28** draws ← → steppers on **bright** / **vol** / **idle** (value-center hit split so `60m` can step down; clamp, no wrap). **fw 28** also time-slews the displayed battery % (ignore AXP charge-% on VBUS; rise 1%/2 min from the last estimate — not +1%/s to 100; unplug walks to the resting reading, no slam). Settings battery uses `isBatteryConnect` / `getBatteryPercent` / `isCharging` on that same PMU. The last-reply face has one round Stop/Replay disc (`fillEvenDisc` + even `fillRect` play/stop icons — never `fillCircle` or font glyphs). Mute hides it. Idle / listening / thinking orbs use the same disc helper (circular beads and cores, not squares).

USB-Serial/JTAG on this board is picky. Full gotchas (OTA vs ROM): repo-root `AGENTS.md`.

Drivers under `lib/` are copied from Waveshare’s 1.75C Arduino examples.
