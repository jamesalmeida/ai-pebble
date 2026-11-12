/* Ribbon orb concept: browser design prototype only; does not change firmware or device timing.
 * The drawing is written the way firmware would do it (per column, lookup table, a band of rows),
 * so the gallery can measure how much of the 466x466 panel changes each frame. */
(function (root) {
  "use strict";
  const SIZE = 466, CX = 233, CY = 233, R = 233;
  const MIN_STRANDS = 2, MAX_STRANDS = 6;
  const SLIDERS = ["wave", "speed", "stagger", "spread", "thickness", "glow", "react"];
  const PRESETS = {
    clip: { name: "Like the clip", colors: ["#2f6bff", "#38d6ff", "#fff1b8", "#ff9a2e", "#ff3b4e"],
      wave: 55, speed: 35, stagger: 30, spread: 55, thickness: 25, glow: 55, react: 70 },
    ocean: { name: "Ocean", colors: ["#1f3cff", "#00a8ff", "#3ff2d0", "#b9fff4"],
      wave: 45, speed: 25, stagger: 45, spread: 40, thickness: 30, glow: 65, react: 65 },
    sunset: { name: "Sunset", colors: ["#ffd25a", "#ff8a3d", "#ff3d6e", "#b23dff"],
      wave: 60, speed: 30, stagger: 35, spread: 60, thickness: 25, glow: 50, react: 70 },
    aurora: { name: "Aurora", colors: ["#5bff9d", "#2fd2ff", "#8a5cff", "#ff5cd6"],
      wave: 70, speed: 40, stagger: 60, spread: 70, thickness: 20, glow: 60, react: 75 },
  };
  // Per-state targets. Speed, height and brightness ease toward these so a state change never jumps.
  const STATES = {
    idle: { speed: 1, amp: 0.55, bright: 0.82, spread: 1 },
    listening: { speed: 0.75, amp: 0.38, bright: 0.8, spread: 1.1 },
    thinking: { speed: 2.4, amp: 0.85, bright: 0.95, spread: 0.3 },
    talking: { speed: 0.9, amp: 0.42, bright: 0.86, spread: 1.1 },
  };

  const clampInt = (n, lo, hi, fallback) => {
    n = Math.round(Number(n));
    return Number.isFinite(n) ? Math.max(lo, Math.min(hi, n)) : fallback;
  };
  const isHex = c => typeof c === "string" && /^#[0-9a-f]{6}$/i.test(c);

  function defaults() { return normalize(PRESETS.clip); }
  // Accepts anything (saved browser state, a pasted payload) and returns a safe config.
  function normalize(input) {
    const base = PRESETS.clip, out = {};
    input = input && typeof input === "object" ? input : {};
    let colors = Array.isArray(input.colors) ? input.colors.filter(isHex).map(c => c.toLowerCase()) : [];
    if (colors.length < MIN_STRANDS) colors = base.colors.slice();
    out.colors = colors.slice(0, MAX_STRANDS);
    for (const key of SLIDERS) out[key] = clampInt(input[key], 0, 100, base[key]);
    return out;
  }
  function move(list, from, to) {
    const copy = list.slice();
    if (from < 0 || from >= copy.length) return copy;
    to = Math.max(0, Math.min(copy.length - 1, to));
    const [item] = copy.splice(from, 1);
    copy.splice(to, 0, item);
    return copy;
  }
  const hexToRgb = hex => [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16) / 255);

  // One-pole envelope follower: fast attack, slower release, like a VU meter.
  function follow(prev, target, dt, attack = 0.03, release = 0.18) {
    const tau = target > prev ? attack : release;
    return prev + (target - prev) * (1 - Math.exp(-dt / tau));
  }
  // Microphone RMS (0..1 full scale) to a 0..1 level: -60 dBFS is silent, -18 dBFS is full.
  function levelFromRms(rms) {
    if (!(rms > 0)) return 0;
    const db = 20 * Math.log10(rms);
    return Math.max(0, Math.min(1, (db + 60) / 42));
  }
  // Stand-in for a voice when there is no microphone: syllable bursts grouped into phrases.
  function simulatedVoice(t, band = 0) {
    const syllable = Math.max(0, Math.sin(2 * Math.PI * (4.3 + band * 0.37) * t + 1.3 * Math.sin(2 * Math.PI * 0.7 * t) + band));
    const phrase = Math.sin(2 * Math.PI * 0.23 * t) > -0.55 ? 1 : 0.08;
    return Math.min(1, Math.pow(syllable, 1.5) * phrase * (0.62 + 0.3 * Math.sin(2 * Math.PI * 1.7 * t + band * 0.9)));
  }

  const LUT_STEP = 32, LUT = new Float32Array(6 * LUT_STEP + 2);
  for (let i = 0; i < LUT.length; i++) { const z = i / LUT_STEP; LUT[i] = Math.exp(-z * z); }
  const gauss = z => (z >= 6 ? 0 : LUT[(z * LUT_STEP) | 0]);
  const BAYER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5];

  class Ribbon {
    constructor(config) {
      this.state = "idle";
      this.live = { ...STATES.idle };
      this.phase = 0; this.ripplePhase = 0; this.time = 0;
      this.levels = new Float32Array(MAX_STRANDS);
      this.top = CY; this.bottom = CY;
      this.setConfig(config || defaults());
    }
    setConfig(config) {
      this.config = normalize(config);
      this.rgb = this.config.colors.map(hexToRgb);
    }
    request(state) {
      if (!STATES[state]) throw new Error("Unknown state");
      this.state = state;
    }
    // levels: 0..1 per strand (or one value for all). Only Listening and Talking react.
    setLevels(levels) {
      const n = this.config.colors.length;
      for (let i = 0; i < MAX_STRANDS; i++) {
        const v = Array.isArray(levels) || ArrayBuffer.isView(levels) ? levels[Math.min(i, levels.length - 1)] : levels;
        this.levels[i] = i < n ? Math.max(0, Math.min(1, Number(v) || 0)) : 0;
      }
    }
    advance(dt) {
      dt = Math.max(0, Math.min(0.1, dt));
      const target = STATES[this.state], k = 1 - Math.exp(-dt / 0.28);
      for (const key in target) this.live[key] += (target[key] - this.live[key]) * k;
      const voiced = this.state === "listening" || this.state === "talking";
      if (!voiced) this.levels.fill(0);
      const c = this.config, w = 0.35 + (c.speed / 100) * 2.6;
      this.phase += w * this.live.speed * dt;
      this.ripplePhase += (2.2 + 2 * this.voice()) * dt * 2.7;
      this.time += dt;
    }
    voice() {
      let sum = 0; const n = this.config.colors.length;
      for (let i = 0; i < n; i++) sum += this.levels[i];
      return (sum / n) * (this.config.react / 100);
    }
    sigma() { return 1.6 + (this.config.thickness / 100) * 6; }
    // Vertical centre of strand i at horizontal position u (-1 left rim .. 1 right rim).
    center(i, u) {
      const c = this.config, n = c.colors.length, live = this.live;
      const react = c.react / 100, level = this.levels[i] * react;
      const stagger = (c.stagger / 100) * 1.2;
      const env = 0.4 + 0.6 * Math.cos(u * Math.PI / 2);
      const amp = (c.wave / 100) * 72 * (live.amp + level * 1.3);
      const wave = 0.72 * Math.sin(Math.PI * 1.1 * u + this.phase + i * stagger)
        + 0.28 * Math.sin(Math.PI * 2.3 * u - 0.63 * this.phase + 0.5 * i * stagger);
      const ripple = level * 20 * env * Math.sin(Math.PI * 5.2 * u + this.ripplePhase + 1.7 * i);
      // fanBase / offset: optional hooks for startup concepts (unset = Idle look).
      const base = this.fanBase === undefined ? 1.5 : this.fanBase;
      const fan = (i - (n - 1) / 2) * (base + (c.spread / 100) * live.spread * 18 * Math.pow(Math.abs(u), 1.5));
      return CY + amp * env * wave + ripple + fan + (this.offset ? this.offset(i, u) : 0);
    }
    /* Draws into an RGBA buffer (466*466*4). Clears the previous band first, then draws only the rows
     * the ribbon can reach in each column. Returns the rows touched this frame (even-aligned, like
     * the panel needs) so callers can see how much would be sent to the display. */
    render(pixels, opts = {}) {
      const c = this.config, n = c.colors.length, live = this.live, rgb = this.rgb;
      const sigma = this.sigma(), glowWidth = sigma * 4.5, glow = (c.glow / 100) * 0.45;
      const reach = 2.4 * (glow > 0.005 ? glowWidth : sigma);
      const clearTop = this.top, clearBottom = this.bottom;
      for (let p = clearTop * SIZE * 4, end = clearBottom * SIZE * 4; p < end; p += 4) {
        pixels[p] = pixels[p + 1] = pixels[p + 2] = 0; pixels[p + 3] = 255;
      }
      const centers = new Float32Array(n);
      const voiceBright = this.voice() * 0.35;
      let top = SIZE, bottom = 0;
      for (let x = 0; x < SIZE; x++) {
        const dx = x + 0.5 - CX, u = dx / R;
        const half = Math.sqrt(Math.max(0, R * R - dx * dx));
        // opts.gain(u): optional per-column brightness 0..1 (startup concepts).
        const gain = opts.gain ? Math.max(0, Math.min(1, opts.gain(u))) : 1;
        if (gain < 0.003) continue;
        let lo = Infinity, hi = -Infinity;
        for (let i = 0; i < n; i++) { const y = this.center(i, u); centers[i] = y; if (y < lo) lo = y; if (y > hi) hi = y; }
        const y0 = Math.max(Math.floor(lo - reach), Math.ceil(CY - half), 0);
        const y1 = Math.min(Math.ceil(hi + reach), Math.floor(CY + half), SIZE - 1);
        if (y1 < y0) continue;
        if (y0 < top) top = y0;
        if (y1 > bottom) bottom = y1;
        for (let y = y0; y <= y1; y++) {
          let r = 0, g = 0, b = 0, core = 0;
          for (let i = 0; i < n; i++) {
            const d = Math.abs(y + 0.5 - centers[i]);
            const k = gauss(d / sigma) * gain, w = (k + glow * gauss(d / glowWidth) * gain) * (0.8 + 0.4 * this.levels[i] * (c.react / 100));
            r += rgb[i][0] * w; g += rgb[i][1] * w; b += rgb[i][2] * w; core += k;
          }
          const white = Math.max(0, core - 1) * 0.7, bright = live.bright + voiceBright;
          r = 1 - Math.exp(-1.6 * (r + white) * bright);
          g = 1 - Math.exp(-1.6 * (g + white) * bright);
          b = 1 - Math.exp(-1.6 * (b + white) * bright);
          const p = (y * SIZE + x) * 4;
          if (opts.rgb565) {
            // What the panel can show: 5/6/5 bits with a 4x4 ordered dither so gradients do not band.
            const t = (BAYER[(y & 3) * 4 + (x & 3)] + 0.5) / 16;
            r = Math.min(31, Math.floor(r * 31 + t)) / 31;
            g = Math.min(63, Math.floor(g * 63 + t)) / 63;
            b = Math.min(31, Math.floor(b * 31 + t)) / 31;
          }
          pixels[p] = r * 255; pixels[p + 1] = g * 255; pixels[p + 2] = b * 255;
        }
      }
      if (top > bottom) { top = bottom = CY; }
      top &= ~1; bottom = Math.min(SIZE, (bottom + 2) & ~1);
      this.top = top; this.bottom = bottom;
      // The panel must repaint the old band too (to erase it), so report the union.
      const sentTop = Math.min(top, clearTop), sentBottom = Math.max(bottom, clearBottom);
      return { top, bottom, sentTop, sentBottom, bytes: (sentBottom - sentTop) * SIZE * 2 };
    }
  }

  // Compact form for the puck: version, count, RGB per strand, then the seven 0..100 values.
  function encode(config) {
    const c = normalize(config);
    const bytes = [1, c.colors.length];
    for (const hex of c.colors) for (const v of hexToRgb(hex)) bytes.push(Math.round(v * 255));
    for (const key of SLIDERS) bytes.push(c[key]);
    return Uint8Array.from(bytes);
  }
  function decode(bytes) {
    if (!bytes || bytes[0] !== 1) return null;
    const n = bytes[1];
    if (n < MIN_STRANDS || n > MAX_STRANDS || bytes.length !== 2 + n * 3 + SLIDERS.length) return null;
    const colors = [];
    for (let i = 0; i < n; i++) colors.push("#" + [0, 1, 2].map(j => bytes[2 + i * 3 + j].toString(16).padStart(2, "0")).join(""));
    const out = { colors };
    SLIDERS.forEach((key, j) => { out[key] = bytes[2 + n * 3 + j]; });
    return normalize(out);
  }

  // A black, opaque frame to draw into (the ribbon only ever touches its own band).
  function blank() {
    const pixels = new Uint8ClampedArray(SIZE * SIZE * 4);
    for (let p = 3; p < pixels.length; p += 4) pixels[p] = 255;
    return pixels;
  }

  const api = { Ribbon, blank, PRESETS, STATES, SLIDERS, SIZE, MIN_STRANDS, MAX_STRANDS,
    defaults, normalize, move, follow, levelFromRms, simulatedVoice, encode, decode };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.PebbleRibbon = api;
})(globalThis);
