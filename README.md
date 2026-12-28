# grok-pebble

**Firmware 64 — hardware-verified 42+ FPS liquid-glass UI (USB-profiled on ESP32-S3):** profiled directly on the Waveshare 1.75C over USB and boosted real Idle (voice wave + chromatic bezel) throughput from 12 FPS on fw 63 to **42 real wall-clock FPS (`44 est_fps`)** at rock-solid 40 MHz QSPI (and ~60 FPS on Reply). Key upgrades: `-O3` leaf render kernels, fixed-point `prepareFrame` with a pre-baked `128×64` big-endian polar bezel texture in internal SRAM, exact per-scanline chord bounds with zero-branch bezel/wave loops, Xtensa LX7 PIE 128-bit SIMD wave accumulation (`ui_glass_simd.h`), 2D greedy dirty-tile rectangle merging (`ui_dirty.h`), and lock-free overlapped polling-DMA in `pebble_qspi.h`. `VER` now reports `wall_fps`, `est_fps`, `prep_us`, `avg_render_us`, and `avg_flush_us`. Install via **BOOT+PWR → Device → Firmware → Check for updates → Yes** (no iOS update needed).

**Firmware 63 — zero-PSRAM liquid-glass hot path + true overlapped async QSPI DMA:** eliminates the firmware 62 FPS bottlenecks on ESP32-S3 (`rot 90` 932-byte-stride PSRAM write thrashing, PSRAM-resident per-frame LUTs, per-pixel empty-background reads, and blocking per-span DMA waits). Live animations now render directly in CO5300 native scanline order into internal-SRAM big-endian RGB565 DMA ping-pong buffers while QSPI DMA streams the previous span in parallel, with all LUTs in internal SRAM (`GlassHot`) and `VER` reporting `est_fps` and microsecond render/flush timings. Install via **BOOT+PWR → Device → Firmware → Check for updates → Yes** (no iOS update needed).

**Firmware 62 — 30–60 FPS liquid-glass UI, async QSPI DMA, Xtensa PIE SIMD, and live bezel around replies (iOS `2026.12.27.1`):** replaces the blocking 2 KB polling QSPI flush with a custom two-buffer 16 KB async ping-pong DMA driver (`pebble_qspi.h`) and Xtensa LX7 128-bit PIE SIMD assembly (`ui_glass_simd.h`) paired with a 16×16 even-aligned 2D dirty-tile scheduler (`ui_dirty.h`). Every awake face—Idle, Listening, Thinking, Talking, and the finished Reply screen—now runs a smooth **chromatic glass bezel ring** synced to your Orb theme (`ui_glass.h`), with crisp **4-bit antialiased typography**, an expanding **RGB-dispersed refractive glass shockwave** when a reply reveals, and crimson cancel glow feedback. Verified bit-for-bit against a persistent-GRAM CO5300 host simulator (`scripts/sim-glass.py`). Install via **BOOT+PWR → Device → Firmware → Check for updates → Yes**; USB `VER` prints `OK glass frames ... avg_render_us ... avg_flush_us ... avg_dirty_pct ...`. iOS `2026.12.27.1` adds the matching animated chromatic glass bezel, shockwave ripple, and emerald/crimson state cues to `GlassOrb` on the Talk and Orb theme screens.

**Firmware 61 — faster turns, verified TLS, experimental idle preconnect, and USB test tools:** while you hold BOOT to ask a question, the pebble now opens its secure connection to Convex in the background (#104) so the ~0.7–0.85 s TLS handshake finishes before you release. All HTTPS calls (voice, latency, and OTA) now verify the server certificate against ESP-IDF's Mozilla CA bundle instead of skipping checks (#129). An experimental **Admin → Idle TLS preconnect** toggle in the web desk and iOS app (`2026.12.25.1`, off by default, #148) lets you test keeping a warm TLS connection while awake and idle (syncs over Bluetooth when linked or on the next reply; turns off in sleep). Also adds a 15 s Wi-Fi DHCP grace window for slow routers (#151), idle-only USB `SCREENSHOT` (`scripts/screenshot-pebble.py`, #149), and offline `PLAYTEST` / `PLAYTEST burst` audio + Talking ribbon stress tests (#150).

**Firmware 60 — the ribbon keeps moving while it talks (tested on the puck 2026-11-13):** while a reply plays, the ribbon moves with the reply's voice, and the whole reply text shows once it has finished speaking. If the speaker ever runs short of sound while the ribbon is drawing, that reply switches to the firmware 59 live text instead. Pressing BOOT while it speaks now stops the voice but keeps the answer: the full text shows and Replay plays all of it (before it starts speaking, BOOT still cancels). Buttons answer straight away after a reply (the debug timing report no longer blocks them). Replies get a 16 s playback buffer (was 2 s), the microphone gain is 33 dB (was 37.5, which clipped loud speech), the processor drops to 160 MHz on still screens, and new diagnostics show speaker underruns, how much of the last recording clipped, and the memory TLS needs. Serial `TALKRIB 0` brings back the firmware 59 text while it speaks; `MICGAIN <dB>` tries another microphone gain. Issues #139–#144.

**Firmware 59 — the ribbon orb:** the puck now shows the coloured ribbon from the gallery while idle, listening (it follows your voice) and thinking. While a reply plays the ribbon stops and the reply text shows instead, centred and scrollable afterwards. Power-on uses the Prism startup: a white line that splits into the theme's colours once the pebble is ready. Pick a theme in the iOS app (**Settings → Orb theme**, app 2026.11.12.2): it reaches the puck right away over Bluetooth if it's awake, otherwise with its next reply. The app's orb now sits in a glass sphere.

**Firmware 56 — faster on weak Wi-Fi:** the pebble now sends your question compressed (about 4x smaller), so a weak connection spends a quarter of the time uploading. When the network really is down, the red **tap to try again** screen comes in roughly 8 s instead of about 20 s. For best results keep the pebble where Wi-Fi is stronger than about -70 dBm (shown on the parent desk latency cards with the response timer on).

**Firmware 55 — fewer `net?` dead ends:** if a question can't reach the server (Wi-Fi or secure connection failed), the pebble rejoins Wi-Fi and tries once more by itself. If it still fails, the red screen shows **tap to try again**; tapping resends the same question (no need to ask again), and pressing BOOT starts a new one. While charging asleep, the battery % now updates every minute instead of jumping after wake. Reply text uses plain punctuation, so "I'm" no longer shows junk characters.

**Firmware 54 — volume + speed diagnostics:** 100% volume is back to the old 80% loudness (+6 dB), still well below the old 100% (+32 dB) that distorted. With **Admin: response timer** on, each reply now reports where the pebble spent its time (Wi-Fi, secure connection, upload, waiting for the reply, first audio) in the Latency log.

**Firmware 53 — clean volume, pause screen, smoother speech:** 100% volume is now the loudest *clean* level (older firmware added up to +32 dB of digital boost and clipped above ~75%); low settings are louder than before. A paused pebble or quiet hours shows **paused** / **quiet time** instead of red `net?`. The screen stays still while a reply plays (the moving talking animation is off for now to keep audio smooth). Install: **BOOT+PWR → Device → Firmware → Check for updates → Yes**.

**Firmware58 — instant changes from your iPhone:** link once: open **BOOT+PWR → Device → Bluetooth** on the puck, then **Settings → Link over Bluetooth** in the app and enter the code. After that brightness, volume, network order and deleting a network reach the puck right away while its screen is on, and when it next wakes otherwise. In **Saved Wi-Fi networks**, hold a network and drag it, or swipe left to delete it. The puck holds up to 16 and always keeps at least one. Bluetooth is off during questions, replies, updates and sleep.

**Firmware57 — add Wi-Fi from your iPhone:** on the puck open **BOOT+PWR → Device → Bluetooth** (named Add Wi-Fi in firmware 57). In the AI Pebble app open **Settings → Saved Wi-Fi networks → Add a network**, pick the pebble, enter the code from its screen, then type the network name and password. The password goes straight to the puck over Bluetooth and never reaches our servers, and this works while the puck is offline. If it's already on a working network it saves the new one and stays connected; otherwise it tries the new network and tells the app what happened. For an iPhone hotspot, turn on **Allow Others to Join** and **Maximize Compatibility** and keep the Personal Hotspot screen open. [Screen examples](docs/ui-preview/index.html#add-wifi).

**Firmware52 — Wi-Fi status and retry:** **BOOT+PWR → Device** shows the actual connected network only after it has an IP; otherwise it says **Not connected**, with Searching or Trying progress. Tap **Retry saved networks** for one scan and a bounded connection pass. Saved networks seen in the scan are tried first, in their saved priority; unseen/hidden networks follow. This does not reorder saved networks or interrupt a working connection. It stops after the pass, cancels scanning for sleep/hold-to-talk, and never scans periodically. For an iPhone hotspot, keep Personal Hotspot settings open and enable Maximize Compatibility if it is not visible. [Apple’s connection instructions](https://support.apple.com/en-ie/111785). [Device screen examples](docs/ui-preview/index.html#device-wifi).

**Firmware51 — startup away from home:** previously, failure to connect during startup trapped an already-configured puck on the pink USB setup screen. Firmware51 finishes startup and tries saved networks, keeping settings and sleep/wake usable offline. Enable a saved hotspot, then sleep/wake or hold to talk to retry if the first pass has finished. Pink USB is now reserved for missing setup information. Saved networks and priority are preserved. Recovery from the old USB trap can use an app-only USB update without erasing settings.

**Wi-Fi priority / firmware 50:** in the parent desk’s **Saved Wi-Fi networks**, drag the handles (or use ↑/↓) to put your preferred network first. Changes save automatically. Install firmware50 through **BOOT+PWR → Device → Firmware → Check for updates → Yes**. Once on50, check for updates to apply a saved order; check again to confirm it in the desk. The puck tries the highest-priority available saved network on its next connection. It keeps a working connection until it disconnects; changing priority does not interrupt a reply. Your order survives sleep and restarts. New USB-added networks go last; refreshing a password keeps its position. At16 networks, remove one before adding another. No extra device polling or voice-request work. Hardware switching checks remain pending.

**Saved Wi-Fi / firmware 49 (published; device checks pending):** the puck keeps up to **16** networks; adding your iPhone hotspot keeps home Wi-Fi. Startup tries saved networks. Firmware49 adds a bounded fallback pass after wake or an awake connection loss, without switching away from a working connection. The parent desk’s **Saved Wi-Fi networks** card shows the names reported by the puck, report time, and its connection at that time. Passwords stay on the puck. On49, refresh the card via **BOOT+PWR → Device → Firmware → Check for updates**; startup checks also report. It is a snapshot, not live status, and adds no voice-request work or sleep polling.

To add a network over USB (no phone needed), run `scripts/provision-pebble.py --wifi-only --port /dev/cu.usbmodem1101` with a Python environment containing pyserial (use the actual port on your computer). Enter the SSID and password locally. Existing networks and device identity are retained; the oldest entry is replaced only if all16 slots are occupied. For iPhone Personal Hotspot enable **Allow Others to Join** and **Maximize Compatibility** (2.4GHz), and keep the hotspot settings screen open for initial connection. The puck cannot turn on Apple’s Instant Hotspot remotely. [Apple’s hotspot instructions](https://support.apple.com/en-euro/111785).


**Firmware 48 upload repair (published; initial user test successful):** a `net?` can occur even with Wi-Fi connected if sending the recorded question stalls. Firmware 48 replaces the upload's shared 400 ms timeout with a separate two-second no-progress budget and checks BOOT cancellation between nonblocking writes. Successful writes proceed immediately; it never automatically resends a question. Audio buffering/playback, Talking motion, and Wi-Fi-off sleep are unchanged. Install through **BOOT+PWR → Device → Firmware → Check for updates → Yes** to install firmware 48. After using OTA, James reports that questions seem to work again. Longer-term reliability and post-sleep checks remain pending.

Kid-friendly Grok voice pebble for the **Waveshare ESP32-S3-Touch-AMOLED-1.75C**.

**Firmware 47 — full Talking animation (published):** the outer orbit now keeps moving with the center waveform during speech. Small changed tiles replace the intentional outer freeze, with short batches that yield to audio. First-audio buffering and cold sleep are unchanged. [Updated UI examples](docs/ui-preview/index.html#talking) preserve the earlier versions. Hardware motion, audio clarity and battery checks remain open. Install via **BOOT+PWR → Device → Firmware → Check for updates → Yes**.

**Firmware 46 — centered continuous orbits and voice waveforms (published):** Idle, Listening and Thinking now share the approved complete orbit with smoothly changing speed. Listening fades in center waveforms; Thinking fades them out. Startup alone shrinks into the core before opening into Idle, without delaying recording. All artwork and the update progress ring are centered, with captions lower. [Interactive design and firmware examples](docs/ui-preview/index.html#states) remain permanent docs with earlier versions archived.

Talking uses the same waveform inside a still outer orbit, in small display strips only after audio has started and enough PCM is queued. Display work over 6 ms disables motion for the turn. This preserves audio priority; hardware speed, clarity and battery checks remain necessary. Install through **BOOT+PWR → Device → Firmware → Check for updates**. Published status and verification details are in `AGENTS.md`.

**Firmware 45 — talking pulse (published for device testing):** a small cyan pulse and Speaking label appear during live replies when audio has started and the buffer has spare data. [Talking example](docs/ui-preview/index.html#talking). The outer artwork stays still; motion pauses when audio reserve is low. No extra startup buffering, full-screen live redraw or PCM-worker graphics. This approach limits display work, but audio quality, response speed and battery impact still need device checks against 44.

**Firmware 44 — idle, listening and thinking (published):** the [orbital designs from the gallery](docs/ui-preview/snapshots/2026-09-06-before-transitions/index.html#states) now run on the device: slow cyan/blue ribbons on idle, active motion while listening, and sweeping arcs while thinking. Idle refreshes less often to limit awake work; unfinished frames stop on state changes. Live unmuted playback still freezes the display, and cold Wi-Fi-off sleep is preserved. The debug timer sits above the artwork. Actual smoothness, audio latency and battery life still need device checks; the larger reply design remains for later.

**Firmware 43 — update screen (published):** the OTA 0–100% screen now matches Settings: black background, smooth text and a cyan progress ring, with matching Checking, Restarting and interruption states. [See all update examples](docs/ui-preview/index.html#update) in the permanent gallery. Startup frame pacing also accounts for drawing time to remove an avoidable delay; device smoothness is still to be checked. Installation of 43 from 42 uses the old screen; the new screen is used by 43 for subsequent updates.

**Firmware 42 — Ignition startup (published):** cyan sparks gather into a luminous core on true black, with no working-title wordmark. It runs during cold power-on setup and hands over to the existing idle screen as soon as setup finishes; no minimum splash wait or startup sound. Light-sleep wake still restores the previous face. [Permanent startup gallery](docs/ui-preview/index.html#startup) retains the alternatives and illustrative ready treatment for future tweaks. Build/download verification and device status are in `AGENTS.md`.

**Firmware 41 — settings first (published):** true-black settings, smooth readable text, four focused categories, large controls, and a separate back arrow. [Animated preview](docs/ui-preview/index.html) · [Screen overview](docs/ui-preview/overview.png). The gallery is permanent repository documentation, with a [dated snapshot](docs/ui-preview/snapshots/2026-09-06/index.html) for future comparisons. Settings, Ignition startup and orbital states are implemented; the larger reply is a future concept. These are host renders, not hardware captures.

Press **BOOT+PWR** for settings. The separate back arrow returns to settings home, then to the previous face. Empty space and swipes do not change settings.

| Category | Controls |
| --- | --- |
| Sound | Volume −/+; tap Mute On/Off |
| Display | Brightness −/+; tap Rotation to cycle 0°/90°/180°/270°/Auto |
| Sleep | −/+ selects off, 30s, 1m, 2m, 5m, 10m, 15m |
| Device | Wi-Fi name; tap Firmware for updates and retained diagnostics |

Firmware 41 changes settings only. The working animations, reply display, response timer, audio, cancellation, network behavior and Wi-Fi-off light sleep are preserved. No new network calls, persistent settings or sleep polling. The larger reply and futuristic animations remain in the gallery for later iterations.

**Install from firmware 40 or older:** **BOOT+PWR → fw → Check for updates → Yes**. From 41 onward, the path is **BOOT+PWR → Device → Firmware → Check for updates**. Settings appearance is approved; detailed controls and firmware 42 startup hardware validation remain open under [#102](https://github.com/jamesalmeida/grok-pebble/issues/102). The prior post-40 reports were three clean questions plus successful post-sleep and longer-story tests; this is the audio baseline, not proof of the earlier failure's cause.

**Diagnostics without USB:** **Device → Firmware** shows `last fail`, Wi-Fi/TLS/send/header/total timings and HTTP code. The retained failure survives successful retries and light sleep, but clears on restart. `last play wait`, `q` and `zero` describe the latest audible playback's software-buffer wait, high-water bytes and I2S write-0 count; they can belong to a different turn from the failure and are not physical DMA-underrun measurements. Reopen Firmware after checking for updates to return to diagnostics. See [firmware notes](pebble/README.md).

Hold **BOOT** to talk, release to send, hear Grok answer. The last reply stays on the round screen. Swipe up or down if the story is taller than the glass. The bottom control is a **round** button: **Stop** during local Replay and **Replay** (play triangle) when the last reply is sitting idle (played from the pebble, no extra network call). Hold so the text is upright — **BOOT/PWR should sit at the top** (firmware `rot=1`, 90° clockwise from the panel’s native picture), or set **Auto** in on-device settings so the puck snaps to the nearest of those four orientations. Tap BOOT to park on idle; tap again to bring that reply back (same thread). Hold from idle without restoring starts a **new** thread. During Thinking (after you let go), press BOOT again to cancel that send — no reply plays; hold again to retry. A canceled turn may still show in parent History if the server already finished. Short-tap **PWR** to sleep (fw 24 light-sleeps the MCU; tap PWR again or **short BOOT** to wake — **fw 32 / #96** does not wake on a glass tap). Press **BOOT+PWR** together for on-device settings (rotate, mute, **brightness**, **volume**, **idle** auto-sleep, **battery** percent, **firmware** check / OTA). After a few minutes awake with no touch or button (default **5 minutes**; presets **30s / 1m / 2m / 5m / 10m / 15m / off**) the puck takes the same short-PWR sleep. Long-hold PWR still powers off. Parents see History grouped by those threads — a short title when one exists, and always the time. iOS comes later against the same Convex backend.

Stock ESP-Brookesia is replaced. Restore from `factory-firmware/`.

## AI Pebble iOS app

The native iOS companion (#111) lives in `ios/`: sign in with the same parent account as the web desk, pick a pebble, read History with unread flags and mark them seen, see build info, and sign out. Phase 1 is on TestFlight as **1.0 (2026.10.30.1)** (App Store Connect Apple ID 6829080121). Since 2026.11.12.1 the **Talk** tab lets you talk to a pebble from the phone: it speaks as the selected pebble (same conversation for the day, memories, names, voice, pause and quiet hours), so you can switch between the app and the puck. Those questions show "In the app" in History. Settings → **Orb theme** picks or saves the ribbon orb's colours and motion; since 2026.11.12.2 picking or editing one also puts it on the selected pebble (firmware 59). Saved themes stay on that phone or iPad. APNs flag push (replacing email for #55) and streamed upload follow. Setup and the per-release steps are in `ios/docs/TESTFLIGHT-RELEASE.md`; the app's own notes are in `ios/README.md`. User-facing copy says **AI Pebble**; the repository keeps its `grok-pebble` name.

Hardware, USB-JTAG flash, and toolchain quirks: **`AGENTS.md`**. Update that file in the **same change** as firmware or app work (and this README if a human needs it). Do that before compacting a long session.

**Latency** and **battery life** are both top priorities (small cell). A slow pebble will not get used; a dead one will not either. Short-PWR standby must not leave the glass or Wi-Fi hot. Parent desk / Convex must not invent chatty device polling that keeps the puck awake. Details: `AGENTS.md` **Latency** and **Battery life**.

## Measure live audio delivery

[September 6 investigation results](docs/audio-investigation-2026-09-06.md): three laptop responses began delivering audio in 1.97–3.03 s, with 0–47 ms of modeled supply starvation. These do not establish real puck playback quality. Later post-40 hardware feedback was clean; long-term reliability remains unmeasured.

`scripts/probe-utter-stream.py` sends one supplied **16 kHz mono PCM16 WAV** to the configured backend using `pebble/secrets.h`. It creates a diagnostic History thread. It reports request-to-first-audio-frame time and estimates whether an ideal player starting at the firmware's 3200-byte watermark would run out of audio. It does not change the pebble, firmware version, or sleep behavior. A clean laptop trace does not prove clean ESP32 playback; compare it with fw 39's serial `utter stream` and `utter timing` lines.

```sh
python3 scripts/probe-utter-stream.py /tmp/question.wav --trace-out /tmp/utter-trace.json
python3 scripts/probe-utter-stream.py --analyze /tmp/utter-trace.json
python3 -m unittest discover -s scripts/tests -v
```

Captures must use new paths outside the repository. Traces contain timing and byte counts, not transcripts or credentials. Add `--audio-out /tmp/utter-response.wav` to save a private response for listening. On a Mac whose Python lacks its default CA bundle, prefix the probe command with `SSL_CERT_FILE=/etc/ssl/cert.pem`; certificate verification stays enabled. Each invocation makes one real request; this is not a device heartbeat. `model_empty_*` estimates delivery starvation without ESP scheduling or DMA, and `hindsight_extra_start_ms` is an observation about that trace, not a proposed startup delay.

## Stack

| Piece | Choice | Why |
| --- | --- | --- |
| Pebble | Arduino / PlatformIO on ESP32-S3 | Waveshare’s 1.75C examples, PSRAM WAV buffer |
| Parent web | Next.js on **Vercel** (GSV team) | Git-linked `web/` root. Pebble still talks to Convex, not Vercel. |
| Database + API | **Convex** | Devices, settings, transcripts, parent accounts. Pebble POSTs WAV here. |
| Voice | xAI Grok Voice (`grok-voice-latest`) by default; the parent desk can pick another engine, including OpenAI Realtime, when that provider's key is set | Speech-to-speech over WebSocket from Convex. Fallback: STT → chat → TTS. |

The xAI key lives in **Convex env** (`XAI_API_KEY` on the **dev** deployment), never on the toy and never in the Next.js bundle.

```
pebble --HTTPS WAV + X-Pebble-Stream--> Convex HTTP /v1/utter --realtime S2S--> api.x.ai
                         |  (stream + mute are the product; fw 16 always sends the flag)
                         +-- tables: devices, settings, threads, messages, memories, firmware, deskPins, latencySamples
                         |
Next.js / iOS  <---------+  (parent login, history, pause)
```

## Layout

| Path | What |
| --- | --- |
| `factory-firmware/` | Stock recovery image |
| `pebble/` | ESP32 firmware |
| `web/` | Next.js + Convex |
| `ios/` | **AI Pebble** iOS app (parent portal; kid mode later). See `ios/README.md` |
| `scripts/` | Flash, provision, restore, host test tools (`probe-utter-stream.py`, `screenshot-pebble.py`) |

## After cloning / new machine

**Resuming:** firmware **41** contains the settings refresh and fw 40 retained diagnostics, preserving the fw 39 audio/sleep implementation. Start with the [current agent handoff](AGENTS.md#handoff-2026-09-06) for publish status, device feedback, and private backup locations. [Firmware notes](pebble/README.md) contain test commands. Local `/tmp` tool environments and private OTA backups do not follow a clone.

A **git clone is not enough**. Two files never ship in the repo. Without them, Convex push / firmware publish / OTA fail, and a real pebble builds with placeholder Wi-Fi and token (pink `usb` face, broken join). Copy them from another trusted machine or from Convex env — **do not invent secrets and do not commit them**.

Flash, OTA, and USB-JTAG details: **`AGENTS.md`**.

### `web/.env.local` (gitignored)

```bash
cp web/.env.example web/.env.local
```

The example already has the public Convex URLs. Then add (or confirm `npx convex` wrote):

| Key | Why |
| --- | --- |
| `NEXT_PUBLIC_CONVEX_URL` / `NEXT_PUBLIC_CONVEX_SITE_URL` | Already in `.env.example` (dev: `industrious-peacock-158`) |
| `CONVEX_DEPLOYMENT=dev:industrious-peacock-158` | After `npx convex` link/select for this project |
| `FIRMWARE_PUBLISH_SECRET` | **Same value** as Convex env on that deployment. Required for `scripts/publish-firmware.py`. Missing this blocks publish. |

`npx convex env get FIRMWARE_PUBLISH_SECRET` (from `web/`, after link) is the source of truth. Never paste the real secret into git, chat, or this README.

Flag notify (#55) is **Convex env** on the deployment (not Next / `.env.local`). **Leave `RESEND_API_KEY` and `FLAG_NOTIFY_FROM` unset; do not provision Resend.** Unset keys make `flagNotify` a no-op (log and skip). Parent alerts wait for **iOS push** via the future companion (Macs), not email or SMS. The async `runAfter` plumbing stays in the tree — do not delete it, and do not `convex env set` those two keys.

### `pebble/secrets.h` (gitignored)

```bash
cp pebble/secrets.example.h pebble/secrets.h
```

Fill real `WIFI_SSID` / `WIFI_PASSWORD`, `DEVICE_TOKEN` (`pb_…` from **Add pebble**), `CONVEX_SITE_URL` (`https://industrious-peacock-158.convex.site` on dev), and `FIRMWARE_HMAC_KEY` (**must match** Convex env `FIRMWARE_HMAC_KEY`).

Firmware `#include`s `secrets.h` when present, otherwise **`secrets.example.h`**. Building a real device from the example file alone is wrong — placeholder SSID/token leave the puck on pink `usb`.

## Web

Local Next + Convex need `web/.env.local` first (see **After cloning**). Then:

```bash
cd web
npm install
npx convex dev     # already using gsv / grok-pebble / industrious-peacock-158
npx convex env set XAI_API_KEY xai-...   # dev deployment only for now
npm run dev
```

Parent app: **https://grok-pebble.vercel.app** (Vercel team **GSV**, project **grok-pebble**, root directory `web/`). Push to `main` deploys. Public Convex URLs are defaults in `web/next.config.ts`.

On a phone the desk is locked at 1× (no pinch-zoom). Side padding is 32px plus the iPhone safe area. Text fields stay at **16px** so Safari does not zoom in when you tap them.

**Devices:** rename a pebble inline from the parent desk (pencil or click the selected chip). **Add pebble** opens a blank name field — there is no “Kitchen pebble” default. The one-time `pb_…` token is still shown once after you add a device.

**Desk PIN:** optional 4–6 digit lock on the parent website (phone left unlocked). Convex stores a PBKDF2-SHA256 hash for the signed-in account — never the PIN, never on the pebble. The desk locks when you leave the tab or after 2 minutes idle. **Sign out** still works on the lock screen. This does not change firmware or `/v1/utter`.

**Child name:** the parent desk field can be cleared. Save writes an empty `settings.childName` so the next pebble turn is told not to use a personal name, even if older History still mentions one. The kid can also say “my name is …” or “don’t call me that” — Convex updates the same setting (1–2 word names; blocked names are refused) and a **Note** shows in History.

**Friend's name:** the pebble's name is **Ara** unless the parent (or the kid, out loud) sets a different display name. That lives in Convex `settings.assistantName` on that device — not on the puck. It says the name only when the child asks who it is. It does not introduce itself or start a reply with the name. A blocked kid rename is refused and flagged for the parent; a normal rename just updates the field. The parent desk **System prompt** (and the iOS app, Settings → Admin → System prompt) is the same `settings.systemPrompt`, added to those voice instructions.

**Brightness and volume:** parent desk Settings has sliders (10% steps; glass 10–100, speaker 0–100). Values live in Convex and ride along on the next talk as META `brt` / `vol` (ints). The puck does not stay awake to poll — there is no heartbeat. On-device **bright** / **vol** rows still work locally (← → steppers on the glass). Firmware applies a desk change at the **start** of that utterance (before reply audio), not after it finishes.

**Response timer (admin/debug):** Settings has an **Admin: response timer** toggle, off by default. When on, the next talk includes META `"rtt": 1` so fw 35 paints time-to-first-audio on the glass from **PTT release** (not hold start). Off omits `rtt` (or sends `0`). **fw 31** then `POST /v1/latency` after first audio when that META `rtt` was 1 (same device token; `X-Pebble-T-First-Audio` plus `{ "tFirstAudioMs" }`) — not on the open `/v1/utter` stream, not before first audio, and not when the toggle/META `rtt` is off. **fw 34** echoes META `tid` on that POST (`X-Pebble-Turn-Id` + JSON `turnId`). Convex stores that only when the toggle is on (204 even when off), plus a server first-AUDIO mark. The admin Latency log pairs **Device (to ear)** (release→ear / first I2S) with **Server (first-byte)** (Convex request start → first AUDIO on the wire) on one card — they are different clocks, not two readings of the same wait. When the timer is on, META includes `"rtt": 1` and `"tid":"<opaque ≤32 chars>"` (minted once per talk; omit `tid` when off — never `turn` / `requestId`) so the two sides join by `turnId`. Missing `tid` still works (older samples). Off never logs. This does not add a device poll or slow the spoken reply.
**History titles:** after a successful turn, Convex may add a short 3–6 word title on that thread (kid-safe, topic only). Parent History shows the title first and keeps the timestamp underneath. Older threads without a title still look like today’s time-only list. Title generation runs after History is written — it does not delay puck audio.

**History search and export:** the parent desk History pane has a search box over thread titles and message text (that pebble only). **JSON** / **Text** downloads recent History — the same window the list shows — with an optional from/to date. Search and export stay on the website; they do not talk to the pebble or slow a kid’s turn.

**Favorites:** star an assistant reply in History and it shows under **Favorites** for that pebble. **Replay** speaks the saved text in the browser (same voice as Settings) — we do not keep the original audio. This stays on the website; it does not wake or ping the pebble.

**Flags:** if the kid asks a real-world grown-up question (health, strangers, passwords, self-harm, adult topics), Convex flags that turn. Parent History shows a badge and an unread count; **Mark flags seen** clears it. The pebble still only hears the spoken reply (streamed PCM, or a WAV wrap if it omitted `X-Pebble-Stream: 1`) — nothing about the flag. Auto-pause on flag is a Settings toggle, **off by default**. Manual pause is always available. A new unread flag does **not** email or SMS — leave Convex env `RESEND_API_KEY` and `FLAG_NOTIFY_FROM` **unset** (do not provision Resend) so notify stays a no-op. Parent alerts wait for **iOS push** in the companion (Macs). History still works.

**Quiet hours:** Settings can set one daily bedtime window (for example 8:00 PM–7:00 AM). Times are the clock on the pebble’s time zone (saved as `HH:MM` plus one IANA zone such as `America/Los_Angeles`). That same Time zone field is always on Settings — used for bedtime **and** so the voice friend knows “today.” The desk can propose this browser’s timezone; Save writes it. If unset, Convex uses `America/Los_Angeles`. While the window is on, Convex refuses `/v1/utter` with HTTP **423** `quiet hours` before any speech work — same idea as Pause, but scheduled. Pause still works on its own and does not get overwritten. There is no extra ping from the pebble. On-device “quiet” chrome is later firmware.

**What day is it:** each time the pebble talks, Convex adds a fresh local date/time line to the voice instructions (and the chat fallback) from that timezone. It is not a stale sentence in the system prompt.

**Firmware on the desk:** Devices and Settings show `On device: 31 · Latest: 31` (or `On device: unknown` until that pebble reports). Latest is the published OTA image. On-device is the compile-time `FW_VERSION` the puck sends as `X-Pebble-Firmware` on `/v1/utter` (fw 28+) — not a background poll. Older firmware has no version header.

**Memories:** the voice friend can `remember` a short stable fact (sibling name, pet, favorite color). Convex stores it per pebble, injects a compact **Known facts** list on the next `/v1/utter`, and caps the lot at about **2000 characters**. If the budget is full, it refuses out loud instead of dropping the oldest. Parents can **add**, list, and delete facts on the desk (add uses the same budget and safety checks). The kid can say “forget that” or “don’t remember X” to drop **one** fact — never the whole list. Child name and friend’s name stay their own settings — not memory rows. Passwords, addresses, school location, and health details are not stored.

**Streaming utter (#21):** product path is framed PCM (`application/x-pebble-utter-v1`) plus `X-Pebble-Mute: 1` to skip TTS / `AUDIO`. `X-Pebble-Stream: 1` is a soft landing flag — one puck, no long-term dual client. Omit Stream and Convex still runs the same turn, then wraps it as a full WAV + `X-Transcript` / `X-Reply`. Every utter also sends `X-Pebble-Firmware: <FW_VERSION>` (compile-time; GPA last-seen, no poll). Frame table: `AGENTS.md`. Hardware owns the puck-side parser.

**Longer replies (#1, Convex/web):** the voice friend can tell a short story when asked (not stuck at 1–2 sentences). Numbers and math in the reply are written as digits and symbols (`35 + 27 = 62`) so on-device karaoke stays simple. Convex restates that as a critical instruction and rewrites spoken operator words (`2026 plus 57 is 2083` → `2026 + 57 = 2083`) before karaoke / History. Streamed speech is soft-capped at about **60 seconds**. A full assembled WAV (legacy wrap / Convex `v.bytes()`) stays under about **30 seconds / 1 MB** and is truncated instead of failing. Swipe-to-scroll and the Stop/Replay control are firmware — Hardware’s track.

Create a parent account, add a pebble, copy the one-time `pb_…` token. Prefer USB provision over pasting onto the round screen:

```bash
python3 scripts/provision-pebble.py   # adds this SSID; keeps any already saved (up to 16)
```

A real device also needs compile-time `pebble/secrets.h` (not the example file). See **After cloning**.

## Pebble — update firmware

**Normal path is OTA** (Wi-Fi, status on the round screen). USB ROM flash is **brick recovery** and the first image; the app is not running then, so the screen cannot show a live percent.

Need both gitignored files first: real `pebble/secrets.h` (or the bin is placeholders) and `FIRMWARE_PUBLISH_SECRET` in `web/.env.local` (or publish exits). Flash/OTA steps: **`AGENTS.md`**.

```bash
# build (uses pebble/secrets.h if present, else secrets.example.h — do not ship the latter)
cd pebble
/tmp/piovenv/bin/pio run -e esp32s3_175c

# publish to Convex, then ask the pebble to download
# reads FIRMWARE_PUBLISH_SECRET from web/.env.local (same as Convex env). Do not ask for the secret.
/tmp/espvenv/bin/python ../scripts/publish-firmware.py
/tmp/espvenv/bin/python ../scripts/ota-pebble.py --port /dev/ttyACM0
```

Bump `-DFW_VERSION` in `pebble/platformio.ini` so devices on an older build auto-check on boot. `OTA FORCE` rewrites the other slot even if the version matches. **fw 13** added swipe-to-scroll and one Stop/Replay control for the last audio in PSRAM (up to ~60 s on the stream path). **fw 14** draws that control as a filled circle with a geometric stop square / play triangle (even scanline blits; no font glyphs). **fw 15** uses the same even-scanline discs for idle, listening, and thinking orbs (no more square beads). **fw 16** adds **Auto** as a fifth rotate mode (NVS `rot=4`): the QMI8658 accelerometer snaps the UI to 0/90/180/270 with hysteresis, and freezes that snap while you talk or while a reply is playing. **fw 17** retunes Auto’s `imuToNative` (90° CCW: `nx=-iy`, `ny=ix`) so the snap matches the aluminum case — fw 16 was one quadrant too far clockwise. **fw 18** adds a settings **battery** meter (AXP2101 percent + charging) and caps charge current at 200 mA. **fw 19** makes short PWR sleep/wake the glass; **BOOT+PWR** opens settings. **fw 20** makes the settings **fw** row a check pane (`GET /v1/firmware`) with Cancel/Yes discs when a newer image is published. **fw 21** shows dim charge chrome while the glass is asleep and the cell is charging; unplug or not-charging stays fully off. **fw 22** warns at ≤15% (`low` pill on idle / last-reply) and auto-sleeps at ≤5% when not charging (charging clears; hold-to-talk and long Replay are refused while critical; an in-flight OTA finishes or is skipped rather than sleeping mid-write). **fw 22** also replaces the asleep charge **disc** with the settings battery icon and % underneath (#69), and walks the displayed percent (EMA + slew + voltage rail) so the AXP gauge does not snap. **fw 23** adds on-device **brightness** and **volume** (NVS `brt` 10–100 default 70, `vol` 0–100 default 80) as settings rows. **fw 24** light-sleeps the MCU on short PWR (#72): no 50 Hz PEK busy-poll (AXP_IRQ is not a GPIO; PEK is latched INTSTS after a 200 ms timer / BOOT wake). Charge chrome while asleep updates on plug/unplug, not a continuous percent poll. **fw 25** applies optional utter META `brt`/`vol` (same ranges) to those NVS keys and the panel / speaker before the reply plays — no extra poll. Parent desk Settings can set the same values (`settings.brightness` / `settings.volume`). **fw 26** auto-sleeps after N minutes idle (NVS `idle`, default 5; settings row + serial `IDLE`; same light-sleep path as short PWR). **fw 27** wakes that sleep from short BOOT or a deliberate AMOLED tap (#61; CST9217 INT GPIO-wake; BOOT+PWR is still settings). **fw 32** drops the glass-tap wake (#96). **fw 28** puts ← → arrows on the on-device **bright** / **vol** / **idle** rows so a `60m` idle timeout can step back down (clamp, no wrap), and time-slews the on-glass battery % so a charge cannot count +1%/s to 100 (AXP % ignored on VBUS; unplug walks, no slam). **fw 29** always turns Wi-Fi off before light sleep (fw 28 left STA up and the puck rebooted after ~40–60 s), replaces idle minutes with presets **30s / 1m / 2m / 5m / 10m / 15m / off** (NVS `idleSec`), and makes settings rows larger and swipe-scrollable. **fw 30** waits for Wi-Fi after that sleep wake and buffers streamed PCM before the speaker starts so the first reply does not stutter; when META includes `rtt: 1` it also shows a time-to-first-audio clock on listen/think. **fw 31** reports that first-audio ms with `POST /v1/latency` after the stream (only when META `rtt` was 1). **fw 32** waits for a real IP after `WIFI_OFF` sleep (12 s + extra, TLS retry) and buffers ~400 ms before I2S — James: first speech felt ~40 s and stutter got worse. **fw 33** keeps `WIFI_OFF` sleep and starts the join on wake/hold in parallel; the POST waits **at most 2 s** for an IP (else `net?` quickly), starts I2S after ~100 ms of PCM, and stamps the on-glass / `POST /v1/latency` timer on the first successful I2S write (to-ear). **fw 35** starts that clock on **PTT release** (not hold-down) and resets idle auto-sleep when last-reply lands — no sleep at playback end. Desk **Server** first-audio is Convex request → first AUDIO scheduled — not puck-to-ear if Wi-Fi stalled. BOOT during Replay stays on last-reply; glass tap no longer wakes.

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

<!-- docs-synced-through: 3d2db30 (2026-12-26) -->
