import assert from "node:assert/strict";
import { test } from "node:test";
import {
  LATENCY_HEADER_FIRST_AUDIO,
  LATENCY_MS_MAX,
  clampLatencyMs,
  deviceLatencyReportHasMarks,
  parseDeviceLatencyHeaders,
  parseLatencyMsHeader,
  wantsResponseTimer,
} from "./convex/latencyLib.ts";

test("clampLatencyMs rejects junk and outliers", () => {
  assert.equal(clampLatencyMs(undefined), undefined);
  assert.equal(clampLatencyMs(NaN), undefined);
  assert.equal(clampLatencyMs(-1), undefined);
  assert.equal(clampLatencyMs(LATENCY_MS_MAX + 1), undefined);
  assert.equal(clampLatencyMs(842.6), 843);
  assert.equal(clampLatencyMs(0), 0);
});

test("parseLatencyMsHeader reads integer milliseconds", () => {
  assert.equal(parseLatencyMsHeader(null), undefined);
  assert.equal(parseLatencyMsHeader(" 910 "), 910);
  assert.equal(parseLatencyMsHeader("nope"), undefined);
});

test("parseDeviceLatencyHeaders reads only X-Pebble-T-First-Audio", () => {
  const headers = new Headers({
    [LATENCY_HEADER_FIRST_AUDIO]: "910",
    "X-Pebble-T-Meta": "180",
    "X-Pebble-T-Report": JSON.stringify({ tFirstAudioMs: 1 }),
  });
  assert.deepEqual(parseDeviceLatencyHeaders(headers), {
    tFirstAudioMs: 910,
  });
});

test("empty or junk First-Audio header produces no marks", () => {
  assert.deepEqual(parseDeviceLatencyHeaders(new Headers()), {});
  assert.deepEqual(
    parseDeviceLatencyHeaders(
      new Headers({ [LATENCY_HEADER_FIRST_AUDIO]: "nope" }),
    ),
    {},
  );
  assert.equal(deviceLatencyReportHasMarks({}), false);
});

test("wantsResponseTimer is on only for true", () => {
  assert.equal(wantsResponseTimer(true), true);
  assert.equal(wantsResponseTimer(false), false);
  assert.equal(wantsResponseTimer(undefined), false);
});
