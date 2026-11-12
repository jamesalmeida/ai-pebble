const test = require("node:test");
const assert = require("node:assert/strict");
const R = require("./ribbon-model.js");
const SIZE = R.SIZE;

function run(ribbon, seconds, levels) {
  for (let i = 0; i < seconds * 60; i++) { if (levels) ribbon.setLevels(levels(i / 60)); ribbon.advance(1 / 60); }
}
function litRows(pixels) {
  let top = SIZE, bottom = -1;
  for (let y = 0; y < SIZE; y++) for (let x = 0; x < SIZE; x++) {
    const p = (y * SIZE + x) * 4;
    if (pixels[p] || pixels[p + 1] || pixels[p + 2]) { top = Math.min(top, y); bottom = Math.max(bottom, y); }
  }
  return { top, bottom };
}

test("normalize keeps 2-6 valid colours and clamps every slider", () => {
  const c = R.normalize({ colors: ["#FF0000", "nope", "#00ff00", "#0000ff", "#111111", "#222222", "#333333", "#444444"], wave: 400, speed: -3, glow: "x" });
  assert.equal(c.colors.length, R.MAX_STRANDS);
  assert.equal(c.colors[0], "#ff0000");
  assert.equal(c.wave, 100); assert.equal(c.speed, 0); assert.equal(c.glow, R.PRESETS.clip.glow);
  assert.deepEqual(R.normalize({ colors: ["#ffffff"] }).colors, R.PRESETS.clip.colors);
  assert.deepEqual(R.normalize(null), R.defaults());
});

test("move reorders without losing colours and ignores bad indices", () => {
  assert.deepEqual(R.move(["a", "b", "c", "d"], 0, 2), ["b", "c", "a", "d"]);
  assert.deepEqual(R.move(["a", "b", "c"], 2, 0), ["c", "a", "b"]);
  assert.deepEqual(R.move(["a", "b", "c"], 1, 99), ["a", "c", "b"]);
  assert.deepEqual(R.move(["a", "b"], 5, 0), ["a", "b"]);
});

test("encode/decode round-trips every preset and rejects malformed bytes", () => {
  for (const preset of Object.values(R.PRESETS)) {
    const bytes = R.encode(preset);
    assert.equal(bytes.length, 2 + preset.colors.length * 3 + R.SLIDERS.length);
    assert.deepEqual(R.decode(bytes), R.normalize(preset));
  }
  assert.equal(R.decode(Uint8Array.from([2, 2])), null);
  assert.equal(R.decode(Uint8Array.from([1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1])), null);
  assert.equal(R.decode(R.encode(R.PRESETS.clip).slice(0, -1)), null);
});

test("the ribbon only lights its reported band and nothing outside the round glass", () => {
  for (const preset of Object.values(R.PRESETS)) for (const state of ["idle", "listening", "thinking", "talking"]) {
    const ribbon = new R.Ribbon({ ...preset, wave: 100, spread: 100, glow: 100, thickness: 100 });
    ribbon.request(state);
    run(ribbon, 1.3, t => [1, 0.5, 1, 0.2, 0.8, 1].map(v => v * R.simulatedVoice(t)));
    const pixels = R.blank(); const band = ribbon.render(pixels);
    const lit = litRows(pixels);
    assert(lit.top >= band.top && lit.bottom < band.bottom, `${state} lit ${lit.top}-${lit.bottom} outside ${band.top}-${band.bottom}`);
    assert.equal(band.top % 2, 0); assert.equal(band.bottom % 2, 0);
    for (let y = 0; y < SIZE; y += 3) for (let x = 0; x < SIZE; x += 3) {
      const dx = x + 0.5 - 233, dy = y + 0.5 - 233;
      if (dx * dx + dy * dy > 234 * 234) { const p = (y * SIZE + x) * 4; assert.equal(pixels[p] + pixels[p + 1] + pixels[p + 2], 0); }
    }
  }
});

test("redrawing into the same frame erases the previous band (no trails)", () => {
  const ribbon = new R.Ribbon({ ...R.PRESETS.aurora, wave: 100 });
  const pixels = R.blank();
  for (let i = 0; i < 90; i++) { ribbon.advance(1 / 30); ribbon.render(pixels); }
  ribbon.setConfig({ ...R.PRESETS.aurora, wave: 0, spread: 0, glow: 0 });
  const band = ribbon.render(pixels);
  const fresh = R.blank(); ribbon.top = ribbon.bottom = 233;
  const clone = new R.Ribbon(ribbon.config); Object.assign(clone, { phase: ribbon.phase, ripplePhase: ribbon.ripplePhase, live: { ...ribbon.live } });
  clone.levels.set(ribbon.levels); clone.render(fresh);
  assert.deepEqual(pixels, fresh);
  assert(band.sentBottom - band.sentTop >= band.bottom - band.top);
});

test("the band stays well under a full-screen redraw for the default look", () => {
  const ribbon = new R.Ribbon(R.defaults());
  let worst = 0;
  const pixels = R.blank();
  for (const state of ["idle", "listening", "thinking", "talking"]) {
    ribbon.request(state);
    for (let i = 0; i < 120; i++) { ribbon.setLevels(R.simulatedVoice(i / 30)); ribbon.advance(1 / 30); worst = Math.max(worst, ribbon.render(pixels).bytes); }
  }
  assert(worst < SIZE * SIZE * 2 * 0.6, `worst ${worst} bytes`);
});

test("voice only moves the ribbon while listening or talking", () => {
  const quiet = new R.Ribbon(R.defaults()), loud = new R.Ribbon(R.defaults());
  for (const state of ["idle", "thinking"]) {
    quiet.request(state); loud.request(state);
    run(quiet, 1); run(loud, 1, () => 1);
    assert.equal(quiet.center(0, 0.3), loud.center(0, 0.3));
  }
  quiet.request("listening"); loud.request("listening");
  run(quiet, 0.5); run(loud, 0.5, () => 1);
  assert.notEqual(quiet.center(0, 0.3), loud.center(0, 0.3));
  assert(loud.voice() > 0 && quiet.voice() === 0);
});

test("state changes ease instead of jumping, and phase never runs backwards", () => {
  const ribbon = new R.Ribbon(R.defaults());
  run(ribbon, 2);
  ribbon.request("thinking");
  const before = ribbon.center(2, -0.5);
  let phase = ribbon.phase;
  ribbon.advance(1 / 60);
  assert(Math.abs(ribbon.center(2, -0.5) - before) < 4);
  for (let i = 0; i < 300; i++) { ribbon.advance(1 / 60); assert(ribbon.phase >= phase); phase = ribbon.phase; }
  assert(Math.abs(ribbon.live.speed - R.STATES.thinking.speed) < 0.01);
  assert.throws(() => ribbon.request("dancing"));
});

test("level helpers stay in range", () => {
  assert.equal(R.levelFromRms(0), 0);
  assert.equal(R.levelFromRms(1), 1);
  assert(R.levelFromRms(0.03) > 0.3 && R.levelFromRms(0.03) < 0.8);
  let env = 0;
  env = R.follow(env, 1, 0.03); assert(env > 0.6 && env < 0.7);
  env = R.follow(1, 0, 0.03); assert(env > 0.8);
  for (let t = 0; t < 20; t += 0.013) { const v = R.simulatedVoice(t, t % 3); assert(v >= 0 && v <= 1); }
});
