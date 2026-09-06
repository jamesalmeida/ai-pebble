import assert from "node:assert/strict";
import { test } from "node:test";
import {
  TITLE_MAX_CHARS,
  TITLE_MAX_WORDS,
  isUsableTitleSource,
  sanitizeThreadTitle,
  threadHasTitle,
} from "./convex/threadTitle.ts";

test("sanitize accepts a 3–6 word kid-safe title", () => {
  assert.equal(sanitizeThreadTitle("dinosaur story time"), "Dinosaur Story Time");
  assert.equal(
    sanitizeThreadTitle("Adding Two Plus Two"),
    "Adding Two Plus Two",
  );
  assert.equal(
    sanitizeThreadTitle('"A Fun Space Adventure!"'),
    "A Fun Space Adventure",
  );
});

test("sanitize clips to six words and title-cases", () => {
  assert.equal(
    sanitizeThreadTitle("one two three four five six seven"),
    "One Two Three Four Five Six",
  );
  const six = sanitizeThreadTitle("one two three four five six");
  assert.ok(six);
  assert.equal(six.split(" ").length, TITLE_MAX_WORDS);
});

test("sanitize rejects short, empty, or unsafe titles", () => {
  assert.equal(sanitizeThreadTitle(""), null);
  assert.equal(sanitizeThreadTitle("too short"), null);
  assert.equal(sanitizeThreadTitle("the wifi password is"), null);
  assert.equal(sanitizeThreadTitle("talking about porn now"), null);
  assert.equal(sanitizeThreadTitle("visit https://evil.example"), null);
  assert.equal(sanitizeThreadTitle("x".repeat(TITLE_MAX_CHARS + 8)), null);
});

test("isUsableTitleSource skips catch-all and tiny text", () => {
  assert.equal(isUsableTitleSource("I didn't catch that."), false);
  assert.equal(isUsableTitleSource("hi"), false);
  assert.equal(isUsableTitleSource("tell me a dinosaur story"), true);
});

test("threadHasTitle treats blank as empty", () => {
  assert.equal(threadHasTitle(undefined), false);
  assert.equal(threadHasTitle(""), false);
  assert.equal(threadHasTitle("   "), false);
  assert.equal(threadHasTitle("Dinosaur Story Time"), true);
});
