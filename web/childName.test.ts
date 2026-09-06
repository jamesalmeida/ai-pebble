import assert from "node:assert/strict";
import { test } from "node:test";
import {
  childNameInstruction,
  inferChildNameIntent,
  normalizeStoredChildName,
  validateSpokenChildName,
} from "./convex/childName.ts";

test("parent clear persists empty after trim", () => {
  assert.equal(normalizeStoredChildName("  "), "");
  assert.equal(normalizeStoredChildName("Sam"), "Sam");
  assert.equal(normalizeStoredChildName("  Ann  Marie "), "Ann Marie");
});

test("spoken names allow 1–2 words with letters, spaces, hyphens", () => {
  assert.deepEqual(validateSpokenChildName("Sam"), { ok: true, name: "Sam" });
  assert.deepEqual(validateSpokenChildName("Ann-Marie"), {
    ok: true,
    name: "Ann-Marie",
  });
  assert.deepEqual(validateSpokenChildName("Mary Jane"), {
    ok: true,
    name: "Mary Jane",
  });
});

test("spoken names reject length, words, chars, and blocked tokens", () => {
  assert.equal(validateSpokenChildName("").ok, false);
  assert.equal(validateSpokenChildName("Thisnameiswaytoolongok").ok, false);
  assert.equal(validateSpokenChildName("One Two Three").ok, false);
  assert.equal(validateSpokenChildName("Sam!").ok, false);
  assert.equal(validateSpokenChildName("stupid").ok, false);
  assert.equal(validateSpokenChildName("Daddy").ok, false);
  assert.equal(validateSpokenChildName("Grok").ok, false);
  assert.equal(validateSpokenChildName("Kill").ok, false);
});

test("infer set and clear from kid speech", () => {
  assert.deepEqual(inferChildNameIntent("Hi, my name is Sam"), {
    action: "set",
    name: "Sam",
  });
  assert.deepEqual(inferChildNameIntent("You can call me Ann-Marie."), {
    action: "set",
    name: "Ann-Marie",
  });
  assert.deepEqual(inferChildNameIntent("Don't call me that"), {
    action: "clear",
  });
  assert.deepEqual(inferChildNameIntent("I don't want a name"), {
    action: "clear",
  });
  assert.equal(inferChildNameIntent("what is two plus two?"), null);
  assert.equal(inferChildNameIntent("call me later"), null);
  assert.equal(inferChildNameIntent("my name is stupid"), null);
});

test("instructions prefer settings name or none over history", () => {
  const named = childNameInstruction("Sam");
  assert.match(named, /The child's name is Sam/);
  assert.match(named, /only source of truth/);
  const none = childNameInstruction("   ");
  assert.match(none, /No personal name is set/);
  assert.match(none, /even if an older transcript mentioned one/);
});
