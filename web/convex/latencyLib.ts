/**
 * #89 locked Hardware contract (fw 30 glass timer).
 *
 * settings.responseTimer boolean, default false.
 * META: `"rtt": 1` when on; omit `rtt` (or `0`) when off. Never `responseTimer`.
 * Streaming devices report after first successful I2S via POST /v1/latency
 * (`X-Pebble-T-First-Audio` and/or JSON `{ tFirstAudioMs }`).
 * Server samples are request start → first AUDIO scheduled — not
 * puck-to-ear if Wi-Fi stalled before play.
 * `/v1/utter` still accepts the header for legacy/non-stream only.
 * TODO(#89 tid): App will add META `tid` when `rtt:1` to pair
 * Server+Device rows. Device will echo it on POST /v1/latency via
 * X-Pebble-Turn-Id and/or JSON (exact shape TBD — GPA). Do not
 * invent a field until that lands.
 */

export const LATENCY_HEADER_FIRST_AUDIO = "X-Pebble-T-First-Audio";

/** Ignore junk / multi-minute outliers. Same cap for device and server marks. */
export const LATENCY_MS_MAX = 600_000;

export type DeviceLatencyReport = {
  tFirstAudioMs?: number;
};

export type DeviceLatencyBody = {
  tFirstAudioMs?: number;
  firmwareVersion?: number;
};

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

export function deviceLatencyReportHasMarks(
  report: DeviceLatencyReport,
): boolean {
  return report.tFirstAudioMs !== undefined;
}

/**
 * Locked device header: `X-Pebble-T-First-Audio: <integer ms>`
 * (capture start → first audio start). Store only when responseTimer is on.
 */
export function parseDeviceLatencyHeaders(headers: Headers): DeviceLatencyReport {
  const tFirstAudioMs = parseLatencyMsHeader(
    headers.get(LATENCY_HEADER_FIRST_AUDIO),
  );
  return tFirstAudioMs !== undefined ? { tFirstAudioMs } : {};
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
 * `{ "tFirstAudioMs": <int>, "firmwareVersion": <int> }`.
 * Junk / missing fields are omitted — never throw.
 */
export function parseDeviceLatencyBody(raw: unknown): DeviceLatencyBody {
  if (raw === null || raw === undefined || typeof raw !== "object") return {};
  if (Array.isArray(raw)) return {};
  const obj = raw as Record<string, unknown>;
  const tFirstAudioMs = clampLatencyMs(asMaybeNumber(obj.tFirstAudioMs));
  const firmwareVersion = parseFirmwareVersionNumber(obj.firmwareVersion);
  const out: DeviceLatencyBody = {};
  if (tFirstAudioMs !== undefined) out.tFirstAudioMs = tFirstAudioMs;
  if (firmwareVersion !== undefined) out.firmwareVersion = firmwareVersion;
  return out;
}

/**
 * Merge header + body. Header `X-Pebble-T-First-Audio` wins when both
 * carry a valid first-audio mark. Body may supply firmwareVersion.
 */
export function mergeDeviceLatencyReport(
  header: DeviceLatencyReport,
  body: DeviceLatencyBody,
): DeviceLatencyBody {
  const tFirstAudioMs = header.tFirstAudioMs ?? body.tFirstAudioMs;
  const firmwareVersion = body.firmwareVersion;
  const out: DeviceLatencyBody = {};
  if (tFirstAudioMs !== undefined) out.tFirstAudioMs = tFirstAudioMs;
  if (firmwareVersion !== undefined) out.firmwareVersion = firmwareVersion;
  return out;
}

/** META `rtt: 1` when the desk toggle is on. Omit the key when off. */
export function wantsResponseTimer(value: boolean | undefined | null): boolean {
  return value === true;
}
