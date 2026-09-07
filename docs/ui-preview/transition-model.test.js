const test = require("node:test");
const assert = require("node:assert/strict");
const { Motion, speeds } = require("./transition-model.js");
function run(model, seconds) {
  for (let i = 0; i < seconds * 120; i++) model.advance(1 / 120);
}
test("normal state changes preserve the outer orbit and blend speed/activity", () => {
  for (const from of ["idle", "listening", "thinking", "talking"]) for (const to of ["idle", "listening", "thinking", "talking"]) {
    const m = new Motion(); m.request(from, true);
    const pose = [m.phase, m.speed, m.activity]; m.request(to);
    assert.deepEqual([m.phase, m.speed, m.activity], pose);
    for (let i = 0; i < 240; i++) {
      const phase = m.phase; m.advance(1 / 120);
      assert.equal(m.scale, 1); assert.equal(m.velocity, 0); assert(m.phase >= phase);
      assert(m.activity >= 0 && m.activity <= 1);
    }
    assert.equal(m.current, to); assert.equal(m.stage, "rest");
    assert(Math.abs(m.speed - speeds[to]) < 0.005);
    assert(Math.abs(m.activity - (["listening", "talking"].includes(to) ? 1 : 0)) < 0.005);
  }
  assert(speeds.listening < speeds.idle); assert(speeds.thinking > speeds.idle * 2);
});
test("rapid input retargets without restarting the phase, speed or center fade", () => {
  const m = new Motion(); m.request("listening"); run(m, 0.1);
  const pose = [m.scale, m.phase, m.speed, m.activity];
  m.request("thinking"); m.request("listening"); m.request("thinking");
  assert.deepEqual([m.scale, m.phase, m.speed, m.activity], pose);
  run(m, 2); assert.equal(m.current, "thinking"); assert.equal(m.stage, "rest");
  assert(m.activity < 0.005);
});
test("only startup handoff contracts and swaps geometry while hidden", () => {
  const m = new Motion(); m.request("startup"); let swapped = false, contracted = false;
  for (let i = 0; i < 480; i++) {
    const before = m.current; m.advance(1 / 120);
    if (m.scale < 0.5) contracted = true;
    if (before !== m.current) { assert(m.scale < 0.15); swapped = true; }
  }
  assert(swapped && contracted); assert.equal(m.current, "idle"); assert.equal(m.stage, "rest");
  m.request("listening"); run(m, 2); assert.equal(m.scale, 1);
});
test("a new request during startup expansion follows latest intent without contracting again", () => {
  const m = new Motion(); m.request("startup");
  while (m.stage !== "expand") m.advance(1 / 120);
  const pose = [m.scale, m.velocity, m.phase]; m.request("listening");
  assert.deepEqual([m.scale, m.velocity, m.phase], pose); assert.equal(m.stage, "expand");
  run(m, 2); assert.equal(m.current, "listening"); assert.equal(m.scale, 1);
});
test("paused selection settles immediately, including the same in-flight target", () => {
  const m = new Motion(); m.request("listening"); run(m, 0.1); m.request("listening", true);
  assert.equal(m.activity, 1); assert.equal(m.speed, speeds.listening); assert.equal(m.scale, 1);
  assert.equal(m.labels.listening, 1); assert.equal(m.stage, "rest");
});
test("pace extremes converge and background time jumps are bounded", () => {
  for (const duration of [320, 900]) {
    const m = new Motion(); m.duration = duration; m.request("thinking"); run(m, 2);
    assert.equal(m.current, "thinking"); assert.equal(m.stage, "rest");
    const phase = m.phase; m.advance(3600); assert(m.phase - phase < 0.1);
  }
});

test("Thinking to Talking brings back the same inner activity and slows the orbit", () => {
  const m = new Motion(); m.request("thinking", true); m.request("talking"); run(m, 0.2);
  assert(m.speed < speeds.thinking && m.speed > speeds.talking);
  assert(m.activity > 0 && m.activity < 1); assert.equal(m.scale, 1);
  run(m, 2); assert(m.activity > 0.995); assert.equal(m.current, "talking");
  m.request("idle"); run(m, 2); assert(m.activity < 0.005); assert.equal(m.scale, 1);
});
