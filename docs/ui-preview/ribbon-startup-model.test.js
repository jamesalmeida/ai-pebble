const test = require("node:test");
const assert = require("node:assert/strict");
const S = require("./ribbon-startup-model.js");
const R = require("./ribbon-model.js");

test("every option waits as long as setup takes, never showing Hold to talk early", () => {
  for (const o of S.options) for (const t of [0, 0.3, 1, 2.5, 5, 9]) {
    const p = o.pose(t, Infinity);
    assert.equal(p.captions.hold, 0, `${o.id} at ${t}`);
    assert.equal(p.captions.starting, 1);
    for (const k of ["amp", "bright", "spread", "speed", "fanBase"]) assert(Number.isFinite(p[k]), `${o.id} ${k}`);
    assert(p.bright > 0.2 && p.bright < 1.3);
  }
});

test("every option ends exactly on the Idle look, for quick and slow setups", () => {
  for (const o of S.options) for (const readyAt of [0.2, 1, 3, 8]) {
    const p = o.pose(readyAt + o.settle + 0.01, readyAt);
    for (const k of ["amp", "bright", "spread", "speed", "fanBase"]) {
      assert(Math.abs(p[k] - S.IDLE[k]) < 1e-6, `${o.id} ${k}=${p[k]} after ready at ${readyAt}`);
    }
    assert.equal(p.offset, null, `${o.id} offset`);
    assert.equal(p.gain, null, `${o.id} gain`);
    assert.equal(p.captions.hold, 1);
  }
});

test("the hand-off moves smoothly (no jumps frame to frame)", () => {
  for (const o of S.options) {
    const readyAt = 2.2;
    let prev = o.pose(0, readyAt);
    for (let t = 1 / 60; t < readyAt + o.settle + 0.5; t += 1 / 60) {
      const p = o.pose(t, readyAt);
      assert(Math.abs(p.amp - prev.amp) < 0.05, `${o.id} amp jump at ${t.toFixed(2)}`);
      assert(Math.abs(p.bright - prev.bright) < 0.06, `${o.id} bright jump at ${t.toFixed(2)}`);
      assert(Math.abs(p.fanBase - prev.fanBase) < 4, `${o.id} gap jump at ${t.toFixed(2)}`);
      prev = p;
    }
  }
});

test("poses render inside the round glass and light something", () => {
  for (const o of S.options) for (const t of [0.4, 1.5, 3.2]) {
    const ribbon = new R.Ribbon(R.defaults());
    ribbon.advance(1 / 30);
    const opts = S.apply(ribbon, o.pose(t, 2.2));
    const px = R.blank();
    ribbon.render(px, opts);
    let lit = 0;
    for (let y = 0; y < 466; y += 2) for (let x = 0; x < 466; x += 2) {
      const p = (y * 466 + x) * 4;
      if (px[p] + px[p + 1] + px[p + 2] === 0) continue;
      lit++;
      const dx = x + 0.5 - 233, dy = y + 0.5 - 233;
      assert(dx * dx + dy * dy <= 234 * 234, `${o.id} outside glass`);
    }
    assert(lit > 50, `${o.id} at ${t} lit ${lit}`);
  }
});
