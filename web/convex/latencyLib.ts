/**
 * #89 response-timer header / META helpers. Pure — no Convex functions.
 * Hardware contract: see AGENTS.md **#89 response timer**.
 */

export const LATENCY_HEADER_FIRST_AUDIO = "X-Pebble-T-First-Audio";
export const LATENCY_HEADER_META = "X-Pebble-T-Meta";
export const LATENCY_HEADER_FIRST_DELTA = "X-Pebble-T-First-Delta";
export const LATENCY_HEADER_RECORD = "X-Pebble-T-Record";
/** Optional JSON object; individual headers win when both are present. */
export const LATENCY_HEADER_REPORT = "X-Pebble-T-Report";

/** Ignore junk / multi-minute outliers. Same cap for device and server marks. */
export const LATENCY_MS_MAX = 600_000;

export type DeviceLatencyReport = {
  tFirstAudioMs?: number;
  tMetaMs?: number;
  tFirstDeltaMs?: number;
  tRecordMs?: number;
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

function readReportJson(raw: string | null | undefined): DeviceLatencyReport {
  if (!raw) return {};
  try {
    const parsed: unknown = JSON.parse(raw);
    if (!parsed || typeof parsed !== "object") return {};
    const rec = parsed as Record<string, unknown>;
    return {
      tFirstAudioMs: clampLatencyMs(
        typeof rec.tFirstAudioMs === "number" ? rec.tFirstAudioMs : undefined,
      ),
      tMetaMs: clampLatencyMs(
        typeof rec.tMetaMs === "number" ? rec.tMetaMs : undefined,
      ),
      tFirstDeltaMs: clampLatencyMs(
        typeof rec.tFirstDeltaMs === "number" ? rec.tFirstDeltaMs : undefined,
      ),
      tRecordMs: clampLatencyMs(
        typeof rec.tRecordMs === "number" ? rec.tRecordMs : undefined,
      ),
    };
  } catch {
    return {};
  }
}

/** Prefer a header mark over the same field in `X-Pebble-T-Report`. */
function pickMark(
  header: number | undefined,
  fromJson: number | undefined,
): number | undefined {
  return header !== undefined ? header : fromJson;
}

export function deviceLatencyReportHasMarks(
  report: DeviceLatencyReport,
): boolean {
  return (
    report.tFirstAudioMs !== undefined ||
    report.tMetaMs !== undefined ||
    report.tFirstDeltaMs !== undefined ||
    report.tRecordMs !== undefined
  );
}

/**
 * Device timings on `/v1/utter`. First-audio of this turn is not known at POST
 * time — Hardware piggybacks `X-Pebble-T-First-Audio` on the **next** utter.
 */
export function parseDeviceLatencyHeaders(headers: Headers): DeviceLatencyReport {
  const fromJson = readReportJson(headers.get(LATENCY_HEADER_REPORT));
  const report: DeviceLatencyReport = {
    tFirstAudioMs: pickMark(
      parseLatencyMsHeader(headers.get(LATENCY_HEADER_FIRST_AUDIO)),
      fromJson.tFirstAudioMs,
    ),
    tMetaMs: pickMark(
      parseLatencyMsHeader(headers.get(LATENCY_HEADER_META)),
      fromJson.tMetaMs,
    ),
    tFirstDeltaMs: pickMark(
      parseLatencyMsHeader(headers.get(LATENCY_HEADER_FIRST_DELTA)),
      fromJson.tFirstDeltaMs,
    ),
    tRecordMs: pickMark(
      parseLatencyMsHeader(headers.get(LATENCY_HEADER_RECORD)),
      fromJson.tRecordMs,
    ),
  };
  return deviceLatencyReportHasMarks(report) ? report : {};
}

/** META `rtt: 1` when the desk toggle is on. Omit the key when off. */
export function wantsResponseTimer(value: boolean | undefined | null): boolean {
  return value === true;
}
