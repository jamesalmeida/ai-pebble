import assert from "node:assert/strict";
import { test } from "node:test";
import {
  LATENCY_HEADER_FIRST_AUDIO,
  LATENCY_HEADER_TURN_ID,
  LATENCY_MS_MAX,
  LATENCY_TURN_ID_MAX,
  LATENCY_TURN_PROXIMITY_MS,
  clampLatencyMs,
  deviceLatencyReportHasMarks,
  mergeDeviceLatencyReport,
  newLatencyTurnId,
  pairLatencyTurns,
  parseDeviceLatencyBody,
  parseDeviceLatencyHeaders,
  parseFirmwareVersionNumber,
  parseLatencyMsHeader,
  parseLatencyTurnId,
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

test("parseDeviceLatencyHeaders reads X-Pebble-Turn-Id", () => {
  const headers = new Headers({
    [LATENCY_HEADER_FIRST_AUDIO]: "910",
    [LATENCY_HEADER_TURN_ID]: "  abcd1234ef567890  ",
  });
  assert.deepEqual(parseDeviceLatencyHeaders(headers), {
    tFirstAudioMs: 910,
    turnId: "abcd1234ef567890",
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
  assert.deepEqual(
    parseDeviceLatencyBody({
      tFirstAudioMs: 842,
      turnId: "abcd1234ef567890",
    }),
    { tFirstAudioMs: 842, turnId: "abcd1234ef567890" },
  );
  assert.deepEqual(parseDeviceLatencyBody({ turnId: "no" }), {});
  assert.deepEqual(parseDeviceLatencyBody({ turnId: "bad tid!" }), {});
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
  assert.deepEqual(
    mergeDeviceLatencyReport(
      { turnId: "headerTurnId12" },
      { tFirstAudioMs: 842, turnId: "bodyTurnId1234" },
    ),
    { tFirstAudioMs: 842, turnId: "headerTurnId12" },
  );
  assert.equal(
    deviceLatencyReportHasMarks(mergeDeviceLatencyReport({}, {})),
    false,
  );
});

test("newLatencyTurnId is a short opaque hex id", () => {
  const id = newLatencyTurnId();
  assert.equal(parseLatencyTurnId(id), id);
  assert.ok(id.length <= LATENCY_TURN_ID_MAX);
  assert.match(id, /^[0-9a-f]{16}$/);
  assert.notEqual(newLatencyTurnId(), id);
});

test("parseLatencyTurnId rejects junk and ids over 32 chars", () => {
  assert.equal(parseLatencyTurnId("abcd"), "abcd");
  assert.equal(parseLatencyTurnId("  abcd  "), "abcd");
  assert.equal(parseLatencyTurnId("a".repeat(32)), "a".repeat(32));
  assert.equal(parseLatencyTurnId("no"), undefined);
  assert.equal(parseLatencyTurnId("bad tid!"), undefined);
  assert.equal(parseLatencyTurnId("a".repeat(33)), undefined);
});

test("pairLatencyTurns joins server + device by turnId", () => {
  const turns = pairLatencyTurns([
    {
      _id: "d1",
      createdAt: 2_000,
      source: "device",
      tFirstAudioMs: 40_000,
      firmwareVersion: 32,
      turnId: "turnAAAA11111111",
    },
    {
      _id: "s1",
      createdAt: 1_000,
      source: "server",
      tFirstAudioMs: 2_100,
      tMetaMs: 12,
      turnId: "turnAAAA11111111",
    },
    {
      _id: "s2",
      createdAt: 3_000,
      source: "server",
      tFirstAudioMs: 1_800,
      turnId: "turnBBBB22222222",
    },
  ]);
  assert.equal(turns.length, 2);
  assert.equal(turns[0]?.turnId, "turnBBBB22222222");
  assert.equal(turns[0]?.complete, false);
  assert.equal(turns[0]?.serverMs, 1_800);
  assert.equal(turns[0]?.deviceMs, undefined);
  assert.equal(turns[1]?.turnId, "turnAAAA11111111");
  assert.equal(turns[1]?.complete, true);
  assert.equal(turns[1]?.serverMs, 2_100);
  assert.equal(turns[1]?.deviceMs, 40_000);
  assert.equal(turns[1]?.firmwareVersion, 32);
});

test("pairLatencyTurns uses time proximity only when turnId is missing", () => {
  const near = pairLatencyTurns([
    {
      _id: "d",
      createdAt: 50_000,
      source: "device",
      tFirstAudioMs: 9_000,
    },
    {
      _id: "s",
      createdAt: 10_000,
      source: "server",
      tFirstAudioMs: 2_000,
    },
  ]);
  assert.equal(near.length, 1);
  assert.equal(near[0]?.complete, true);
  assert.equal(near[0]?.serverMs, 2_000);
  assert.equal(near[0]?.deviceMs, 9_000);
  assert.equal(near[0]?.turnId, undefined);

  const far = pairLatencyTurns([
    {
      _id: "d",
      createdAt: LATENCY_TURN_PROXIMITY_MS + 20_000,
      source: "device",
      tFirstAudioMs: 9_000,
    },
    {
      _id: "s",
      createdAt: 1_000,
      source: "server",
      tFirstAudioMs: 2_000,
    },
  ]);
  assert.equal(far.length, 2);
  assert.equal(far.every((row) => row.complete === false), true);
});

test("fw 54 stage timings parse from the latency body and pass through merge", async () => {
  const { parseDeviceLatencyBody, mergeDeviceLatencyReport } = await import("./convex/latencyLib.ts");
  const body = parseDeviceLatencyBody({
    tFirstAudioMs: 9831,
    tWifiMs: 0,
    tTlsMs: 812,
    tUploadMs: 6400,
    tHeadersMs: 410,
    tFirstFrameMs: 1300,
    tBogusMs: 5,
  });
  assert.deepEqual(body.stages, {
    tWifiMs: 0,
    tTlsMs: 812,
    tUploadMs: 6400,
    tHeadersMs: 410,
    tFirstFrameMs: 1300,
  });
  assert.deepEqual(mergeDeviceLatencyReport({}, body).stages, body.stages);
  assert.equal(parseDeviceLatencyBody({ tFirstAudioMs: 5, tUploadMs: -1 }).stages, undefined);
});

test("fw 55 signal + failure fields parse with bounds", async () => {
  const { parseDeviceLatencyBody } = await import("./convex/latencyLib.ts");
  const ok = parseDeviceLatencyBody({
    tFirstAudioMs: 4000,
    rssiDbm: -71,
    failedAttempts: 3,
    lastFailStage: "tls",
  });
  assert.equal(ok.stages?.rssiDbm, -71);
  assert.equal(ok.stages?.failedAttempts, 3);
  assert.equal(ok.stages?.lastFailStage, "tls");
  const bad = parseDeviceLatencyBody({
    tFirstAudioMs: 4000,
    rssiDbm: 12,
    failedAttempts: 2,
    lastFailStage: "<script>",
  });
  assert.equal(bad.stages?.rssiDbm, undefined);
  assert.equal(bad.stages?.lastFailStage, undefined);
  assert.equal(bad.stages?.failedAttempts, 2);
});
