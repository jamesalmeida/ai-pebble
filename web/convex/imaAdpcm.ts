/**
 * fw 56: the puck uploads IMA ADPCM WAV (format 0x11, mono, 4:1 smaller
 * than PCM16) so weak Wi-Fi spends a quarter of the time uploading.
 * `toPcmWav` turns it back into a plain 16-bit PCM WAV before anything else
 * reads it; PCM WAVs (older firmware, laptop probes) pass through untouched.
 * Pure, no I/O.
 */

const STEP_TABLE = [
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
  50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
  253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
  1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
  3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
  11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
  32767,
];
const INDEX_TABLE = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8];

const IMA_FORMAT = 0x11;
/** ~60 s at 16 kHz — far above the puck's capture cap; guards bad headers. */
const MAX_SAMPLES = 16000 * 120;

type ImaInfo = {
  sampleRate: number;
  blockAlign: number;
  samplesPerBlock: number;
  sampleCount?: number;
  dataOffset: number;
  dataLength: number;
};

function readImaInfo(view: DataView): ImaInfo | null {
  if (view.byteLength < 12) return null;
  const tag = (o: number) =>
    String.fromCharCode(
      view.getUint8(o),
      view.getUint8(o + 1),
      view.getUint8(o + 2),
      view.getUint8(o + 3),
    );
  if (tag(0) !== "RIFF" || tag(8) !== "WAVE") return null;
  let off = 12;
  let fmt: Omit<ImaInfo, "dataOffset" | "dataLength" | "sampleCount"> | null =
    null;
  let sampleCount: number | undefined;
  while (off + 8 <= view.byteLength) {
    const id = tag(off);
    const size = view.getUint32(off + 4, true);
    const body = off + 8;
    if (id === "fmt ") {
      if (size < 20 || body + 20 > view.byteLength) return null;
      if (view.getUint16(body, true) !== IMA_FORMAT) return null;
      if (view.getUint16(body + 2, true) !== 1) return null; // mono only
      const blockAlign = view.getUint16(body + 12, true);
      const samplesPerBlock = view.getUint16(body + 18, true);
      if (blockAlign < 5 || samplesPerBlock !== (blockAlign - 4) * 2 + 1) {
        return null;
      }
      fmt = {
        sampleRate: view.getUint32(body + 4, true),
        blockAlign,
        samplesPerBlock,
      };
    } else if (id === "fact" && size >= 4 && body + 4 <= view.byteLength) {
      sampleCount = view.getUint32(body, true);
    } else if (id === "data") {
      if (!fmt) return null;
      const dataLength = Math.min(size, view.byteLength - body);
      return { ...fmt, sampleCount, dataOffset: body, dataLength };
    }
    off = body + size + (size & 1);
  }
  return null;
}

function decodeIma(view: DataView, info: ImaInfo): Int16Array {
  const blocks = Math.floor(info.dataLength / info.blockAlign);
  const total = Math.min(
    info.sampleCount ?? blocks * info.samplesPerBlock,
    blocks * info.samplesPerBlock,
    MAX_SAMPLES,
  );
  const out = new Int16Array(total);
  let n = 0;
  for (let b = 0; b < blocks && n < total; b++) {
    let p = info.dataOffset + b * info.blockAlign;
    let pred = view.getInt16(p, true);
    let index = Math.min(88, Math.max(0, view.getUint8(p + 2)));
    p += 4;
    out[n++] = pred;
    const end = info.dataOffset + (b + 1) * info.blockAlign;
    for (; p < end && n < total; p++) {
      const byte = view.getUint8(p);
      for (const code of [byte & 0x0f, byte >> 4]) {
        if (n >= total) break;
        const step = STEP_TABLE[index];
        let delta = step >> 3;
        if (code & 4) delta += step;
        if (code & 2) delta += step >> 1;
        if (code & 1) delta += step >> 2;
        pred += code & 8 ? -delta : delta;
        if (pred > 32767) pred = 32767;
        if (pred < -32768) pred = -32768;
        index = Math.min(88, Math.max(0, index + INDEX_TABLE[code]));
        out[n++] = pred;
      }
    }
  }
  return out;
}

function pcmWav(samples: Int16Array, sampleRate: number): ArrayBuffer {
  const dataBytes = samples.length * 2;
  const buf = new ArrayBuffer(44 + dataBytes);
  const v = new DataView(buf);
  const str = (o: number, s: string) => {
    for (let i = 0; i < 4; i++) v.setUint8(o + i, s.charCodeAt(i));
  };
  str(0, "RIFF");
  v.setUint32(4, 36 + dataBytes, true);
  str(8, "WAVE");
  str(12, "fmt ");
  v.setUint32(16, 16, true);
  v.setUint16(20, 1, true);
  v.setUint16(22, 1, true);
  v.setUint32(24, sampleRate, true);
  v.setUint32(28, sampleRate * 2, true);
  v.setUint16(32, 2, true);
  v.setUint16(34, 16, true);
  str(36, "data");
  v.setUint32(40, dataBytes, true);
  for (let i = 0; i < samples.length; i++) v.setInt16(44 + i * 2, samples[i], true);
  return buf;
}

/** IMA ADPCM WAV → PCM16 WAV; anything else is returned unchanged. */
export function toPcmWav(wav: ArrayBuffer): ArrayBuffer {
  const view = new DataView(wav);
  const info = readImaInfo(view);
  if (!info) return wav;
  return pcmWav(decodeIma(view, info), info.sampleRate);
}

/** True when the upload is IMA ADPCM (for logs / tests). */
export function isImaAdpcmWav(wav: ArrayBuffer): boolean {
  return readImaInfo(new DataView(wav)) !== null;
}
