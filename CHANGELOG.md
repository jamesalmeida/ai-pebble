# Changelog

User-facing changes to the pebble firmware, the parent desk and the AI Pebble iOS app.
Newest first. Firmware detail, install paths and device verification status live in
`README.md` and `AGENTS.md`.

## Unreleased

### Added

- AI Pebble iOS app: a **Talk** tab that talks to a pebble from the phone as that pebble — same conversation for the day, memories, names, voice, pause and quiet hours — with the ribbon orb following the mic and the speaker. Those turns show "In the app" in History (2026.11.12.1).
- Settings → **Orb theme**: eight example ribbon themes with colour order, motion sliders and saved themes. Picking or editing one also puts it on the selected pebble, over Bluetooth if it is awake or with its next reply (app 2026.11.12.2, firmware 59).
- The app's History follows new messages in an open conversation, and screens 600 pt or wider show the conversation list in a side bar (2026.11.5.2).
- Manage pebbles, and delete a pebble, in the app and the parent desk. Deleting removes its History, memories, saved Wi-Fi and latency rows (2026.10.31.2).
- AI Pebble iOS app, phase 1: sign in with the parent account, pick a pebble, read History with unread flags and mark them seen, see build info, sign out. First TestFlight build **1.0 (2026.10.30.1)** uploaded on 2026-10-30.
- Parent desk Settings: a voice engine picker (provider, model, voice) limited to providers with a key, including OpenAI Realtime next to xAI Grok Voice.
- Latency cards now say which engine answered a turn.

### Changed

- Firmware 60: the ribbon keeps moving while a reply plays and the whole reply shows when it finishes; a 16 s playback buffer (was 2 s), microphone gain 33 dB (was 37.5 dB, which clipped loud speech), 160 MHz on still screens, and diagnostics for speaker underruns, clipping and the memory TLS needs. Serial `TALKRIB 0` brings back the firmware 59 live text; `MICGAIN <dB>` tries another gain.
- Firmware 59: the ribbon orb on idle, listening and thinking, the reply text centred while it speaks, and the Prism power-on; themes reach the puck over Bluetooth or with its next reply.
- Firmware 58: Device → Bluetooth shows a pairing code only once a phone asks, and brightness, volume, network order and deleting a network reach the puck from the phone while its screen is on. The last reply survives a restart.
- Firmware 57: add a Wi-Fi network from the app over Bluetooth, so the password goes straight to the puck and never reaches the server.
- Firmware 56: the question upload is compressed about 4x, and a dead connection reaches tap-to-retry in about 8 s instead of about 20 s.
- Firmware 55: one automatic retry, tap-to-retry resends the same question, charging shows the battery % every minute, and reply text uses plain punctuation.
- Firmware 54: 100% volume matches the old 80% loudness (+6 dB); the response timer reports each stage of a turn in the Latency log.
- Firmware 53: 100% volume is the loudest clean level instead of adding up to +32 dB, and a paused pebble or quiet hours shows **paused** / **quiet time** instead of red `net?`.
- App 2026.11.14.1: the voice friend no longer introduces itself on every reply; the name is only used when the child asks who it is.
- Faster replies: one intake query for thread recap and memory facts instead of three serial queries, xAI session setup sent in a single batch on socket open, and per-stage timing marks for each speech-to-speech turn.
- Firmware 52: Device Wi-Fi shows the actual connected network only after it has an IP, otherwise Not connected with Searching or Trying progress, and offers one bounded Retry saved networks pass.
- Firmware 51: startup away from home finishes and tries saved networks instead of trapping a configured puck on the pink USB setup screen; pink USB is reserved for missing setup information.
- Firmware 50: saved Wi-Fi priority order, applied on the puck's next connection.
- Firmware 49: up to 16 saved networks, with a bounded fallback pass after wake or an awake connection loss; the parent desk shows the last reported snapshot.

### Fixed

- Firmware 60: pressing BOOT while a reply plays stops the voice and keeps the answer — the full text shows and Replay plays all of it; before audio starts it still cancels. Buttons answer straight away after a reply.
- Firmware 58: a brightness change from another task no longer panics the display driver, and a linked phone is no longer asked to pair on every reconnect.
- App: saving a setting no longer reports a false "Couldn't save"; a save that fails on the network retries once.
- App 2026.11.14.1: the iPhone Duo side bar fills its column, and a partly open hinge splits the screen evenly in book posture.
- Firmware 48: a stalled upload no longer fails on the old shared 400 ms timeout; it has its own two-second no-progress budget and never resends a question automatically.
