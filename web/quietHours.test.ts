import assert from "node:assert/strict";
import { test } from "node:test";
import {
  DEFAULT_QUIET_HOURS_END,
  DEFAULT_QUIET_HOURS_START,
  DEFAULT_TIME_ZONE,
  QUIET_HOURS_423_BODY,
  localClockInstruction,
  resolveDeviceTimeZone,
  formatHhMm,
  isMinutesInQuietWindow,
  isQuietHoursActive,
  isValidTimeZone,
  minutesOfDayInTimeZone,
  normalizeQuietHoursInput,
  parseHhMm,
  utterRefuseReason,
} from "./convex/quietHours.ts";

test("parseHhMm accepts HH:MM and optional seconds", () => {
  assert.equal(parseHhMm("20:00"), 20 * 60);
  assert.equal(parseHhMm("7:05"), 7 * 60 + 5);
  assert.equal(parseHhMm("07:05:00"), 7 * 60 + 5);
  assert.equal(parseHhMm("23:59"), 23 * 60 + 59);
  assert.equal(parseHhMm("24:00"), null);
  assert.equal(parseHhMm("8pm"), null);
  assert.equal(parseHhMm(""), null);
});

test("formatHhMm zero-pads", () => {
  assert.equal(formatHhMm(0), "00:00");
  assert.equal(formatHhMm(20 * 60 + 7), "20:07");
});

test("overnight window wraps midnight; same-day is half-open", () => {
  assert.equal(isMinutesInQuietWindow(20 * 60, 20 * 60, 7 * 60), true);
  assert.equal(isMinutesInQuietWindow(7 * 60 - 1, 20 * 60, 7 * 60), true);
  assert.equal(isMinutesInQuietWindow(7 * 60, 20 * 60, 7 * 60), false);
  assert.equal(isMinutesInQuietWindow(19 * 60 + 59, 20 * 60, 7 * 60), false);
  assert.equal(isMinutesInQuietWindow(12 * 60, 9 * 60, 17 * 60), true);
  assert.equal(isMinutesInQuietWindow(17 * 60, 9 * 60, 17 * 60), false);
  assert.equal(isMinutesInQuietWindow(8 * 60, 9 * 60, 17 * 60), false);
  assert.equal(isMinutesInQuietWindow(12 * 60, 12 * 60, 12 * 60), false);
});

test("IANA minutes-of-day matches known PDT / EDT instants", () => {
  // 2026-09-07 03:30 UTC = 20:30 America/Los_Angeles (PDT, UTC-7)
  const eveningUtc = Date.UTC(2026, 8, 7, 3, 30, 0);
  assert.equal(
    minutesOfDayInTimeZone(eveningUtc, "America/Los_Angeles"),
    20 * 60 + 30,
  );
  // 2026-09-07 14:00 UTC = 07:00 PDT
  const morningUtc = Date.UTC(2026, 8, 7, 14, 0, 0);
  assert.equal(
    minutesOfDayInTimeZone(morningUtc, "America/Los_Angeles"),
    7 * 60,
  );
  // 2026-09-07 00:00 UTC = 20:00 America/New_York (EDT, UTC-4)
  assert.equal(
    minutesOfDayInTimeZone(Date.UTC(2026, 8, 7, 0, 0, 0), "America/New_York"),
    20 * 60,
  );
  assert.equal(minutesOfDayInTimeZone(eveningUtc, "Not/AZone"), null);
});

test("isQuietHoursActive needs enable + times + zone", () => {
  const eveningUtc = Date.UTC(2026, 8, 7, 3, 30, 0);
  const morningEndUtc = Date.UTC(2026, 8, 7, 14, 0, 0);
  const base = {
    quietHoursEnabled: true,
    quietHoursStart: DEFAULT_QUIET_HOURS_START,
    quietHoursEnd: DEFAULT_QUIET_HOURS_END,
    quietHoursTimeZone: "America/Los_Angeles",
  };
  assert.equal(isQuietHoursActive(base, eveningUtc), true);
  assert.equal(isQuietHoursActive(base, morningEndUtc), false);
  assert.equal(
    isQuietHoursActive({ ...base, quietHoursEnabled: false }, eveningUtc),
    false,
  );
  assert.equal(
    isQuietHoursActive({ ...base, quietHoursEnabled: undefined }, eveningUtc),
    false,
  );
  assert.equal(
    isQuietHoursActive({ ...base, quietHoursTimeZone: "Nope/Nope" }, eveningUtc),
    false,
  );
});

test("manual pause wins 423 reason; quiet hours does not set paused", () => {
  const eveningUtc = Date.UTC(2026, 8, 7, 3, 30, 0);
  const quiet = {
    paused: false,
    quietHoursEnabled: true,
    quietHoursStart: "20:00",
    quietHoursEnd: "07:00",
    quietHoursTimeZone: "America/Los_Angeles",
  };
  assert.equal(utterRefuseReason(quiet, eveningUtc), "quiet");
  assert.equal(utterRefuseReason({ ...quiet, paused: true }, eveningUtc), "paused");
  assert.equal(
    utterRefuseReason({ paused: false, quietHoursEnabled: false }, eveningUtc),
    null,
  );
  assert.equal(QUIET_HOURS_423_BODY, "quiet hours");
});

test("normalizeQuietHoursInput stores HH:MM + IANA when enabled", () => {
  const ok = normalizeQuietHoursInput({
    enabled: true,
    start: "8:00",
    end: "7:00:00",
    timeZone: "America/Los_Angeles",
  });
  assert.deepEqual(ok, {
    quietHoursEnabled: true,
    quietHoursStart: "08:00",
    quietHoursEnd: "07:00",
    quietHoursTimeZone: "America/Los_Angeles",
  });
});

test("normalizeQuietHoursInput keeps times when disabled", () => {
  const off = normalizeQuietHoursInput({
    enabled: false,
    start: "20:00",
    end: "07:00",
    timeZone: "UTC",
  });
  assert.equal(off.quietHoursEnabled, false);
  assert.equal(off.quietHoursStart, "20:00");
  assert.equal(off.quietHoursEnd, "07:00");
  assert.equal(off.quietHoursTimeZone, "UTC");
});

test("normalizeQuietHoursInput rejects bad enable payloads", () => {
  assert.throws(
    () =>
      normalizeQuietHoursInput({
        enabled: true,
        start: "20:00",
        end: "07:00",
      }),
    /time zone/,
  );
  assert.throws(
    () =>
      normalizeQuietHoursInput({
        enabled: true,
        start: "20:00",
        end: "20:00",
        timeZone: "UTC",
      }),
    /differ/,
  );
  assert.throws(
    () =>
      normalizeQuietHoursInput({
        enabled: false,
        start: "25:00",
      }),
    /HH:MM/,
  );
  assert.equal(isValidTimeZone("America/Los_Angeles"), true);
  assert.equal(isValidTimeZone("not a zone"), false);
});

test("resolveDeviceTimeZone uses settings zone or America/Los_Angeles", () => {
  assert.equal(resolveDeviceTimeZone("America/New_York"), "America/New_York");
  assert.equal(resolveDeviceTimeZone(""), DEFAULT_TIME_ZONE);
  assert.equal(resolveDeviceTimeZone(undefined), DEFAULT_TIME_ZONE);
  assert.equal(resolveDeviceTimeZone("Nope/Nope"), DEFAULT_TIME_ZONE);
});

test("localClockInstruction is fresh wall-clock in the device zone", () => {
  // 2026-09-07 03:30 UTC = Sunday, September 6, 2026, 8:30 PM PDT
  const eveningUtc = Date.UTC(2026, 8, 7, 3, 30, 0);
  const line = localClockInstruction("America/Los_Angeles", eveningUtc);
  assert.match(line, /Current local date\/time:/);
  assert.match(line, /America\/Los_Angeles/);
  assert.match(line, /today\/tomorrow\/what day is it/);
  assert.match(line, /Sunday/);
  assert.match(line, /September 6/);
  assert.match(line, /2026/);
  assert.match(line, /8:30/);
  const fallback = localClockInstruction("", eveningUtc);
  assert.match(fallback, /America\/Los_Angeles/);
});
