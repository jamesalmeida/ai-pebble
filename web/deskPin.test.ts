import assert from "node:assert/strict";
import { test } from "node:test";
import {
  hashDeskPin,
  hashesEqual,
  hexToBytes,
  parseDeskPin,
  pinLockRemainingMs,
} from "./convex/deskPinLib.ts";

test("parseDeskPin accepts 4–6 digits and rejects the rest", () => {
  assert.equal(parseDeskPin("1234"), "1234");
  assert.equal(parseDeskPin(" 987654 "), "987654");
  assert.equal(parseDeskPin("123"), null);
  assert.equal(parseDeskPin("1234567"), null);
  assert.equal(parseDeskPin("12a4"), null);
  assert.equal(parseDeskPin(""), null);
});

test("hashDeskPin is salted and not the PIN", async () => {
  const saltA = "00112233445566778899aabbccddeeff";
  const saltB = "ffeeddccbbaa99887766554433221100";
  const hashA = await hashDeskPin("2468", saltA, 1000);
  const hashB = await hashDeskPin("2468", saltB, 1000);
  assert.notEqual(hashA, "2468");
  assert.equal(hashA.includes("2468"), false);
  assert.notEqual(hashA, hashB);
  assert.equal(hashA.length, 64);
  assert.deepEqual(hexToBytes(saltA).length, 16);
  const again = await hashDeskPin("2468", saltA, 1000);
  assert.equal(hashesEqual(hashA, again), true);
  assert.equal(hashesEqual(hashA, hashB), false);
});

test("pinLockRemainingMs is zero when unlocked or expired", () => {
  assert.equal(pinLockRemainingMs(undefined, 1000), 0);
  assert.equal(pinLockRemainingMs(500, 1000), 0);
  assert.equal(pinLockRemainingMs(1500, 1000), 500);
});
