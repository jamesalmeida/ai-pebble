# Pebble UI gallery

[Open the living gallery](index.html) · [Original September 6 design](snapshots/2026-09-06/index.html)

This is permanent product documentation, not a temporary mockup. James requested that the examples remain in the repository after implementation so they can guide future tweaks and other UI work.

## Status

| Examples | Status |
| --- | --- |
| Interactive Startup / Idle / Listening / Thinking / Talking puck | Visual direction approved by James; continuous orbit with speed blends and fading inner waveforms; Idle/Listening/Thinking in 46; full Talking motion published in 47; hardware checks pending |
| Settings home, Sound, Display, Sleep, Device | Implemented/published in firmware 41; appearance approved by James; detailed device checks not reported |
| Startup A: Ignition | Original appearance approved in 42; pacing improved in 43; centered Startup→Idle handoff published in 46, hardware result pending |
| Firmware update progress / checking / restarting / interruption | Style published in firmware 43; centered ring published in firmware 46; device check pending |
| Startup B: Halo / C: Constellation | Retained alternatives; gallery-only |
| Idle, listening, thinking orbital animations | Firmware 46 replaces the original 44 states with continuous motion; hardware smoothness, latency and battery checks pending |
| Talking orbit + waveform | Firmware 47 animates both with changed tiles; hardware checks pending |
| Larger left-aligned reply | Future concept; firmware 44 keeps the working reply UI |
| Ribbon orb (colour strands, mic-reactive) | Approved 2026-11-12; firmware 59 (`ui_ribbon.h`) replaces the orbit for Idle, Listening and Thinking. Firmware 60 (James, 2026-11-12) also runs it for Talking, following the reply's voice, and shows the finished text when it ends; falls back to the fw 59 live text if the speaker runs dry. Hardware-tested 2026-11-13. Parity with this page: `scripts/ribbon-parity.mjs` |
| Startup · Prism | James's pick of the four ribbon startups; firmware 59. Stroke, Gather and Pulse remain gallery-only |

The gallery uses sample values, not live device state. The interactive puck is a browser motion prototype, separate from the firmware renderer. Settings, Ignition, update and Talking images use shared firmware code. Previous firmware orbital examples are preserved in the [pre-transition gallery](snapshots/2026-09-06-before-transitions/index.html). The larger reply helper remains host-preview only. A preview does not establish actual display frame rate, touch behavior, audio quality, or current draw.

## Interactive transition review

James approved this centered continuous-orbit and inner-waveform direction on September 6, 2026. The gallery remains the reference for implementation and future tweaks; device performance is still to be validated. Firmware 46 introduced the state transitions; 47 adds full Talking motion after James rejected the frozen outer orbit.

[Open the single puck](index.html#states) directly in a browser; no build, server or internet connection is required. Choose **Startup**, **Idle**, **Listening**, **Thinking** or **Talking**, or **Play full sequence**. The blend-pace slider adjusts the response (320–900 ms, default 560); settling time varies with the current motion. All four normal states share exactly the same closed outer orbit. Idle rotates slowly; Listening slows to about 65% of Idle speed and fades in active inner waveforms; Thinking speeds up to about 2.5× Idle and fades those inner waveforms out; Talking returns to Listening speed and brings the same inner waveforms back, with a Speaking label. These waveforms are decorative, not an audio-level meter.

Every animation is centered at the display’s geometric center (233,233 on the 466×466 canvas); captions sit below at y=392, with the Listening hint at y=426. Normal state changes never shrink or reset the outer orbit. Angular speed, center activity and captions blend from their current values; rapid clicks follow the latest selection without a phase jump. Only the Startup handoff gathers into a core, swaps hidden geometry and opens into the orbit. Clicking Startup explicitly replays boot. Startup automatically hands over to Idle after an illustrative two seconds. This is a review sequence, not a proposed boot wait or a simulated network response.

**Pause animations** freezes the gallery; state buttons then select still views immediately. Reduced-motion preferences start it paused. Playing the full sequence explicitly resumes motion. The canvas suspends animation when hidden or offscreen and resumes without a large time jump. Fonts are bundled in `assets/fonts/`, with their SIL Open Font License.

`transition-model.js` contains the state/phase/spring model; `transitions.js` draws the canvas and connects the controls. Run `node --test docs/ui-preview/transition-model.test.js` from the repo root for continuous full-size normal transitions, rapid changes, startup handoff/interruption, paused selection, timing bounds and Thinking → Talking → Idle. The preview was checked in Chrome using the local HTML file, including the centered Talking waveform. Firmware implementation follows these constraints: transitions must follow real state changes without delaying microphone capture or first audio, preserve the guarded Talking path, and stop during sleep. The browser Talking proposal uses a moving outer orbit and inner waveforms; firmware 47 animates both using small changed tiles. Future larger animation must not bypass the audio-reserve/transfer-time guard or increase first-audio buffering.

The first shrink-between-every-state proposal is preserved in [core-transition snapshot](snapshots/2026-09-06-core-transitions/index.html), including its scripts and fonts. James requested shrink only for Startup → Idle; the live gallery follows the continuous-orbit revision.

## Ribbon orb concept

[Open the ribbon orb](index.html#ribbon). James asked whether the pebble could look like a voice-assistant orb (a rainbow ribbon under a glass dome, from a video he shared) with colours and their order adjustable, and for it to follow the microphone while the child talks. James approved it; firmware 59 runs the same maths (`pebble/include/ui_ribbon.h`), and the iOS app has a port (`RibbonOrbView`). This page stays the reference for the look.

- **Strands:** 2–6 colours, listed top to bottom. Drag the handle, use the arrows (or arrow keys on the handle) to reorder, add, remove, or pick a preset. Overlapping strands add up toward a white core.
- **Motion sliders (0–100):** wave height, speed, timing between colours (phase offset per strand, so they weave), spread at the edges, thickness, glow, voice sensitivity.
- **States:** Idle drifts; Listening follows the voice; Thinking speeds up and pulls the strands together; Talking follows a simulated reply voice. **Hold to talk** (pointer or Space/Enter) plays Listening → Thinking (1.4 s) → Talking (5.2 s) → Idle; any state button cancels that sequence.
- **Microphone:** optional, in the browser only (`getUserMedia`, no processing, nothing sent). Level is RMS mapped from −60…−18 dBFS with a 30 ms attack / 180 ms release follower. With "pitch band" on, 120 Hz–4 kHz is split into log-spaced slices, top strand lowest. Without a microphone, Listening uses `simulatedVoice`. Microphone access needs Chrome (opening the local file works there); other browsers may refuse it on `file://`.
- **Device view:** "Show device colour" quantises to RGB565 with a 4×4 ordered dither. The cost line reports the even-aligned band of rows that changed (the old band plus the new one) against the 424 KB full screen. With the presets this is about 120–145 KB, roughly 30% of the panel.
- **Settings for the puck:** the JSON in the page is what would be stored; `encode` packs it as `[1][count][RGB × count][7 sliders]`, 9 + 3×count bytes, small enough for one signed Bluetooth command (firmware 58) or a META field.

`ribbon-model.js` holds the config rules, the drawing (per column, Gaussian lookup table, band rows only, previous band cleared), the envelope helpers and encode/decode; `ribbon.js` wires the page. Settings are remembered with `localStorage` in that browser only. Tests: `node --test docs/ui-preview/ribbon-model.test.js` (config clamping, reorder, encode round-trip and rejection, lit pixels inside the reported band and the round glass, no trails, band under 60% of a full frame, voice only in Listening/Talking, eased state changes).

**In firmware 59:** the mic level comes from the existing recording loop as one atomic value for the core 0 orb task; recording never waits on drawing. James first chose not to animate Talking (the reply text showed instead). **Firmware 60** reverses that at his request: the ribbon keeps moving in this page's `talking` state, following the reply's loudness from the playback worker, and the finished text shows when it ends. A real speaker underrun or a slow frame switches that reply to the fw 59 live text. Each column pair now uses the mean of its two columns' strand centres (it used the right-hand column's), which keeps the steep voice ripple close to this page. Only the changed band of rows is sent (about 15–21 ms per flush, 25–35 ms to draw). To check the firmware against this page: build `pebble/tests/ribbon_test.cpp`, run it with an output path, then `node scripts/ribbon-parity.mjs <that file>` (idle, Prism waiting, Prism split and talking must pass; talking, at a reply's loudness, has its own stated tolerance). The glass dome look in the reference video comes from a physical lens, not pixels; the iOS app draws a glass sphere around its orb (`GlassOrb`).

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

[Talking example](index.html#talking) now moves the outer orbit and central waveform in firmware 47. `ui_talking_tiles.h` caches the current and next geometry descriptions (7344 bytes total), using the same `prepareEnergy` / `paintEnergy` renderer as other states. No full-frame allocation or PSRAM-canvas access during speech. It marks the union of old/new artwork, renders pairs of 16×16 tiles into the existing 8 KiB internal scratch, compares exact pixels and transfers only changed tiles. Each tile is 512 bytes; completed frames target 125 ms. Batches target about 2 ms of work and yield for 2 ms; a single tile/transfer is non-preemptible. Pending frames resume the same tile after a yield or audio-reserve shortage, avoiding stale trails. Speaking uses four one-time caption strips.

First successful PCM write, ≥8000 queued bytes (~250 ms) and a live uncanceled session remain required before each transfer. Low reserve defers work; transfers over 6 ms retain the fail-closed safeguard. The old 6 ms whole-frame cutoff is replaced by bounded batches, so it no longer freezes a moving frame merely because total work exceeds 6 ms. No change to startup buffering, PCM worker, stream parsing, TLS, cancellation, sleep or Replay. Hardware checks must verify smooth movement and clean audio together; host image equivalence is not a timing/power measurement.

`talking_tiles_test.cpp` verifies exact equality with full renders over 160 moving frames/all four rotations, retrying unfinished tiles, buffer guards and no stale pixels. Sample transfers averaged 66,521 bytes/frame (about 85% less than a 434,312-byte full display), not a device benchmark. Existing motion/UI/session tests remain. Non-Talking gallery renders are byte-identical to 46. [Firmware 46 snapshot](snapshots/2026-09-06-fw46/index.html) preserves the center-only implementation. Keep the approved interactive prototype and all prior snapshots.
