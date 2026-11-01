/**
 * #89 locked Hardware contract (fw 30 glass + fw 31 POST + fw 34 tid echo).
 *
 * settings.responseTimer boolean, default false.
 * META: `"rtt": 1` when on; omit `rtt` (or `0`) when off. Never `responseTimer`.
 * When `rtt: 1`, META includes `"tid":"<opaque ≤32 chars>"` (mint once per utter).
 * Omit `tid` when `rtt` is off. Never META `turn` / `requestId` — `tid` only.
 * Streaming devices report after first successful I2S via POST /v1/latency
 * (`X-Pebble-T-First-Audio` and/or JSON `{ tFirstAudioMs }`).
 * Echo META `tid` as `X-Pebble-Turn-Id` and/or JSON `turnId`.
 * Server samples are request start → first AUDIO scheduled — not
 * puck-to-ear if Wi-Fi stalled before play.
 * `/v1/utter` still accepts the First-Audio header for legacy/non-stream only.
 * Locked (#89 tid, fw 34): when `rtt:1`, META includes `"tid":"<opaque ≤32>"`
 * (mint once per utter). Device echoes it on POST /v1/latency via
 * `X-Pebble-Turn-Id` and/or JSON `"turnId"`. App pairs Server+Device by `turnId`.
 * Missing `tid` / turnId stays valid — desk may pair old samples by time.
 */

export const LATENCY_HEADER_FIRST_AUDIO = "X-Pebble-T-First-Audio";
export const LATENCY_HEADER_TURN_ID = "X-Pebble-Turn-Id";

/** Ignore junk / multi-minute outliers. Same cap for device and server marks. */
export const LATENCY_MS_MAX = 600_000;

/** Locked META `tid` / POST echo: opaque, ≤32 chars. Convex mints 16 hex. */
export const LATENCY_TURN_ID_MAX = 32;

/** Old samples without `turnId` may pair if both sides land within this window. */
export const LATENCY_TURN_PROXIMITY_MS = 180_000;

export type DeviceLatencyReport = {
  tFirstAudioMs?: number;
  turnId?: string;
};

/**
 * fw 54: per-stage device timings for one turn (ms), sent in the
 * existing POST /v1/latency body after playback. -1 / absent = not reached.
 */
export const DEVICE_STAGE_KEYS = [
  "tWifiMs",
  "tTlsMs",
  "tUploadMs",
  "tHeadersMs",
  "tFirstFrameMs",
] as const;
export type DeviceStageKey = (typeof DEVICE_STAGE_KEYS)[number];
export type DeviceStages = Partial<Record<DeviceStageKey, number>> & {
  /** fw 55: Wi-Fi signal (dBm, negative) when the request went out. */
  rssiDbm?: number;
  /** fw 55: net? failures on the puck since the previous report. */
  failedAttempts?: number;
  /** fw 55: step the last of those failures died in. */
  lastFailStage?: string;
};

const FAIL_STAGES = new Set(["wifi", "config", "tls", "upload", "headers", "http", "body", "body-error"]);

export type DeviceLatencyBody = {
  tFirstAudioMs?: number;
  firmwareVersion?: number;
  turnId?: string;
  stages?: DeviceStages;
};

export function parseDeviceStages(obj: Record<string, unknown>): DeviceStages | undefined {
  const stages: DeviceStages = {};
  for (const key of DEVICE_STAGE_KEYS) {
    const v = clampLatencyMs(asMaybeNumber(obj[key]));
    if (v !== undefined) stages[key] = v;
  }
  const rssi = asMaybeNumber(obj.rssiDbm);
  if (rssi !== undefined && Number.isInteger(rssi) && rssi < 0 && rssi >= -127) {
    stages.rssiDbm = rssi;
  }
  const fails = asMaybeNumber(obj.failedAttempts);
  if (fails !== undefined && Number.isInteger(fails) && fails > 0 && fails <= 1000) {
    stages.failedAttempts = fails;
    if (typeof obj.lastFailStage === "string" && FAIL_STAGES.has(obj.lastFailStage)) {
      stages.lastFailStage = obj.lastFailStage;
    }
  }
  return Object.keys(stages).length ? stages : undefined;
}

export function clampLatencyMs(
  n: number | null | undefined,
): number | undefined {
  if (typeof n !== "number" || !Number.isFinite(n)) return undefined;
  const rounded = Math.round(n);
  if (rounded < 0 || rounded > LATENCY_MS_MAX) return undefined;
  return rounded;
}

export function parseLatencyMsHeader(
  raw: string | null | undefined,
): number | undefined {
  if (raw === null || raw === undefined) return undefined;
  const trimmed = raw.trim();
  if (!trimmed) return undefined;
  return clampLatencyMs(Number(trimmed));
}

/** Sync, no I/O — safe to mint before META. Opaque ≤32 (16 hex, no dashes). */
export function newLatencyTurnId(): string {
  return crypto.randomUUID().replace(/-/g, "").slice(0, 16);
}

export function parseLatencyTurnId(
  raw: unknown,
): string | undefined {
  if (typeof raw !== "string") return undefined;
  const trimmed = raw.trim();
  if (trimmed.length < 4 || trimmed.length > LATENCY_TURN_ID_MAX) {
    return undefined;
  }
  if (!/^[A-Za-z0-9_-]+$/.test(trimmed)) return undefined;
  return trimmed;
}

export function deviceLatencyReportHasMarks(
  report: DeviceLatencyReport,
): boolean {
  return report.tFirstAudioMs !== undefined;
}

/**
 * Locked device header: `X-Pebble-T-First-Audio: <integer ms>`
 * (capture start → first audio start). Optional `X-Pebble-Turn-Id`.
 * Store only when responseTimer is on.
 */
export function parseDeviceLatencyHeaders(headers: Headers): DeviceLatencyReport {
  const tFirstAudioMs = parseLatencyMsHeader(
    headers.get(LATENCY_HEADER_FIRST_AUDIO),
  );
  const turnId = parseLatencyTurnId(headers.get(LATENCY_HEADER_TURN_ID));
  const out: DeviceLatencyReport = {};
  if (tFirstAudioMs !== undefined) out.tFirstAudioMs = tFirstAudioMs;
  if (turnId !== undefined) out.turnId = turnId;
  return out;
}

/** Same integer range as Convex `X-Pebble-Firmware` / `recordSample`. */
export function parseFirmwareVersionNumber(
  raw: unknown,
): number | undefined {
  if (typeof raw === "number") {
    if (!Number.isInteger(raw) || raw < 1 || raw > 999_999) return undefined;
    return raw;
  }
  if (typeof raw !== "string") return undefined;
  const trimmed = raw.trim();
  if (!trimmed) return undefined;
  const n = Number(trimmed);
  if (!Number.isInteger(n) || n < 1 || n > 999_999) return undefined;
  return n;
}

function asMaybeNumber(raw: unknown): number | undefined {
  if (typeof raw === "number") return raw;
  if (typeof raw === "string") return Number(raw.trim());
  return undefined;
}

/**
 * Optional JSON body for POST /v1/latency:
 * `{ "tFirstAudioMs": <int>, "firmwareVersion": <int>, "turnId": "<tid>" }`.
 * Junk / missing fields are omitted — never throw.
 */
export function parseDeviceLatencyBody(raw: unknown): DeviceLatencyBody {
  if (raw === null || raw === undefined || typeof raw !== "object") return {};
  if (Array.isArray(raw)) return {};
  const obj = raw as Record<string, unknown>;
  const tFirstAudioMs = clampLatencyMs(asMaybeNumber(obj.tFirstAudioMs));
  const firmwareVersion = parseFirmwareVersionNumber(obj.firmwareVersion);
  const turnId = parseLatencyTurnId(obj.turnId);
  const out: DeviceLatencyBody = {};
  if (tFirstAudioMs !== undefined) out.tFirstAudioMs = tFirstAudioMs;
  if (firmwareVersion !== undefined) out.firmwareVersion = firmwareVersion;
  if (turnId !== undefined) out.turnId = turnId;
  const stages = parseDeviceStages(obj);
  if (stages) out.stages = stages;
  return out;
}

/**
 * Merge header + body. Header `X-Pebble-T-First-Audio` / `X-Pebble-Turn-Id`
 * win when both carry a valid value. Body may supply firmwareVersion.
 */
export function mergeDeviceLatencyReport(
  header: DeviceLatencyReport,
  body: DeviceLatencyBody,
): DeviceLatencyBody {
  const tFirstAudioMs = header.tFirstAudioMs ?? body.tFirstAudioMs;
  const turnId = header.turnId ?? body.turnId;
  const firmwareVersion = body.firmwareVersion;
  const out: DeviceLatencyBody = {};
  if (tFirstAudioMs !== undefined) out.tFirstAudioMs = tFirstAudioMs;
  if (turnId !== undefined) out.turnId = turnId;
  if (firmwareVersion !== undefined) out.firmwareVersion = firmwareVersion;
  if (body.stages) out.stages = body.stages;
  return out;
}

/** META `rtt: 1` when the desk toggle is on. Omit the key when off. */
export function wantsResponseTimer(value: boolean | undefined | null): boolean {
  return value === true;
}

export type LatencyTurnInput = {
  _id: string;
  createdAt: number;
  source: "device" | "server";
  tFirstAudioMs?: number;
  tMetaMs?: number;
  firmwareVersion?: number;
  turnId?: string;
  voiceEngine?: string;
  stages?: DeviceStages;
};

export type LatencyTurn = {
  key: string;
  turnId?: string;
  createdAt: number;
  firmwareVersion?: number;
  serverMs?: number;
  deviceMs?: number;
  serverMetaMs?: number;
  voiceEngine?: string;
  deviceStages?: DeviceStages;
  complete: boolean;
};

function latencyTurnFromParts(
  key: string,
  server: LatencyTurnInput | undefined,
  device: LatencyTurnInput | undefined,
  turnId?: string,
): LatencyTurn {
  const createdAt = Math.max(server?.createdAt ?? 0, device?.createdAt ?? 0);
  const firmwareVersion = device?.firmwareVersion ?? server?.firmwareVersion;
  const turn: LatencyTurn = {
    key,
    createdAt,
    complete: server !== undefined && device !== undefined,
  };
  if (turnId !== undefined) turn.turnId = turnId;
  if (firmwareVersion !== undefined) turn.firmwareVersion = firmwareVersion;
  if (server?.tFirstAudioMs !== undefined) turn.serverMs = server.tFirstAudioMs;
  if (device?.tFirstAudioMs !== undefined) turn.deviceMs = device.tFirstAudioMs;
  if (server?.tMetaMs !== undefined) turn.serverMetaMs = server.tMetaMs;
  if (server?.voiceEngine) turn.voiceEngine = server.voiceEngine;
  if (device?.stages) turn.deviceStages = device.stages;
  return turn;
}

/**
 * One desk card per talk. Prefer `turnId`. Samples without it (old firmware
 * / leftover rows) may pair a server + device within LATENCY_TURN_PROXIMITY_MS.
 */
export function pairLatencyTurns(samples: LatencyTurnInput[]): LatencyTurn[] {
  const byTurn = new Map<
    string,
    { server?: LatencyTurnInput; device?: LatencyTurnInput }
  >();
  const orphans: LatencyTurnInput[] = [];

  for (const sample of samples) {
    const turnId = parseLatencyTurnId(sample.turnId);
    if (!turnId) {
      orphans.push(sample);
      continue;
    }
    const group = byTurn.get(turnId) ?? {};
    if (sample.source === "server") {
      if (!group.server || sample.createdAt >= group.server.createdAt) {
        group.server = sample;
      }
    } else if (!group.device || sample.createdAt >= group.device.createdAt) {
      group.device = sample;
    }
    byTurn.set(turnId, group);
  }

  const used = new Set<string>();
  const proximity: LatencyTurn[] = [];
  const servers = orphans
    .filter((row) => row.source === "server")
    .sort((a, b) => b.createdAt - a.createdAt);
  const devices = orphans.filter((row) => row.source === "device");

  for (const server of servers) {
    let best: LatencyTurnInput | undefined;
    let bestDist = LATENCY_TURN_PROXIMITY_MS + 1;
    for (const device of devices) {
      if (used.has(device._id)) continue;
      const dist = Math.abs(device.createdAt - server.createdAt);
      if (dist <= LATENCY_TURN_PROXIMITY_MS && dist < bestDist) {
        best = device;
        bestDist = dist;
      }
    }
    if (!best) continue;
    used.add(server._id);
    used.add(best._id);
    proximity.push(
      latencyTurnFromParts(`prox:${server._id}:${best._id}`, server, best),
    );
  }

  const leftover = orphans
    .filter((row) => !used.has(row._id))
    .map((row) =>
      row.source === "server"
        ? latencyTurnFromParts(row._id, row, undefined)
        : latencyTurnFromParts(row._id, undefined, row),
    );

  const keyed = [...byTurn.entries()].map(([turnId, group]) =>
    latencyTurnFromParts(turnId, group.server, group.device, turnId),
  );

  return [...keyed, ...proximity, ...leftover].sort(
    (a, b) => b.createdAt - a.createdAt,
  );
}
