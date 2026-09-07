# Pebble UI gallery

[Open the living gallery](index.html) · [Original September 6 design](snapshots/2026-09-06/index.html)

This is permanent product documentation, not a temporary mockup. James requested that the examples remain in the repository after implementation so they can guide future tweaks and other UI work.

## Status

| Examples | Status |
| --- | --- |
| Settings home, Sound, Display, Sleep, Device | Implemented/published in firmware 41; appearance approved by James; detailed device checks not reported |
| Startup A: Ignition | Firmware 42 appearance approved; slight spinning stutter reported; firmware 43 adjusts frame pacing, hardware result pending |
| Firmware update progress / checking / restarting / interruption | Implemented/published in firmware 43; shared renderer, real progress and stages; device check pending |
| Startup B: Halo / C: Constellation | Retained alternatives; gallery-only |
| Idle, listening, thinking orbital animations | Implemented/published in firmware 44; hardware smoothness, latency and battery checks pending |
| Talking center pulse | Implemented/published in firmware 45; guarded partial display path, hardware audio/latency/power checks pending |
| Larger left-aligned reply | Future concept; firmware 44 keeps the working reply UI |

The gallery uses sample values, not live device state. Settings, startup, update and idle/listening/thinking renderers are shared with firmware. The larger reply helper remains host-preview only; firmware 44 does not call it. A preview does not establish actual display frame rate, touch behavior, audio quality, or current draw.

## Updating the gallery

1. Edit the relevant drawing helpers in `pebble/include/ui_draw.h`, `ui_startup.h` or `ui_update.h`; keep concept code separate from functions called by firmware.
2. Run `python3 scripts/preview-pebble-ui.py` from the repo root (C++17 and Pillow required). It updates the stills, GIFs and overview; it does not change the HTML or dated snapshots.
3. Update `index.html` labels and this status table as features move from concept to candidate to hardware-validated release.
4. Before a major visual revision, preserve the existing HTML and images together in a new dated `snapshots/` directory. Keep previous snapshots intact. The HTML must remain self-contained relative to that directory.
5. Commit the gallery, renderer, affected firmware and agent/user documentation together as appropriate. Do not remove examples after their features ship.

`snapshots/2026-09-06` preserves the first reviewed design. Font source, license and regeneration notes are in [`pebble/assets/fonts`](../../pebble/assets/fonts/README.md). Host checks and build commands are in [`pebble/README.md`](../../pebble/README.md).

## Startup exploration

[Compare the three startup concepts](index.html#startup). Firmware 42 uses approved Ignition on cold power-on, replacing the old “wifi” / network-name screens without changing connection behavior. Starting up stays visible until actual setup finishes, then idle takes over (the orbital idle from firmware 44 onward). No minimum splash duration, fabricated progress, chime, extra HTTP or sleep-wake splash. Errors and OTA progress take over when needed.

Ignition is shared in `pebble/include/ui_startup.h`. Halo/Constellation remain host-only in `pebble/tests/ui_startup_concepts.h`. The gallery models readiness after 1.28 seconds solely to show a possible Hold to talk end treatment; that treatment is not a new firmware idle screen. The generator preserves dated snapshots while updating the live gallery.

James selected Ignition and removed “pebble” because it is only a working title. [Original startup examples](snapshots/2026-09-06-startup-v1/index.html) remain archived. Device appearance, real frame rate, startup duration and current draw still need hardware checks.

## Firmware update

[Update examples](index.html#update) are maintained alongside startup/settings. `pebble/include/ui_update.h` is shared by firmware and host preview; examples include 0/42/100%, Checking, Restarting and Interrupted. Actual percentages follow bytes written, Checking precedes final validation, and Ready/Restarting is painted only after successful finalization. Repaints require a changed percentage and at least 100 ms since the previous paint; initial/final/stage changes bypass the throttle. No animation task or extra network activity.

The firmware currently running draws its own installation screen: upgrading 42→43 still looks old; updates initiated by 43+ use this design. The previous gallery is preserved in `snapshots/2026-09-06-startup-fw42/`. Host renders do not measure transfer speed or panel appearance.

## Idle, listening and thinking

Firmware 44 uses the existing approved `ui::idle`, `ui::listening` and `ui::thinking` renderers. Idle has slow blue/cyan ribbons and Hold to talk; listening has more active ribbons with Listening / Release to send; thinking has sweeping arcs and Let's find out. No change to the larger-reply concept in this step.

Pure mode checks between geometry/drawing batches abandon unfinished frames; only completed frames for the current mode are flushed. The existing stream freeze is preserved, so the outer thinking artwork stays still during live unmuted playback; firmware45 may update the small Talking patch described below. Idle targets 80 ms/frame, listening/thinking 40 ms, including rendering; slow frames yield without catch-up bursts. No per-frame brightness command, new animation task, sleep polling or HTTP. The optional response timer stays release→first-I2S, with its label above the artwork. Low-battery warning stays on idle. Gallery GIFs use 80 ms sample intervals and cannot establish actual ESP frame rate or current draw. Existing dated snapshots retain the original visual direction.

## Talking

[Talking example](index.html#talking) shares `pebble/include/ui_talking.h` with firmware 45. It keeps the outer orbital artwork still and pulses a 48×48 center, with a one-time Speaking footer. Actual firmware sends native rotated patches directly from 8 KiB of internal-RAM scratch, never a full PSRAM-canvas flush during speech. Footer uses four 256×16 strips; steady pulse is 4608 bytes/frame at an 8 fps target. Buffer snapshots require first successful PCM write and ≥8000 queued bytes; below that, motion pauses. Each patch rechecks readiness and transfers over 6 ms disable subsequent motion for the turn. No guarantee of unchanged real-time sound until hardware A/B checks pass; short/low-buffer answers may stay still. Preview assumes healthy buffering, and its pulse is decorative.

`snapshots/2026-09-06-states-fw44/` preserves the previous gallery. Keep both animation and implementation notes as future changes land. Full-screen karaoke remains suppressed; Replay and legacy WAV retain their prior behavior.
