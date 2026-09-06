import assert from "node:assert/strict";
import { test } from "node:test";
import {
  BRT_DEFAULT,
  BRT_MAX,
  BRT_MIN,
  VOL_DEFAULT,
  VOL_MAX,
  VOL_MIN,
  clampBrightness,
  clampVolume,
  stepBrightness,
  stepVolume,
} from "./convex/deviceLevels.ts";

test("clampBrightness uses firmware NVS range 10–100 default 70", () => {
  assert.equal(clampBrightness(undefined), BRT_DEFAULT);
  assert.equal(clampBrightness(null), BRT_DEFAULT);
  assert.equal(clampBrightness(Number.NaN), BRT_DEFAULT);
  assert.equal(clampBrightness(70), 70);
  assert.equal(clampBrightness(9), BRT_MIN);
  assert.equal(clampBrightness(0), BRT_MIN);
  assert.equal(clampBrightness(101), BRT_MAX);
  assert.equal(clampBrightness(70.4), 70);
  assert.equal(clampBrightness(70.6), 71);
});

test("clampVolume uses firmware NVS range 0–100 default 80", () => {
  assert.equal(clampVolume(undefined), VOL_DEFAULT);
  assert.equal(clampVolume(null), VOL_DEFAULT);
  assert.equal(clampVolume(80), 80);
  assert.equal(clampVolume(-1), VOL_MIN);
  assert.equal(clampVolume(0), VOL_MIN);
  assert.equal(clampVolume(101), VOL_MAX);
});

test("step helpers move 10 and clamp without wrapping", () => {
  assert.equal(stepBrightness(70, 1), 80);
  assert.equal(stepBrightness(BRT_MIN, -1), BRT_MIN);
  assert.equal(stepBrightness(BRT_MAX, 1), BRT_MAX);
  assert.equal(stepVolume(0, -1), VOL_MIN);
  assert.equal(stepVolume(100, 1), VOL_MAX);
  assert.equal(stepVolume(80, -1), 70);
});
