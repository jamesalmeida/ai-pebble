# Pebble UI gallery

[Open the living gallery](index.html) · [Original September 6 design](snapshots/2026-09-06/index.html)

This is permanent product documentation, not a temporary mockup. James requested that the examples remain in the repository after implementation so they can guide future tweaks and other UI work.

## Status

| Examples | Status |
| --- | --- |
| Settings home, Sound, Display, Sleep, Device | Implemented/published in firmware 41; appearance approved by James; detailed device checks not reported |
| Startup A: Ignition | Approved without wordmark; implemented/published in firmware 42 for cold startup; hardware check pending |
| Startup B: Halo / C: Constellation | Retained alternatives; gallery-only |
| Idle, listening, thinking orbital animations | Future concepts; not enabled in firmware 42 |
| Larger left-aligned reply | Future concept; firmware 42 keeps the working reply UI |

The gallery uses sample values, not live device state. Settings and Ignition startup renderers are shared with firmware. Future idle/listening/thinking and reply helpers are compiled by the host renderer for previews; firmware 42 does not call them. A preview does not establish actual display frame rate, touch behavior, audio quality, or current draw.

## Updating the gallery

1. Edit the relevant drawing helpers in `pebble/include/ui_draw.h` or `ui_startup.h`; keep concept code separate from functions called by firmware.
2. Run `python3 scripts/preview-pebble-ui.py` from the repo root (C++17 and Pillow required). It updates the stills, GIFs and overview; it does not change the HTML or dated snapshots.
3. Update `index.html` labels and this status table as features move from concept to candidate to hardware-validated release.
4. Before a major visual revision, preserve the existing HTML and images together in a new dated `snapshots/` directory. Keep previous snapshots intact. The HTML must remain self-contained relative to that directory.
5. Commit the gallery, renderer, affected firmware and agent/user documentation together as appropriate. Do not remove examples after their features ship.

`snapshots/2026-09-06` preserves the first reviewed design. Font source, license and regeneration notes are in [`pebble/assets/fonts`](../../pebble/assets/fonts/README.md). Host checks and build commands are in [`pebble/README.md`](../../pebble/README.md).

## Startup exploration

[Compare the three startup concepts](index.html#startup). Firmware 42 uses approved Ignition on cold power-on, replacing the old “wifi” / network-name screens without changing connection behavior. Starting up stays visible until actual setup finishes, then the original idle animation takes over. No minimum splash duration, fabricated progress, chime, extra HTTP or sleep-wake splash. Errors and OTA progress take over when needed.

Ignition is shared in `pebble/include/ui_startup.h`. Halo/Constellation remain host-only in `pebble/tests/ui_startup_concepts.h`. The gallery models readiness after 1.28 seconds solely to show a possible Hold to talk end treatment; that treatment is not a new firmware idle screen. The generator preserves dated snapshots while updating the live gallery.

James selected Ignition and removed “pebble” because it is only a working title. [Original startup examples](snapshots/2026-09-06-startup-v1/index.html) remain archived. Device appearance, real frame rate, startup duration and current draw still need hardware checks.
