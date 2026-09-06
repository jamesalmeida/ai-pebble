/**
 * #89 locked Hardware contract (fw 30 glass timer).
 *
 * settings.responseTimer boolean, default false.
 * META: `"rtt": 1` when on; omit `rtt` (or `0`) when off. Never `responseTimer`.
 * Device may send `X-Pebble-T-First-Audio: <integer ms>` only.
 */

export const LATENCY_HEADER_FIRST_AUDIO = "X-Pebble-T-First-Audio";

/** Ignore junk / multi-minute outliers. Same cap for device and server marks. */
export const LATENCY_MS_MAX = 600_000;

export type DeviceLatencyReport = {
  tFirstAudioMs?: number;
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

/** META `rtt: 1` when the desk toggle is on. Omit the key when off. */
export function wantsResponseTimer(value: boolean | undefined | null): boolean {
  return value === true;
}
