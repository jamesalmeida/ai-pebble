# grok-pebble

Kid-friendly Grok voice pebble for the **Waveshare ESP32-S3-Touch-AMOLED-1.75C**.

Hold **BOOT** to talk, release to send, hear Grok answer. The last reply stays on the round screen. Hold so the text is upright — **BOOT/PWR should sit at the top** (firmware `rot=1`, 90° clockwise from the panel’s native picture). Tap BOOT to park on idle; tap again to bring that reply back (same thread). Hold from idle without restoring starts a **new** thread. During Thinking (after you let go), press BOOT again to cancel that send — no reply plays; hold again to retry. A canceled turn may still show in parent History if the server already finished. Short-tap **PWR** for the on-device settings placeholder; long-hold PWR still powers off. Parents see History grouped by those threads. iOS comes later against the same Convex backend.

Stock ESP-Brookesia is replaced. Restore from `factory-firmware/`.

Hardware, USB-JTAG flash, and toolchain quirks: **`AGENTS.md`**. Update that file in the **same change** as firmware or app work (and this README if a human needs it). Do that before compacting a long session.

## Stack

| Piece | Choice | Why |
| --- | --- | --- |
| Pebble | Arduino / PlatformIO on ESP32-S3 | Waveshare’s 1.75C examples, PSRAM WAV buffer |
| Parent web | Next.js on **Vercel** (GSV team) | Git-linked `web/` root. Pebble still talks to Convex, not Vercel. |
| Database + API | **Convex** | Devices, settings, transcripts, parent accounts. Pebble POSTs WAV here. |
| Voice | xAI Grok Voice (`grok-voice-latest`) | Speech-to-speech over WebSocket from Convex. Fallback: STT → chat → TTS. |

The xAI key lives in **Convex env** (`XAI_API_KEY` on the **dev** deployment), never on the toy and never in the Next.js bundle.

```
pebble --HTTPS WAV--> Convex HTTP /v1/utter --realtime S2S--> api.x.ai
                         |
                         +-- tables: devices, settings, threads, messages, firmware
                         |
Next.js / iOS  <---------+  (parent login, history, pause)
```

## Layout

| Path | What |
| --- | --- |
| `factory-firmware/` | Stock recovery image |
| `pebble/` | ESP32 firmware |
| `web/` | Next.js + Convex |
| `scripts/` | Flash, provision, restore |

## Web

```bash
cd web
npm install
npx convex dev     # already using gsv / grok-pebble / industrious-peacock-158
npx convex env set XAI_API_KEY xai-...   # dev deployment only for now
npm run dev
```

Parent app: **https://grok-pebble.vercel.app** (Vercel team **GSV**, project **grok-pebble**, root directory `web/`). Push to `main` deploys. Public Convex URLs are defaults in `web/next.config.ts`.

**Child name:** the parent desk field can be cleared. Save writes an empty `settings.childName` so the next pebble turn is told not to use a personal name, even if older History still mentions one. The kid can also say “my name is …” or “don’t call me that” — Convex updates the same setting (1–2 word names; blocked names are refused) and a **Note** shows in History.

**Flags (v1, in-app only):** if the kid asks a real-world grown-up question (health, strangers, passwords, self-harm, adult topics), Convex flags that turn. Parent History shows a badge and an unread count; **Mark flags seen** clears it. The pebble still only hears WAV + transcript/reply — nothing about the flag. Auto-pause on flag is a Settings toggle, **off by default**. Manual pause is always available. Email/push is v2.

Create a parent account, add a pebble, copy the one-time `pb_…` token. Prefer USB provision over pasting onto the round screen:

```bash
python3 scripts/provision-pebble.py   # adds this SSID; keeps any already saved (up to 16)
```

Optional compile-time copy: `pebble/secrets.h` (gitignored). Template: `pebble/secrets.example.h`.

## Pebble — update firmware

**Normal path is OTA** (Wi-Fi, status on the round screen). USB ROM flash is **brick recovery** and the first image; the app is not running then, so the screen cannot show a live percent.

```bash
# build
cd pebble
/tmp/piovenv/bin/pio run -e esp32s3_175c

# publish to Convex, then ask the pebble to download
/tmp/espvenv/bin/python ../scripts/publish-firmware.py   # uses web/.env.local; do not ask for the secret
/tmp/espvenv/bin/python ../scripts/ota-pebble.py --port /dev/ttyACM0
```

Bump `-DFW_VERSION` in `pebble/platformio.ini` so devices on an older build auto-check on boot. `OTA FORCE` rewrites the other slot even if the version matches.

### USB recovery (black screen, no Wi-Fi, first flash)

**Do not** `pio run -t upload` on this board. USB-JTAG dies and a half-written app blacks the screen. The AMOLED stays frozen/black until the ROM write of `firmware.bin` @ `0x10000` is complete.

```bash
/tmp/espvenv/bin/python ../scripts/flash-pebble.py --port /dev/ttyACM0
```

App-only also resets **otadata** so the USB image at `ota_0` boots even if a previous OTA left the chip on `ota_1`.

If the port drops mid-write:

1. Kill the flasher (do not keep retrying in the same process — EPROTO leaks the exclusive lock).
2. Wait for CDC: `ls /dev/ttyACM*` (often comes back as `ttyACM1`).
3. `pkexec chmod a+rw /dev/ttyACM0` (or ACM1).
4. Resume at the **failed** address printed in the log:

```bash
/tmp/espvenv/bin/python scripts/flash-pebble.py --port /dev/ttyACM0 --from-addr 0x0fa000
```

Recovery (bootloader too): add `--full`. Factory restore: `./scripts/restore-factory.sh /dev/ttyACM0`.

## Restore stock

```bash
./scripts/restore-factory.sh /dev/ttyACM0
```
