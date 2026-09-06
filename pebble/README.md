# Pebble firmware

Arduino / PlatformIO firmware for the Waveshare **ESP32-S3-Touch-AMOLED-1.75C**.

Hold **BOOT** to record. Release to POST a WAV to Convex (`/v1/utter`). On success, show the assistant reply and play the WAV immediately — do not paint the kid’s question. The last reply stays on screen; tap idle / tap back; hold to talk again. During Thinking, any BOOT press cancels that in-flight send (no reply plays; a History row may still appear if Convex already finished). Cancel must not reboot — the watch task only sets a flag; the HTTP task tears down the socket. **PWR short tap** opens settings; tap the **rotate** row on the glass to cycle orientation (same NVS `rot` as serial `ROT`). Tap **mute** to toggle speaker-off (NVS `mute`; reply text still shows, no I2S). Tap back / empty chrome or PWR again to leave. Wi-Fi and fw rows are labels. **PWR long hold** (~4 s) is still AXP2101 power-off.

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

Bump `-DFW_VERSION` in `platformio.ini` before publishing so boot will pull a newer image. USB serial: `VER`, `OTA`, `OTA FORCE`, `ROT` / `ROT 0-3` (90° steps; default 1). PWR short-press is polled from AXP2101 INTSTS over I2C (not a GPIO).

USB-Serial/JTAG on this board is picky. Full gotchas (OTA vs ROM): repo-root `AGENTS.md`.

Drivers under `lib/` are copied from Waveshare’s 1.75C Arduino examples.
