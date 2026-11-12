/* Startup concepts for the ribbon orb (browser design prototype; no firmware yet).
 * Each option is a pure pose(t, readyAt): how the ribbon looks t seconds after power-on,
 * given when real setup finished (readyAt, or Infinity while still waiting). Poses only
 * move the ribbon model's existing knobs (height, brightness, spread, speed, strand gap,
 * a per-strand offset, a per-column mask), so a chosen option ports to firmware as
 * parameters, not new drawing code. Every option ends exactly on the Idle look. */
(function (root) {
  "use strict";
  const clamp = x => Math.max(0, Math.min(1, x));
  const smooth = x => { x = clamp(x); return x * x * (3 - 2 * x); };
  // Gentle overshoot for a "snap together" (ease-out-back), settles at 1.
  const snap = x => { x = clamp(x); const c = 1.4; return 1 + (c + 1) * Math.pow(x - 1, 3) + c * Math.pow(x - 1, 2); };
  const IDLE = { amp: 0.55, bright: 0.82, spread: 1, speed: 1, fanBase: 1.5 };
  const lerp = (a, b, q) => a + (b - a) * q;

  // Progress of the hand-off to Idle (0 while waiting).
  const handoff = (t, readyAt, seconds) => (t <= readyAt ? 0 : clamp((t - readyAt) / seconds));
  // Caption cross-fade: "Starting up" until ready, then "Hold to talk".
  const captions = (t, readyAt) => {
    const q = smooth(handoff(t, readyAt, 0.6));
    return { starting: 1 - q, hold: q };
  };

  const options = [
    {
      id: "prism",
      name: "Prism",
      summary: "A point of white light stretches into a line, then splits into the colours.",
      settle: 1.3,
      pose(t, readyAt) {
        const q = smooth(handoff(t, readyAt, this.settle));
        const len = Math.max(smooth(t / 1.0), q);  // finish the line if setup is quick
        const pulse = 0.5 + 0.5 * Math.sin(2 * Math.PI * t / 1.6);
        return {
          amp: lerp(0.04, IDLE.amp, q), bright: lerp(0.5 + 0.15 * pulse, IDLE.bright, q),
          spread: q * IDLE.spread, speed: lerp(0.6, IDLE.speed, q), fanBase: q * IDLE.fanBase,
          offset: null, gain: q >= 1 ? null : u => (len * 1.05 - Math.abs(u)) / 0.1,
          captions: captions(t, readyAt),
        };
      },
    },
    {
      id: "stroke",
      name: "Brush stroke",
      summary: "The ribbon is drawn across the glass from left to right, then brightens when ready.",
      settle: 0.9,
      pose(t, readyAt) {
        const q = smooth(handoff(t, readyAt, this.settle));
        const head = Math.max(-1.15 + 2.3 * smooth(t / 1.6), lerp(-1.15, 1.15, q));
        const pulse = 0.5 + 0.5 * Math.sin(2 * Math.PI * t / 1.8);
        return {
          amp: lerp(0.45, IDLE.amp, q), bright: lerp(0.5 + 0.1 * pulse, IDLE.bright, q),
          spread: IDLE.spread, speed: IDLE.speed, fanBase: IDLE.fanBase,
          offset: null, gain: head >= 1.15 ? null : u => (head - u) / 0.18,
          captions: captions(t, readyAt),
        };
      },
    },
    {
      id: "gather",
      name: "Gather",
      summary: "Strands drift in from across the glass while it starts, then snap together.",
      settle: 1.1,
      pose(t, readyAt) {
        const p = handoff(t, readyAt, this.settle);
        // Loose while waiting: wide at first, easing toward a soft bundle (never fully closed).
        const looseAt = when => 6 + 64 * Math.exp(-when / 2.2);
        const loose = looseAt(Math.min(t, readyAt));
        const gap = p > 0 ? lerp(loose, IDLE.fanBase, snap(p)) : loose;
        const pulse = 0.5 + 0.5 * Math.sin(2 * Math.PI * t / 1.4);
        const bloom = p > 0 && p < 1 ? 0.35 * Math.sin(Math.PI * p) : 0;
        const q = smooth(p);
        return {
          amp: lerp(0.25, IDLE.amp, q), bright: lerp(0.4 + 0.1 * pulse, IDLE.bright, q) + bloom,
          spread: IDLE.spread, speed: lerp(1.4, IDLE.speed, q), fanBase: gap,
          offset: null, gain: null, captions: captions(t, readyAt),
        };
      },
    },
    {
      id: "pulse",
      name: "Heartbeat",
      summary: "A flat line with a pulse travelling along it; when ready it rises into the wave.",
      settle: 1.2,
      pose(t, readyAt) {
        const q = smooth(handoff(t, readyAt, this.settle));
        const pos = ((t % 1.5) / 1.5) * 2.6 - 1.3;
        const bump = 36 * (1 - q);
        return {
          amp: q * IDLE.amp, bright: lerp(0.72, IDLE.bright, q), spread: lerp(0.3, IDLE.spread, q),
          speed: lerp(0.5, IDLE.speed, q), fanBase: lerp(1.0, IDLE.fanBase, q),
          offset: bump > 0.01 ? (i, u) => -bump * Math.exp(-Math.pow((u - pos) / 0.13, 2)) * (1 + 0.08 * i) : null,
          gain: null, captions: captions(t, readyAt),
        };
      },
    },
  ];

  // Apply a pose to a PebbleRibbon.Ribbon (after its own advance), returning render opts.
  function apply(ribbon, pose) {
    ribbon.live.amp = pose.amp; ribbon.live.bright = pose.bright;
    ribbon.live.spread = pose.spread; ribbon.live.speed = pose.speed;
    ribbon.fanBase = pose.fanBase; ribbon.offset = pose.offset || undefined;
    return pose.gain ? { gain: pose.gain } : {};
  }

  const api = { options, apply, IDLE, smooth };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.PebbleRibbonStartup = api;
})(globalThis);
