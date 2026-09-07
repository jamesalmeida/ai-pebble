# Pebble UI gallery

[Open the living gallery](index.html) · [Original September 6 design](snapshots/2026-09-06/index.html)

This is permanent product documentation, not a temporary mockup. James requested that the examples remain in the repository after implementation so they can guide future tweaks and other UI work.

## Status

| Examples | Status |
| --- | --- |
| Interactive Startup / Idle / Listening / Thinking / Talking puck | Visual direction approved by James; continuous orbit with speed blends and fading inner waveforms; implemented/published in firmware 46 with compact guarded Talking; hardware checks pending |
| Settings home, Sound, Display, Sleep, Device | Implemented/published in firmware 41; appearance approved by James; detailed device checks not reported |
| Startup A: Ignition | Original appearance approved in 42; pacing improved in 43; centered Startup→Idle handoff published in 46, hardware result pending |
| Firmware update progress / checking / restarting / interruption | Style published in firmware 43; centered ring published in firmware 46; device check pending |
| Startup B: Halo / C: Constellation | Retained alternatives; gallery-only |
| Idle, listening, thinking orbital animations | Firmware 46 replaces the original 44 states with continuous motion; hardware smoothness, latency and battery checks pending |
| Talking waveform | Firmware 46 replaces the 45 pulse; frozen outer orbit and guarded 88×44 waveform, hardware checks pending |
| Larger left-aligned reply | Future concept; firmware 44 keeps the working reply UI |

The gallery uses sample values, not live device state. The interactive puck is a browser motion prototype, separate from the firmware renderer. Settings, Ignition, update and Talking images use shared firmware code. Previous firmware orbital examples are preserved in the [pre-transition gallery](snapshots/2026-09-06-before-transitions/index.html). The larger reply helper remains host-preview only. A preview does not establish actual display frame rate, touch behavior, audio quality, or current draw.

## Interactive transition review

James approved this centered continuous-orbit and inner-waveform direction on September 6, 2026. The gallery remains the reference for implementation and future tweaks; device performance is still to be validated. Firmware 46 implements it with the compact Talking adaptation described below.

[Open the single puck](index.html#states) directly in a browser; no build, server or internet connection is required. Choose **Startup**, **Idle**, **Listening**, **Thinking** or **Talking**, or **Play full sequence**. The blend-pace slider adjusts the response (320–900 ms, default 560); settling time varies with the current motion. All four normal states share exactly the same closed outer orbit. Idle rotates slowly; Listening slows to about 65% of Idle speed and fades in active inner waveforms; Thinking speeds up to about 2.5× Idle and fades those inner waveforms out; Talking returns to Listening speed and brings the same inner waveforms back, with a Speaking label. These waveforms are decorative, not an audio-level meter.

Every animation is centered at the display’s geometric center (233,233 on the 466×466 canvas); captions sit below at y=392, with the Listening hint at y=426. Normal state changes never shrink or reset the outer orbit. Angular speed, center activity and captions blend from their current values; rapid clicks follow the latest selection without a phase jump. Only the Startup handoff gathers into a core, swaps hidden geometry and opens into the orbit. Clicking Startup explicitly replays boot. Startup automatically hands over to Idle after an illustrative two seconds. This is a review sequence, not a proposed boot wait or a simulated network response.

**Pause animations** freezes the gallery; state buttons then select still views immediately. Reduced-motion preferences start it paused. Playing the full sequence explicitly resumes motion. The canvas suspends animation when hidden or offscreen and resumes without a large time jump. Fonts are bundled in `assets/fonts/`, with their SIL Open Font License.

`transition-model.js` contains the state/phase/spring model; `transitions.js` draws the canvas and connects the controls. Run `node --test docs/ui-preview/transition-model.test.js` from the repo root for continuous full-size normal transitions, rapid changes, startup handoff/interruption, paused selection, timing bounds and Thinking → Talking → Idle. The preview was checked in Chrome using the local HTML file, including the centered Talking waveform. Firmware 46 implementation follows these constraints: transitions must follow real state changes without delaying microphone capture or first audio, preserve the guarded Talking path, and stop during sleep. The browser Talking proposal uses a moving outer orbit and inner waveforms; firmware 46 uses a still outer frame and a guarded 88×44 waveform. Future larger animation must not bypass the audio-reserve/transfer-time guard or increase first-audio buffering.

The first shrink-between-every-state proposal is preserved in [core-transition snapshot](snapshots/2026-09-06-core-transitions/index.html), including its scripts and fonts. James requested shrink only for Startup → Idle; the live gallery follows the continuous-orbit revision.

## Updating the gallery

1. Edit the relevant drawing helpers in `pebble/include/ui_draw.h`, `ui_startup.h` or `ui_update.h`; keep concept code separate from functions called by firmware.
2. Run `python3 scripts/preview-pebble-ui.py` from the repo root (C++17 and Pillow required). It updates the stills, GIFs and overview; it does not change the HTML or dated snapshots.
3. Update `index.html` labels and this status table as features move from concept to candidate to hardware-validated release.
4. Before a major visual revision, preserve the existing HTML, images, scripts and required local assets together in a new dated `snapshots/` directory. Keep previous snapshots intact. The HTML must remain self-contained relative to that directory. The current browser proposal is edited directly in its two JavaScript files; the image generator does not regenerate it.
5. Commit the gallery, renderer, affected firmware and agent/user documentation together as appropriate. Do not remove examples after their features ship.

`snapshots/2026-09-06` preserves the first reviewed design. Font source, license and regeneration notes are in [`pebble/assets/fonts`](../../pebble/assets/fonts/README.md). Host checks and build commands are in [`pebble/README.md`](../../pebble/README.md).

## Startup exploration

[Compare the three startup concepts](index.html#startup). Firmware 42 uses approved Ignition on cold power-on, replacing the old “wifi” / network-name screens without changing connection behavior. Starting up stays visible until actual setup finishes, then idle takes over (the orbital idle from firmware 44 onward). No minimum splash duration, fabricated progress, chime, extra HTTP or sleep-wake splash. Errors and OTA progress take over when needed.

Ignition is shared in `pebble/include/ui_startup.h`. Halo/Constellation remain host-only in `pebble/tests/ui_startup_concepts.h`. The gallery models readiness after 1.28 seconds solely to show a possible Hold to talk end treatment; that treatment is not a new firmware idle screen. The generator preserves dated snapshots while updating the live gallery.

James selected Ignition and removed “pebble” because it is only a working title. [Original startup examples](snapshots/2026-09-06-startup-v1/index.html) remain archived. Device appearance, real frame rate, startup duration and current draw still need hardware checks.

## Firmware update

[Update examples](index.html#update) are maintained alongside startup/settings. The firmware 46 centering revision puts the ring at (233,233), its percentage/status 12px lower and footer 20px lower. Existing round-bounds checks pass across every percentage/stage; generated full-ring pixel bounds are symmetric about the display center. No OTA timing, progress or network behavior changes. The firmware 46 build includes this correction. `pebble/include/ui_update.h` is shared by firmware and host preview; examples include 0/42/100%, Checking, Restarting and Interrupted. Actual percentages follow bytes written, Checking precedes final validation, and Ready/Restarting is painted only after successful finalization. Repaints require a changed percentage and at least 100 ms since the previous paint; initial/final/stage changes bypass the throttle. No animation task or extra network activity.

The firmware currently running draws its own installation screen: upgrading 42→43 still looks old; updates initiated by 43+ use this design. The previous gallery is preserved in `snapshots/2026-09-06-startup-fw42/`. Host renders do not measure transfer speed or panel appearance.

## Idle, listening and thinking

Firmware 46 uses `pebble_motion::Motion` in `ui_motion.h`, owned by the existing core0 orb task. Phase, angular speed, center activity and label fades persist across normal state changes. Idle/Listening/Thinking use the same closed geometry in `ui::orbital`; angular speeds are 0.65 / 0.42 / 1.65 rad/s. Trigonometry uses the existing lookup table, with no per-point transcendental math. All artwork is centered independently of the lower captions. Startup uses actual setup readiness to contract and expand without stopping the worker or blocking button handling. A new Listening/Thinking request can interrupt the handoff.

Idle keeps its 80 ms frame budget; active normal states keep 40 ms. Pure checks cancel unfinished frames and skip flush after a mode change or stream freeze. No new task, NVS, HTTP, per-frame brightness command or sleep work. The response timer and low-battery chrome remain. The larger reply UI is unchanged. [Firmware renderer sequence](index.html#firmware-motion) has illustrative timing and healthy audio reserve; actual replies end on the existing reply screen.

The [approved browser design](snapshots/2026-09-06-approved-motion/index.html) and earlier [firmware 44/45 gallery](snapshots/2026-09-06-before-transitions/index.html) remain permanent references.

## Talking

[Talking example](index.html#talking) uses `ui_talking.h` in firmware 46. Outer artwork stays frozen during live unmuted speech. The shared Listening waveform fades in inside an 88×44 area, transferred as two 88×22 strips (3872 bytes each). A one-time 192×64 Speaking footer is written as one 192×16 strip per tick. Native rotation uses the same 8 KiB internal-RAM scratch, with no PSRAM-canvas flush or allocation. Update target remains eight frames/second.

First successful PCM write, ≥8000 queued bytes (~250 ms) and a live uncanceled session are required before drawing and rechecked before each strip. Low reserve freezes visual time. Any single transfer or total update exceeding 6 ms disables further motion for the utter; an in-flight transfer cannot be preempted. Very short or poorly buffered replies may stay still. First-audio buffering, PCM worker, stream parsing, TLS, cancellation, sleep and Replay are unchanged. No sound/power guarantee until device A/B checks pass.

`motion_test.cpp` covers continuity, all state pairs, real readiness, interrupted startup and frozen Talking phase. `talking_test.cpp` checks audio policy, rotated patch bounds, byte guards, concurrent session lifetimes and patch/full-render equivalence across 64 orbital phases. Existing UI tests cover round bounds, captions, OTA, settings and early rendering cancellation. The browser model retains its separate Node tests. Build/test commands are in `pebble/README.md`.
