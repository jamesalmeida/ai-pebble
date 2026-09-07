const test = require("node:test");
const assert = require("node:assert/strict");
const { Motion, states, speeds } = require("./transition-model.js");
function run(model, seconds) {
  for (let i = 0; i < seconds * 120; i++) model.advance(1 / 120);
}
test("state changes happen only while geometry is hidden inside the core", () => {
  for (const from of states) for (const to of states) {
    const m = new Motion(); m.request(from, true); m.request(to);
    for (let i = 0; i < 180; i++) {
      const before = m.current, phase = m.phase;
      m.advance(1 / 120);
      assert(m.scale > 0 && m.scale <= 1.001);
      assert(m.phase >= phase);
      if (before !== m.current) assert(m.scale < 0.15);
    }
    assert.equal(m.current, to);
  }
});
test("rapid input keeps the pose and velocity, then uses the latest request", () => {
  const m = new Motion(); m.request("listening"); run(m, 0.3);
  const pose = [m.scale, m.velocity, m.phase];
  m.request("startup"); m.request("idle"); m.request("thinking");
  assert.deepEqual([m.scale, m.velocity, m.phase], pose);
  run(m, 1.5); assert.equal(m.current, "thinking"); assert.equal(m.stage, "rest");
  assert(m.speed > speeds.idle * 2);
});
test("startup automatically hands off to idle through the same transition", () => {
  const m = new Motion(); m.request("startup"); run(m, 4);
  assert.equal(m.current, "idle"); assert.equal(m.stage, "rest");
});
test("immediate selection settles even if the same target was mid-transition", () => {
  const m = new Motion(); m.request("thinking"); run(m, 0.1);
  m.request("thinking", true);
  assert.equal(m.current, "thinking"); assert.equal(m.scale, 1); assert.equal(m.stage, "rest");
});
test("both pace extremes converge and a background-tab time jump is bounded", () => {
  for (const duration of [320, 900]) {
    const m = new Motion(); m.duration = duration; m.request("thinking"); run(m, 2);
    assert.equal(m.current, "thinking"); assert.equal(m.stage, "rest");
    const phase = m.phase; m.advance(3600); assert(m.phase - phase < 0.1);
  }
});
