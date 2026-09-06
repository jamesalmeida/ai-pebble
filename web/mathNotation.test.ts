import assert from "node:assert/strict";
import { test } from "node:test";
import {
  createSpokenMathDeltaGate,
  normalizeSpokenMath,
  stableSpokenMathPrefix,
  VOICE_CRITICAL_MATH,
} from "./convex/lib.ts";

test("normalize rewrites the reported karaoke sentence", () => {
  assert.equal(
    normalizeSpokenMath("2026 plus 57 is 2083."),
    "2026 + 57 = 2083.",
  );
});

test("normalize rewrites common operator words between digits", () => {
  assert.equal(normalizeSpokenMath("35 plus 27 equals 62"), "35 + 27 = 62");
  assert.equal(normalizeSpokenMath("10 minus 3 is 7"), "10 - 3 = 7");
  assert.equal(normalizeSpokenMath("4 times 5 is 20"), "4 × 5 = 20");
  assert.equal(
    normalizeSpokenMath("8 divided by 2 equals 4"),
    "8 ÷ 2 = 4",
  );
  assert.equal(normalizeSpokenMath("2 plus 2 plus 2 is 6"), "2 + 2 + 2 = 6");
});

test("normalize leaves ordinary English and existing symbols alone", () => {
  assert.equal(normalizeSpokenMath("this is fun"), "this is fun");
  assert.equal(
    normalizeSpokenMath("plus the dragon came too"),
    "plus the dragon came too",
  );
  assert.equal(normalizeSpokenMath("I had fun times"), "I had fun times");
  assert.equal(normalizeSpokenMath("35 + 27 = 62"), "35 + 27 = 62");
  assert.equal(
    normalizeSpokenMath("Ask a parent to unpause me."),
    "Ask a parent to unpause me.",
  );
});

test("stable prefix holds an incomplete operator word", () => {
  assert.equal(stableSpokenMathPrefix("2026 plus"), "2026");
  assert.equal(stableSpokenMathPrefix("2026 plus 57 is"), "2026 + 57");
  assert.equal(
    stableSpokenMathPrefix("2026 plus 57 is 2083."),
    "2026 + 57 = 2083.",
  );
});

test("delta gate emits symbols once the phrase completes", () => {
  const gate = createSpokenMathDeltaGate();
  assert.equal(gate.push("2026"), "2026");
  assert.equal(gate.push(" plus"), "");
  assert.equal(gate.push(" 57"), " + 57");
  assert.equal(gate.push(" is"), "");
  const done = gate.finish("2026 plus 57 is 2083.");
  assert.equal(done.reply, "2026 + 57 = 2083.");
  assert.equal(done.emit, " = 2083.");
});

test("critical math rule forbids spoken operator words", () => {
  assert.match(VOICE_CRITICAL_MATH, /Never write plus/);
  assert.match(VOICE_CRITICAL_MATH, /2026 \+ 57 = 2083/);
});
