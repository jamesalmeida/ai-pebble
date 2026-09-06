/**
 * Quiet hours / bedtime (#54). Parent desk stores one daily window.
 *
 * Storage (per device `settings`):
 * - `quietHoursEnabled` — off unless explicitly true
 * - `quietHoursStart` / `quietHoursEnd` — `HH:MM` 24h wall-clock
 * - `quietHoursTimeZone` — IANA zone (e.g. America/Los_Angeles)
 *
 * Times are wall-clock in that IANA zone, not UTC minutes. DST is handled by
 * Intl. A window that starts later than it ends wraps midnight (20:00–07:00).
 * Half-open: start inclusive, end exclusive. Equal start/end is not a window.
 *
 * Enforcement is Convex-only on `/v1/utter` (423, before WAV / STT / TTS).
 * Does not write `paused`. No device heartbeat or poll.
 */

export const DEFAULT_QUIET_HOURS_START = "20:00";
export const DEFAULT_QUIET_HOURS_END = "07:00";
export const QUIET_HOURS_423_BODY = "quiet hours";

/** Shared IANA default for quiet hours and voice-clock injection. */
export const DEFAULT_TIME_ZONE = "America/Los_Angeles";

export type QuietHoursFields = {
  quietHoursEnabled?: boolean;
  quietHoursStart?: string;
  quietHoursEnd?: string;
  quietHoursTimeZone?: string;
};

export function parseHhMm(value: string): number | null {
  const trimmed = value.trim();
  const match = /^(\d{1,2}):([0-5]\d)(?::[0-5]\d)?$/.exec(trimmed);
  if (!match) return null;
  const hour = Number(match[1]);
  const minute = Number(match[2]);
  if (!Number.isInteger(hour) || !Number.isInteger(minute)) return null;
  if (hour > 23) return null;
  return hour * 60 + minute;
}

export function formatHhMm(minutes: number): string {
  const clamped = ((minutes % 1440) + 1440) % 1440;
  const hour = Math.floor(clamped / 60);
  const minute = clamped % 60;
  return `${String(hour).padStart(2, "0")}:${String(minute).padStart(2, "0")}`;
}

export function isValidTimeZone(timeZone: string): boolean {
  const tz = timeZone.trim();
  if (!tz) return false;
  try {
    Intl.DateTimeFormat("en-US", { timeZone: tz });
    return true;
  } catch {
    return false;
  }
}

/** Settings `quietHoursTimeZone` when set; else `America/Los_Angeles`. */
export function resolveDeviceTimeZone(raw?: string | null): string {
  const tz = raw?.trim() ?? "";
  return tz && isValidTimeZone(tz) ? tz : DEFAULT_TIME_ZONE;
}

/**
 * Fresh local clock line for `/v1/utter` voice instructions + chat fallback.
 * String format only — no network. Call with the already-loaded settings zone.
 */
export function localClockInstruction(
  timeZone?: string | null,
  nowMs: number = Date.now(),
): string {
  const zone = resolveDeviceTimeZone(timeZone);
  const formatted = new Intl.DateTimeFormat("en-US", {
    timeZone: zone,
    weekday: "long",
    year: "numeric",
    month: "long",
    day: "numeric",
    hour: "numeric",
    minute: "2-digit",
    hour12: true,
  }).format(new Date(nowMs));
  return `Current local date/time: ${formatted} (${zone}). Use this for “today/tomorrow/what day is it”.`;
}

export function browserTimeZone(): string {
  try {
    const tz = Intl.DateTimeFormat().resolvedOptions().timeZone;
    return tz && isValidTimeZone(tz) ? tz : "UTC";
  } catch {
    return "UTC";
  }
}

/** Minutes since local midnight in `timeZone`, or null if the zone is unusable. */
export function minutesOfDayInTimeZone(
  nowMs: number,
  timeZone: string,
): number | null {
  if (!isValidTimeZone(timeZone)) return null;
  try {
    const parts = new Intl.DateTimeFormat("en-US", {
      timeZone: timeZone.trim(),
      hour: "numeric",
      minute: "numeric",
      hourCycle: "h23",
    }).formatToParts(new Date(nowMs));
    const hourRaw = parts.find((p) => p.type === "hour")?.value;
    const minuteRaw = parts.find((p) => p.type === "minute")?.value;
    if (hourRaw === undefined || minuteRaw === undefined) return null;
    let hour = Number(hourRaw);
    const minute = Number(minuteRaw);
    if (hour === 24) hour = 0;
    if (!Number.isInteger(hour) || !Number.isInteger(minute)) return null;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return null;
    return hour * 60 + minute;
  } catch {
    return null;
  }
}

/** Half-open daily window. `start > end` wraps midnight. Equal times are empty. */
export function isMinutesInQuietWindow(
  nowMinutes: number,
  startMinutes: number,
  endMinutes: number,
): boolean {
  if (startMinutes === endMinutes) return false;
  if (startMinutes < endMinutes) {
    return nowMinutes >= startMinutes && nowMinutes < endMinutes;
  }
  return nowMinutes >= startMinutes || nowMinutes < endMinutes;
}

export function isQuietHoursActive(
  settings: QuietHoursFields,
  nowMs: number,
): boolean {
  if (settings.quietHoursEnabled !== true) return false;
  const start = settings.quietHoursStart
    ? parseHhMm(settings.quietHoursStart)
    : null;
  const end = settings.quietHoursEnd ? parseHhMm(settings.quietHoursEnd) : null;
  const tz = settings.quietHoursTimeZone?.trim() ?? "";
  if (start === null || end === null || !tz) return false;
  const nowMinutes = minutesOfDayInTimeZone(nowMs, tz);
  if (nowMinutes === null) return false;
  return isMinutesInQuietWindow(nowMinutes, start, end);
}

/** Manual pause wins the 423 body; quiet hours is independent and does not set `paused`. */
export function utterRefuseReason(
  settings: { paused: boolean } & QuietHoursFields,
  nowMs: number,
): "paused" | "quiet" | null {
  if (settings.paused) return "paused";
  if (isQuietHoursActive(settings, nowMs)) return "quiet";
  return null;
}

export function normalizeQuietHoursInput(args: {
  enabled: boolean;
  start?: string;
  end?: string;
  timeZone?: string;
}): {
  quietHoursEnabled: boolean;
  quietHoursStart?: string;
  quietHoursEnd?: string;
  quietHoursTimeZone?: string;
} {
  const startRaw = args.start?.trim() ?? "";
  const endRaw = args.end?.trim() ?? "";
  const tzRaw = args.timeZone?.trim() ?? "";

  if (startRaw && parseHhMm(startRaw) === null) {
    throw new Error("Quiet hours start must be HH:MM");
  }
  if (endRaw && parseHhMm(endRaw) === null) {
    throw new Error("Quiet hours end must be HH:MM");
  }
  if (tzRaw && !isValidTimeZone(tzRaw)) {
    throw new Error("Quiet hours time zone is not valid");
  }

  const startMins = startRaw ? parseHhMm(startRaw) : null;
  const endMins = endRaw ? parseHhMm(endRaw) : null;
  const start = startMins !== null ? formatHhMm(startMins) : undefined;
  const end = endMins !== null ? formatHhMm(endMins) : undefined;
  const timeZone = tzRaw && isValidTimeZone(tzRaw) ? tzRaw : undefined;

  if (args.enabled) {
    if (start === undefined || end === undefined) {
      throw new Error("Quiet hours need a start and end time");
    }
    if (!timeZone) {
      throw new Error("Quiet hours need a time zone");
    }
    if (startMins === endMins) {
      throw new Error("Quiet hours start and end must differ");
    }
  }

  return {
    quietHoursEnabled: args.enabled,
    quietHoursStart: start,
    quietHoursEnd: end,
    quietHoursTimeZone: timeZone,
  };
}
