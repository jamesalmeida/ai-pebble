import assert from "node:assert/strict";
import { test } from "node:test";
import {
  filterEarlierMessages,
  filterHistoryThreads,
  normalizeHistorySearch,
  textMatchesNeedle,
  timestampInRange,
} from "./convex/historyFilter.ts";

test("normalizeHistorySearch trims, lowercases, and caps length", () => {
  assert.equal(normalizeHistorySearch("  Dragon  "), "dragon");
  assert.equal(normalizeHistorySearch(undefined), "");
  assert.equal(normalizeHistorySearch("   "), "");
  assert.equal(normalizeHistorySearch("x".repeat(100)).length, 80);
});

test("textMatchesNeedle is case-insensitive substring", () => {
  assert.equal(textMatchesNeedle("Dragon Story Time", "story"), true);
  assert.equal(textMatchesNeedle("hello", "HELLO"), true);
  assert.equal(textMatchesNeedle("hello", ""), false);
  assert.equal(textMatchesNeedle("hello", "world"), false);
});

test("timestampInRange treats missing bounds as open", () => {
  assert.equal(timestampInRange(50), true);
  assert.equal(timestampInRange(50, 40), true);
  assert.equal(timestampInRange(50, 60), false);
  assert.equal(timestampInRange(50, undefined, 60), true);
  assert.equal(timestampInRange(50, undefined, 40), false);
  assert.equal(timestampInRange(50, 40, 60), true);
});

test("filterHistoryThreads matches title or message text", () => {
  const threads = [
    {
      title: "Dragon story",
      startedAt: 100,
      messages: [{ text: "tell me a story", createdAt: 110 }],
    },
    {
      title: "Math homework",
      startedAt: 200,
      messages: [{ text: "what is 2 + 2", createdAt: 210 }],
    },
  ];
  const byTitle = filterHistoryThreads(threads, { q: "dragon" });
  assert.equal(byTitle.length, 1);
  assert.equal(byTitle[0]?.title, "Dragon story");

  const byText = filterHistoryThreads(threads, { q: "2 + 2" });
  assert.equal(byText.length, 1);
  assert.equal(byText[0]?.title, "Math homework");

  assert.equal(filterHistoryThreads(threads, { q: "nope" }).length, 0);
  assert.equal(filterHistoryThreads(threads, { q: "  " }).length, 2);
});

test("filterHistoryThreads and earlier respect date range", () => {
  const threads = [
    {
      title: "Monday",
      startedAt: 1_000,
      messages: [{ text: "hi", createdAt: 1_100 }],
    },
    {
      title: "Tuesday",
      startedAt: 2_000,
      messages: [{ text: "yo", createdAt: 2_100 }],
    },
  ];
  const monday = filterHistoryThreads(threads, { fromMs: 900, toMs: 1_500 });
  assert.equal(monday.length, 1);
  assert.equal(monday[0]?.title, "Monday");

  const inverted = filterHistoryThreads(threads, { fromMs: 3_000, toMs: 1 });
  assert.equal(inverted.length, 0);

  const earlier = [
    { text: "old", createdAt: 500 },
    { text: "new", createdAt: 3_000 },
  ];
  const mid = filterEarlierMessages(earlier, { fromMs: 400, toMs: 600 });
  assert.equal(mid.length, 1);
  assert.equal(mid[0]?.text, "old");
});
