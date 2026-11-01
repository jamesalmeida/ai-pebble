import assert from "node:assert/strict";
import { test } from "node:test";
import { isImaAdpcmWav, toPcmWav } from "./convex/imaAdpcm.ts";

const STEP = [
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
  50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
  253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
  1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
  3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
  11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
  32767,
];
const IDX = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8];

/** Same layout as pebble/include/ima_adpcm.h (256-byte blocks, 505 samples). */
function encode(pcm: Int16Array, rate = 16000): ArrayBuffer {
  const spb = 505;
  const blocks = Math.ceil(pcm.length / spb);
  const buf = new ArrayBuffer(60 + blocks * 256);
  const v = new DataView(buf);
  const str = (o: number, s: string) => {
    for (let i = 0; i < s.length; i++) v.setUint8(o + i, s.charCodeAt(i));
  };
  str(0, "RIFF");
  v.setUint32(4, 52 + blocks * 256, true);
  str(8, "WAVEfmt ");
  v.setUint32(16, 20, true);
  v.setUint16(20, 0x11, true);
  v.setUint16(22, 1, true);
  v.setUint32(24, rate, true);
  v.setUint32(28, Math.floor((rate * 256) / spb), true);
  v.setUint16(32, 256, true);
  v.setUint16(34, 4, true);
  v.setUint16(36, 2, true);
  v.setUint16(38, spb, true);
  str(40, "fact");
  v.setUint32(44, 4, true);
  v.setUint32(48, pcm.length, true);
  str(52, "data");
  v.setUint32(56, blocks * 256, true);
  const at = (i: number) => (i < pcm.length ? pcm[i] : pcm[pcm.length - 1]);
  let pos = 0;
  let index = 0;
  for (let b = 0; b < blocks; b++) {
    let o = 60 + b * 256;
    let pred = at(pos++);
    v.setInt16(o, pred, true);
    v.setUint8(o + 2, index);
    o += 4;
    const nib = (s: number) => {
      const step = STEP[index];
      let diff = s - pred;
      let code = 0;
      if (diff < 0) {
        code = 8;
        diff = -diff;
      }
      let delta = step >> 3;
      if (diff >= step) { code |= 4; diff -= step; delta += step; }
      if (diff >= step >> 1) { code |= 2; diff -= step >> 1; delta += step >> 1; }
      if (diff >= step >> 2) { code |= 1; delta += step >> 2; }
      pred = Math.max(-32768, Math.min(32767, pred + (code & 8 ? -delta : delta)));
      index = Math.max(0, Math.min(88, index + IDX[code]));
      return code;
    };
    for (let i = 0; i < 252; i++) {
      const lo = nib(at(pos++));
      const hi = nib(at(pos++));
      v.setUint8(o + i, lo | (hi << 4));
    }
  }
  return buf;
}

function pcmData(wav: ArrayBuffer): Int16Array {
  const v = new DataView(wav);
  assert.equal(v.getUint16(20, true), 1, "PCM format");
  assert.equal(v.getUint16(34, true), 16, "16-bit");
  return new Int16Array(wav.slice(44, 44 + v.getUint32(40, true)));
}

function tone(n: number): Int16Array {
  const out = new Int16Array(n);
  for (let i = 0; i < n; i++) {
    out[i] = Math.round(
      9000 * Math.sin((2 * Math.PI * 220 * i) / 16000) +
        4000 * Math.sin((2 * Math.PI * 1300 * i) / 16000),
    );
  }
  return out;
}

test("IMA ADPCM upload decodes back to PCM16 with the exact sample count", () => {
  for (const n of [1, 504, 505, 506, 16000 * 3 + 17]) {
    const src = tone(n);
    const ima = encode(src);
    assert.ok(isImaAdpcmWav(ima));
    assert.ok(ima.byteLength < n * 2 / 3 + 400, "about 4x smaller");
    const out = pcmData(toPcmWav(ima));
    assert.equal(out.length, n);
    assert.equal(new DataView(toPcmWav(ima)).getUint32(24, true), 16000);
  }
});

test("decoded speech-band audio stays close to the original", () => {
  const src = tone(16000 * 2);
  const out = pcmData(toPcmWav(encode(src)));
  let sig = 0;
  let err = 0;
  for (let i = 0; i < src.length; i++) {
    sig += src[i] ** 2;
    err += (src[i] - out[i]) ** 2;
  }
  const snr = 10 * Math.log10(sig / err);
  assert.ok(snr > 20, `SNR ${snr.toFixed(1)} dB`);
});

test("plain PCM WAVs and junk pass through untouched", () => {
  const pcm = new ArrayBuffer(44 + 64);
  const v = new DataView(pcm);
  [..."RIFF"].forEach((c, i) => v.setUint8(i, c.charCodeAt(0)));
  [..."WAVEfmt "].forEach((c, i) => v.setUint8(8 + i, c.charCodeAt(0)));
  v.setUint32(16, 16, true);
  v.setUint16(20, 1, true);
  assert.equal(toPcmWav(pcm), pcm);
  const junk = new ArrayBuffer(10);
  assert.equal(toPcmWav(junk), junk);
  assert.equal(isImaAdpcmWav(pcm), false);
});

test("a lying fact chunk cannot make the decoder read past the data", () => {
  const ima = encode(tone(1000));
  new DataView(ima).setUint32(48, 0xffffffff, true);
  const out = pcmData(toPcmWav(ima));
  assert.equal(out.length, 2 * 505);
});
