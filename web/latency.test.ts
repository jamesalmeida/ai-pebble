import assert from "node:assert/strict";
import { test } from "node:test";
import {
  LATENCY_HEADER_FIRST_AUDIO,
  LATENCY_MS_MAX,
  clampLatencyMs,
  deviceLatencyReportHasMarks,
  mergeDeviceLatencyReport,
  parseDeviceLatencyBody,
  parseDeviceLatencyHeaders,
  parseFirmwareVersionNumber,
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

test("parseDeviceLatencyBody reads tFirstAudioMs and firmwareVersion", () => {
  assert.deepEqual(parseDeviceLatencyBody(undefined), {});
  assert.deepEqual(parseDeviceLatencyBody("nope"), {});
  assert.deepEqual(parseDeviceLatencyBody([]), {});
  assert.deepEqual(
    parseDeviceLatencyBody({ tFirstAudioMs: 910, firmwareVersion: 30 }),
    { tFirstAudioMs: 910, firmwareVersion: 30 },
  );
  assert.deepEqual(parseDeviceLatencyBody({ tFirstAudioMs: " 842 " }), {
    tFirstAudioMs: 842,
  });
  assert.deepEqual(parseDeviceLatencyBody({ tFirstAudioMs: -1 }), {});
  assert.deepEqual(parseDeviceLatencyBody({ firmwareVersion: 0 }), {});
});

test("parseFirmwareVersionNumber matches the utter header range", () => {
  assert.equal(parseFirmwareVersionNumber(30), 30);
  assert.equal(parseFirmwareVersionNumber(" 29 "), 29);
  assert.equal(parseFirmwareVersionNumber(0), undefined);
  assert.equal(parseFirmwareVersionNumber(1_000_000), undefined);
});

test("mergeDeviceLatencyReport prefers the First-Audio header", () => {
  assert.deepEqual(
    mergeDeviceLatencyReport({ tFirstAudioMs: 910 }, { tFirstAudioMs: 1 }),
    { tFirstAudioMs: 910 },
  );
  assert.deepEqual(
    mergeDeviceLatencyReport({}, { tFirstAudioMs: 842, firmwareVersion: 30 }),
    { tFirstAudioMs: 842, firmwareVersion: 30 },
  );
  assert.equal(
    deviceLatencyReportHasMarks(mergeDeviceLatencyReport({}, {})),
    false,
  );
});
