import assert from "node:assert/strict";
import { test } from "node:test";
import {
  LATENCY_HEADER_FIRST_AUDIO,
  LATENCY_HEADER_FIRST_DELTA,
  LATENCY_HEADER_META,
  LATENCY_HEADER_RECORD,
  LATENCY_HEADER_REPORT,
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

test("parseDeviceLatencyHeaders prefers individual headers over JSON", () => {
  const headers = new Headers({
    [LATENCY_HEADER_FIRST_AUDIO]: "910",
    [LATENCY_HEADER_META]: "180",
    [LATENCY_HEADER_FIRST_DELTA]: "400",
    [LATENCY_HEADER_RECORD]: "1500",
    [LATENCY_HEADER_REPORT]: JSON.stringify({
      tFirstAudioMs: 1,
      tMetaMs: 2,
      tFirstDeltaMs: 3,
      tRecordMs: 4,
    }),
  });
  assert.deepEqual(parseDeviceLatencyHeaders(headers), {
    tFirstAudioMs: 910,
    tMetaMs: 180,
    tFirstDeltaMs: 400,
    tRecordMs: 1500,
  });
});

test("X-Pebble-T-Report fills missing header fields", () => {
  const headers = new Headers({
    [LATENCY_HEADER_REPORT]: JSON.stringify({ tFirstAudioMs: 1234 }),
  });
  assert.deepEqual(parseDeviceLatencyHeaders(headers), {
    tFirstAudioMs: 1234,
    tMetaMs: undefined,
    tFirstDeltaMs: undefined,
    tRecordMs: undefined,
  });
  assert.equal(
    deviceLatencyReportHasMarks(parseDeviceLatencyHeaders(headers)),
    true,
  );
});

test("empty or junk timing headers produce no marks", () => {
  assert.deepEqual(parseDeviceLatencyHeaders(new Headers()), {});
  assert.deepEqual(
    parseDeviceLatencyHeaders(
      new Headers({ [LATENCY_HEADER_REPORT]: "not-json" }),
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
