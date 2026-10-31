# Changelog

User-facing changes to the pebble firmware, the parent desk and the AI Pebble iOS app.
Newest first. Firmware detail, install paths and device verification status live in
`README.md` and `AGENTS.md`.

## Unreleased

### Added

- AI Pebble iOS app, phase 1: sign in with the parent account, pick a pebble, read History with unread flags and mark them seen, see build info, sign out. First TestFlight build **1.0 (2026.10.30.1)** uploaded on 2026-10-30.
- Parent desk Settings: a voice engine picker (provider, model, voice) limited to providers with a key, including OpenAI Realtime next to xAI Grok Voice.
- Latency cards now say which engine answered a turn.

### Changed

- Faster replies: one intake query for thread recap and memory facts instead of three serial queries, xAI session setup sent in a single batch on socket open, and per-stage timing marks for each speech-to-speech turn.
- Firmware 52: Device Wi-Fi shows the actual connected network only after it has an IP, otherwise Not connected with Searching or Trying progress, and offers one bounded Retry saved networks pass.
- Firmware 51: startup away from home finishes and tries saved networks instead of trapping a configured puck on the pink USB setup screen; pink USB is reserved for missing setup information.
- Firmware 50: saved Wi-Fi priority order, applied on the puck's next connection.
- Firmware 49: up to 16 saved networks, with a bounded fallback pass after wake or an awake connection loss; the parent desk shows the last reported snapshot.

### Fixed

- Firmware 48: a stalled upload no longer fails on the old shared 400 ms timeout; it has its own two-second no-progress budget and never resends a question automatically.
