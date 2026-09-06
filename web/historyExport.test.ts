import assert from "node:assert/strict";
import { test } from "node:test";
import {
  formatHistoryJson,
  formatHistoryText,
  historyExportFilename,
  slugDeviceName,
  type HistoryExportPayload,
} from "./convex/historyExport.ts";

const payload: HistoryExportPayload = {
  deviceName: "Kitchen pebble",
  friendName: "Ara",
  exportedAt: Date.UTC(2026, 8, 6, 12, 0, 0),
  threads: [
    {
      startedAt: Date.UTC(2026, 8, 6, 10, 0, 0),
      title: "Dragon story",
      flagged: false,
      messages: [
        {
          role: "user",
          text: "tell me a story",
          createdAt: Date.UTC(2026, 8, 6, 10, 0, 1),
        },
        {
          role: "assistant",
          text: "Once upon a time…",
          createdAt: Date.UTC(2026, 8, 6, 10, 0, 5),
        },
      ],
    },
  ],
  earlier: [
    {
      role: "user",
      text: "hi",
      createdAt: Date.UTC(2026, 8, 1, 9, 0, 0),
    },
  ],
};

test("slugDeviceName sanitizes for filenames", () => {
  assert.equal(slugDeviceName("Kitchen pebble"), "Kitchen-pebble");
  assert.equal(slugDeviceName("  "), "pebble");
  assert.equal(slugDeviceName("***"), "pebble");
});

test("historyExportFilename uses UTC day and slug", () => {
  assert.equal(
    historyExportFilename("Kitchen pebble", Date.UTC(2026, 8, 6), "json"),
    "pebble-history-Kitchen-pebble-2026-09-06.json",
  );
  assert.equal(
    historyExportFilename("Porch", Date.UTC(2026, 8, 6), "txt"),
    "pebble-history-Porch-2026-09-06.txt",
  );
});

test("formatHistoryJson is parseable and includes threads", () => {
  const parsed = JSON.parse(formatHistoryJson(payload)) as {
    deviceName: string;
    threads: Array<{ title: string | null; messages: unknown[] }>;
    earlier: unknown[];
  };
  assert.equal(parsed.deviceName, "Kitchen pebble");
  assert.equal(parsed.threads[0]?.title, "Dragon story");
  assert.equal(parsed.threads[0]?.messages.length, 2);
  assert.equal(parsed.earlier.length, 1);
});

test("formatHistoryText includes title, roles, and earlier", () => {
  const text = formatHistoryText(payload);
  assert.match(text, /Pebble History — Kitchen pebble/);
  assert.match(text, /=== Dragon story ===/);
  assert.match(text, /Kid ·/);
  assert.match(text, /tell me a story/);
  assert.match(text, /Ara ·/);
  assert.match(text, /Once upon a time/);
  assert.match(text, /=== Earlier ===/);
  assert.match(text, /hi/);
});

test("empty export is explicit in text", () => {
  const text = formatHistoryText({
    ...payload,
    threads: [],
    earlier: [],
  });
  assert.match(text, /No conversations in this export/);
});
