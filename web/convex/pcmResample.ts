/**
 * PCM16 mono resampling for voice providers that do not take 16 kHz (#107:
 * OpenAI Realtime is 24 kHz only). The puck stays 16 kHz s16le both ways.
 * Linear interpolation; the streaming downsampler adds a one-pole low-pass
 * (≈6 kHz at 24 kHz) to tame aliasing. Pure, no I/O.
 */

function toSamples(bytes: Uint8Array): Int16Array {
  const n = bytes.length >> 1;
  const out = new Int16Array(n);
  const view = new DataView(bytes.buffer, bytes.byteOffset, n * 2);
  for (let i = 0; i < n; i++) out[i] = view.getInt16(i * 2, true);
  return out;
}

function toBytes(samples: ArrayLike<number>, count = samples.length): Uint8Array {
  const out = new Uint8Array(count * 2);
  const view = new DataView(out.buffer);
  for (let i = 0; i < count; i++) {
    const s = Math.max(-32768, Math.min(32767, Math.round(samples[i])));
    view.setInt16(i * 2, s, true);
  }
  return out;
}

/** Whole-buffer resample (used for the recorded question). */
export function resamplePcm16(
  pcm: Uint8Array,
  fromRate: number,
  toRate: number,
): Uint8Array {
  if (fromRate === toRate) return pcm;
  const src = toSamples(pcm);
  if (src.length === 0) return new Uint8Array(0);
  const outLen = Math.max(1, Math.round((src.length * toRate) / fromRate));
  const step = fromRate / toRate;
  const out = new Float64Array(outLen);
  for (let j = 0; j < outLen; j++) {
    const t = j * step;
    const i = Math.floor(t);
    const f = t - i;
    const a = src[Math.min(i, src.length - 1)];
    const b = src[Math.min(i + 1, src.length - 1)];
    out[j] = a + (b - a) * f;
  }
  return toBytes(out);
}

/**
 * Streaming downsampler for provider output deltas (e.g. 24 kHz → 16 kHz).
 * Keeps an odd trailing byte, the low-pass state and the interpolation
 * position across chunks so chunk boundaries are seamless.
 */
export class PcmDownsampler {
  readonly #step: number;
  readonly #alpha: number;
  #odd: number | null = null;
  #lp: number | null = null;
  #tail: number[] = [];
  #t = 0;

  constructor(fromRate: number, toRate: number, alpha = 0.8) {
    this.#step = fromRate / toRate;
    this.#alpha = alpha;
  }

  push(chunk: Uint8Array): Uint8Array {
    let bytes = chunk;
    if (this.#odd !== null) {
      const joined = new Uint8Array(chunk.length + 1);
      joined[0] = this.#odd;
      joined.set(chunk, 1);
      bytes = joined;
      this.#odd = null;
    }
    if (bytes.length % 2 === 1) {
      this.#odd = bytes[bytes.length - 1];
      bytes = bytes.subarray(0, bytes.length - 1);
    }
    const raw = toSamples(bytes);
    const samples = this.#tail.slice();
    for (let i = 0; i < raw.length; i++) {
      const x = raw[i];
      this.#lp = this.#lp === null ? x : this.#lp + this.#alpha * (x - this.#lp);
      samples.push(this.#lp);
    }
    const out: number[] = [];
    while (this.#t + 1 < samples.length) {
      const i = Math.floor(this.#t);
      const f = this.#t - i;
      out.push(samples[i] + (samples[i + 1] - samples[i]) * f);
      this.#t += this.#step;
    }
    const keep = Math.min(Math.floor(this.#t), samples.length);
    this.#tail = samples.slice(keep);
    this.#t -= keep;
    return toBytes(out);
  }
}
