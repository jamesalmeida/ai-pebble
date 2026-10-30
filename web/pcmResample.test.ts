import assert from "node:assert/strict";
import test from "node:test";
import { PcmDownsampler, resamplePcm16 } from "./convex/pcmResample.ts";

function sine(rate: number, hz: number, ms: number, amp = 12000): Uint8Array {
  const n = Math.round((rate * ms) / 1000);
  const out = new Uint8Array(n * 2);
  const view = new DataView(out.buffer);
  for (let i = 0; i < n; i++) {
    view.setInt16(i * 2, Math.round(amp * Math.sin((2 * Math.PI * hz * i) / rate)), true);
  }
  return out;
}

function samples(bytes: Uint8Array): number[] {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
  return Array.from({ length: bytes.length >> 1 }, (_, i) => view.getInt16(i * 2, true));
}

test("16 kHz → 24 kHz keeps duration and the tone", () => {
  const up = resamplePcm16(sine(16000, 440, 500), 16000, 24000);
  assert.equal(up.length / 2, 12000);
  const s = samples(up);
  // Compare against the ideal 24 kHz tone (linear interpolation error is small at 440 Hz).
  const ideal = samples(sine(24000, 440, 500));
  // Skip the last 2 samples: the final source sample is held at the edge.
  const maxErr = Math.max(...s.slice(0, -2).map((v, i) => Math.abs(v - ideal[i])));
  assert.ok(maxErr < 200, `max error ${maxErr}`);
});

test("same rate is a pass-through", () => {
  const pcm = sine(16000, 440, 10);
  assert.equal(resamplePcm16(pcm, 16000, 16000), pcm);
});

test("streaming 24 → 16 kHz is chunk-boundary independent and keeps duration", () => {
  const src = sine(24000, 300, 1000);
  const whole = new PcmDownsampler(24000, 16000).push(src);
  const ds = new PcmDownsampler(24000, 16000);
  const parts: Uint8Array[] = [];
  // Odd-sized chunks split samples across deltas.
  for (let i = 0; i < src.length; i += 777) parts.push(ds.push(src.subarray(i, i + 777)));
  const joined = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let off = 0;
  for (const p of parts) {
    joined.set(p, off);
    off += p.length;
  }
  assert.deepEqual(joined, whole);
  assert.ok(Math.abs(joined.length / 2 - 16000) <= 2, `got ${joined.length / 2}`);
  // 300 Hz passes the low-pass mostly intact.
  const peak = Math.max(...samples(joined).slice(1000).map(Math.abs));
  assert.ok(peak > 10000, `peak ${peak}`);
});

test("downsampler attenuates content near the new Nyquist", () => {
  const out = new PcmDownsampler(24000, 16000).push(sine(24000, 7500, 500));
  const peak = Math.max(...samples(out).slice(500).map(Math.abs));
  assert.ok(peak < 9000, `peak ${peak}`);
});
