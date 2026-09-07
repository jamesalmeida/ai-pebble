# Pebble UI gallery

[Open the living gallery](index.html) · [Original September 6 design](snapshots/2026-09-06/index.html)

This is permanent product documentation, not a temporary mockup. James requested that the examples remain in the repository after implementation so they can guide future tweaks and other UI work.

## Status

| Examples | Status |
| --- | --- |
| Settings home, Sound, Display, Sleep, Device | Implemented/published in firmware 41; appearance approved by James; detailed device checks not reported |
| Startup A: Ignition / B: Halo / C: Constellation | Ignition preferred by James, revised without the working wordmark; alternatives retained; gallery-only |
| Idle, listening, thinking orbital animations | Future concepts; not enabled in firmware 41 |
| Larger left-aligned reply | Future concept; firmware 41 keeps the working reply UI |

The gallery uses sample values, not live device state. The settings renderer is shared with firmware. Animation and reply helpers are compiled by the host renderer for previews; firmware 41 does not call them. A preview does not establish actual display frame rate, touch behavior, audio quality, or current draw.

## Updating the gallery

1. Edit the relevant drawing helpers in `pebble/include/ui_draw.h`; keep concept code separate from functions called by firmware.
2. Run `python3 scripts/preview-pebble-ui.py` from the repo root (C++17 and Pillow required). It updates the stills, GIFs and overview; it does not change the HTML or dated snapshots.
3. Update `index.html` labels and this status table as features move from concept to candidate to hardware-validated release.
4. Before a major visual revision, preserve the existing HTML and images together in a new dated `snapshots/` directory. Keep previous snapshots intact. The HTML must remain self-contained relative to that directory.
5. Commit the gallery, renderer, affected firmware and agent/user documentation together as appropriate. Do not remove examples after their features ship.

`snapshots/2026-09-06` preserves the first reviewed design. Font source, license and regeneration notes are in [`pebble/assets/fonts`](../../pebble/assets/fonts/README.md). Host checks and build commands are in [`pebble/README.md`](../../pebble/README.md).

## Startup exploration

[Compare the three startup concepts](index.html#startup). The current firmware displays “wifi” and then the attempted network name in `connectWifi()` before audio/touch initialization and the existing boot OTA check. These examples explore replacing that visual sequence, not changing connection behavior. The gallery models readiness after 1.28 seconds solely to show the transition; actual readiness must come from device state, with no minimum splash duration or fake progress. Connection failures must not display Ready.

Startup drawing code is isolated in `pebble/tests/ui_startup_concepts.h`, included only by the host renderer. The generator preserves existing screenshots and dated snapshots, adding three GIFs, startup/ready stills and `startup-overview.png`. Firmware stays 41 until James reviews a direction.

**Latest revision:** James prefers Ignition and requested removal of “pebble” because it is only a working title. Ignition now shows the core and Starting up / Hold to talk only. [Original startup examples](snapshots/2026-09-06-startup-v1/index.html) remain archived; firmware is still 41.
