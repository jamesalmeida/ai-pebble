/** Framed /v1/utter stream (#21). Pure helpers — no Convex functions, no Node. */

export const UTTER_STREAM_CONTENT_TYPE = "application/x-pebble-utter-v1";
export const UTTER_STREAM_HEADER = "X-Pebble-Stream";
export const UTTER_MUTE_HEADER = "X-Pebble-Mute";
export const UTTER_FIRMWARE_HEADER = "X-Pebble-Firmware";
export const UTTER_STREAM_HEADER_VALUE = "1";

export const FRAME = {
  META: 1,
  USER_TRANSCRIPT: 2,
  REPLY_DELTA: 3,
  AUDIO: 4,
  END: 5,
  ERROR: 6,
} as const;

export type FrameType = (typeof FRAME)[keyof typeof FRAME];

export const SAMPLE_RATE = 16000;
export const AUDIO_FRAME_MAX = 4096;
export const AUDIO_FLUSH_HOT = 2048;
export const AUDIO_FLUSH_MIN = 1024;

/** 16 kHz s16le mono. */
export const PCM_BYTES_PER_SECOND = SAMPLE_RATE * 2;
export const STREAM_REPLY_SOFT_CAP_SECONDS = 60;
export const FULL_WAV_REPLY_CAP_SECONDS = 30;
export const WAV_HEADER_BYTES = 44;
/** Convex `v.bytes()` argument/return budget. Stay under this for assembled WAVs. */
export const CONVEX_BYTES_MAX = 1_000_000;

/** Soft cap for streamed AUDIO (~60 s). Extra PCM is dropped, not a 502. */
export const STREAM_PCM_SOFT_CAP_BYTES =
  PCM_BYTES_PER_SECOND * STREAM_REPLY_SOFT_CAP_SECONDS;

/** Full-WAV / `v.bytes()` cap (~30 s of PCM + 44-byte header stays under 1 MB). */
export const FULL_WAV_PCM_CAP_BYTES = Math.min(
  PCM_BYTES_PER_SECOND * FULL_WAV_REPLY_CAP_SECONDS,
  CONVEX_BYTES_MAX - WAV_HEADER_BYTES,
);

function evenFloor(n: number): number {
  if (!Number.isFinite(n) || n <= 0) return 0;
  return n - (n % 2);
}

/** Sample-align (even bytes) so `alreadyWritten + result` stays ≤ cap. */
export function clipPcmToCap(
  pcm: Uint8Array,
  alreadyWritten: number,
  capBytes: number,
): Uint8Array {
  const cap = evenFloor(capBytes);
  const written = Math.max(0, alreadyWritten);
  const room = evenFloor(cap - written);
  if (room <= 0 || pcm.length === 0) {
    return pcm.subarray(0, 0);
  }
  if (pcm.length <= room) return pcm;
  return pcm.subarray(0, room);
}

export function clampPcmToCap(pcm: Uint8Array, capBytes: number): Uint8Array {
  return clipPcmToCap(pcm, 0, capBytes);
}

export function clampFullWavPcm(pcm: Uint8Array): Uint8Array {
  return clampPcmToCap(pcm, FULL_WAV_PCM_CAP_BYTES);
}

export function clampStreamPcm(pcm: Uint8Array): Uint8Array {
  return clampPcmToCap(pcm, STREAM_PCM_SOFT_CAP_BYTES);
}

export type DecodedFrame = {
  type: number;
  payload: Uint8Array;
};

export function wantsPebbleStream(headers: Headers): boolean {
  return headers.get(UTTER_STREAM_HEADER)?.trim() === UTTER_STREAM_HEADER_VALUE;
}

export function wantsPebbleMute(headers: Headers): boolean {
  return headers.get(UTTER_MUTE_HEADER)?.trim() === UTTER_STREAM_HEADER_VALUE;
}

/** Optional on-device `FW_VERSION`. Absent / unreadable → null (desk shows unknown). */
export function parsePebbleFirmwareVersion(headers: Headers): number | null {
  const raw = headers.get(UTTER_FIRMWARE_HEADER)?.trim() ?? "";
  if (!raw) return null;
  const n = Number(raw);
  if (!Number.isInteger(n) || n < 1 || n > 999_999) return null;
  return n;
}

export function encodeFrame(type: number, payload: Uint8Array): Uint8Array {
  if (!Number.isInteger(type) || type < 0 || type > 255) {
    throw new Error("frame type must be a byte");
  }
  const out = new Uint8Array(5 + payload.length);
  out[0] = type;
  new DataView(out.buffer, out.byteOffset, out.byteLength).setUint32(
    1,
    payload.length,
    false,
  );
  out.set(payload, 5);
  return out;
}

export function decodeFrames(bytes: Uint8Array): {
  frames: DecodedFrame[];
  rest: Uint8Array;
} {
  const frames: DecodedFrame[] = [];
  let offset = 0;
  while (offset + 5 <= bytes.length) {
    const type = bytes[offset] ?? 0;
    const len = new DataView(
      bytes.buffer,
      bytes.byteOffset + offset + 1,
      4,
    ).getUint32(0, false);
    if (offset + 5 + len > bytes.length) break;
    frames.push({
      type,
      payload: bytes.subarray(offset + 5, offset + 5 + len),
    });
    offset += 5 + len;
  }
  return { frames, rest: bytes.subarray(offset) };
}

export function utf8Bytes(text: string): Uint8Array {
  return new TextEncoder().encode(text);
}

export function utf8String(bytes: Uint8Array): string {
  return new TextDecoder().decode(bytes);
}

export function encodeJsonFrame(type: number, value: unknown): Uint8Array {
  return encodeFrame(type, utf8Bytes(JSON.stringify(value)));
}

export const STREAM_META = {
  v: 1,
  sampleRate: SAMPLE_RATE,
  channels: 1,
  encoding: "pcm_s16le",
} as const;

/** Desk / NVS levels already loaded with settings — no extra I/O. */
export type StreamMetaLevels = {
  brt?: number | null;
  vol?: number | null;
  /** fw 59 ribbon theme, base64 (`normalizeRibbonTheme`). Invalid or unset → omitted. */
  rib?: string | null;
  /** #89 locked: true / 1 → META `"rtt": 1`. Off omits `rtt` (or may send `0`). Never `responseTimer`. */
  rtt?: boolean | number | null;
  /** Locked META `"tid"` only — never `turn` / `requestId`. Omit when `rtt` is off. */
  tid?: string | null;
  /** #148 experimental admin toggle: idle TLS preconnect on the puck (`1` or `0`). Omitted when undefined. */
  ipc?: boolean | number | null;
};

/** Same ranges as `deviceLevels.ts` / firmware NVS. Kept local so node tests stay import-free. */
function clampMetaLevel(
  n: number | null | undefined,
  min: number,
  max: number,
  fallback: number,
): number {
  if (typeof n !== "number" || !Number.isFinite(n)) return fallback;
  return Math.min(max, Math.max(min, Math.round(n)));
}

export function streamMetaPayload(levels?: StreamMetaLevels) {
  const payload: {
    v: number;
    sampleRate: number;
    channels: number;
    encoding: string;
    brt: number;
    vol: number;
    rib?: string;
    rtt?: number;
    tid?: string;
    ipc?: number;
  } = {
    ...STREAM_META,
    brt: clampMetaLevel(levels?.brt, 10, 100, 70),
    vol: clampMetaLevel(levels?.vol, 0, 100, 80),
  };
  const rib = normalizeRibbonTheme(levels?.rib);
  if (rib) payload.rib = rib;
  if (levels?.rtt === true || levels?.rtt === 1) {
    payload.rtt = 1;
    const tid = parseMetaTid(levels.tid);
    if (tid) payload.tid = tid;
  }
  if (levels?.ipc === true || levels?.ipc === 1) {
    payload.ipc = 1;
  } else if (levels?.ipc === false || levels?.ipc === 0) {
    payload.ipc = 0;
  }
  return payload;
}

/**
 * Ribbon orb theme bytes (fw 59), base64 in `settings.ribbonTheme` and META
 * `rib`. Same layout as `pebble/include/ui_ribbon.h` decode(), the gallery's
 * `encode()` and the iOS `RibbonTheme.wireBytes`:
 * [u8 version=1][u8 count 2..6][rgb × count][wave, speed, stagger, spread,
 * thickness, glow, react: each 0..100].
 */
const RIBBON_VERSION = 1;
const RIBBON_MIN_STRANDS = 2;
const RIBBON_MAX_STRANDS = 6;
const RIBBON_SLIDERS = 7;

/** The canonical base64 for valid theme bytes, or null for anything else. */
export function normalizeRibbonTheme(raw: unknown): string | null {
  if (typeof raw !== "string" || raw.length === 0 || raw.length > 48) return null;
  if (!/^[A-Za-z0-9+/]+={0,2}$/.test(raw)) return null;
  let bytes: Uint8Array;
  try {
    const bin = atob(raw);
    bytes = Uint8Array.from(bin, (c) => c.charCodeAt(0));
  } catch {
    return null;
  }
  if (bytes.length < 2 || bytes[0] !== RIBBON_VERSION) return null;
  const n = bytes[1];
  if (n < RIBBON_MIN_STRANDS || n > RIBBON_MAX_STRANDS) return null;
  if (bytes.length !== 2 + n * 3 + RIBBON_SLIDERS) return null;
  for (let i = 2 + n * 3; i < bytes.length; i++) if (bytes[i] > 100) return null;
  return btoa(String.fromCharCode(...bytes));
}

/** Same rules as `parseLatencyTurnId` — kept local so node tests stay import-free. */
function parseMetaTid(raw: string | null | undefined): string | undefined {
  if (typeof raw !== "string") return undefined;
  const trimmed = raw.trim();
  // Locked: opaque ≤32 chars. Never accept META `turn` / `requestId`.
  if (trimmed.length < 4 || trimmed.length > 32) return undefined;
  if (!/^[A-Za-z0-9_-]+$/.test(trimmed)) return undefined;
  return trimmed;
}

const PUCK_PUNCT: Record<string, string> = {
  "\u2018": "'", "\u2019": "'", "\u201A": "'", "\u2032": "'",
  "\u201C": '"', "\u201D": '"', "\u201E": '"', "\u2033": '"',
  "\u2013": "-", "\u2014": "-", "\u2212": "-", "\u2010": "-", "\u2011": "-",
  "\u2026": "...", "\u00A0": " ", "\u2009": " ", "\u202F": " ",
  "\u00D7": "x", "\u00F7": "/", "\u2022": "*", "\u00B0": " deg",
  "\u00C6": "AE", "\u00E6": "ae", "\u0152": "OE", "\u0153": "oe",
  "\u00DF": "ss", "\u00D0": "D", "\u00F0": "d", "\u00D8": "O", "\u00F8": "o",
  "\u0141": "L", "\u0142": "l", "\u00DE": "Th", "\u00FE": "th",
};

/**
 * Reply text for the puck's on-glass font, which is plain ASCII (the GFX
 * font renders UTF-8 bytes as junk — OpenAI's curly ’ in "I’m" showed as
 * "IrÇÖm"). Curly quotes / dashes / ellipsis become ASCII, accents are
 * stripped (é → e), anything else non-ASCII (emoji, other scripts) is
 * dropped. Only for frames sent to the puck; History keeps the original.
 */
export function puckText(text: string): string {
  let out = "";
  for (const ch of text.normalize("NFC")) {
    const mapped = PUCK_PUNCT[ch];
    if (mapped !== undefined) {
      out += mapped;
      continue;
    }
    const code = ch.codePointAt(0) ?? 0;
    if (code === 0x0a || code === 0x09 || (code >= 0x20 && code < 0x7f)) {
      out += ch;
      continue;
    }
    const base = ch.normalize("NFD").replace(/\p{M}/gu, "");
    if (/^[\x20-\x7e]+$/.test(base)) out += base;
  }
  return out;
}

export function encodeMetaFrame(levels?: StreamMetaLevels): Uint8Array {
  return encodeJsonFrame(FRAME.META, streamMetaPayload(levels));
}

export function encodeTextFrame(type: number, text: string): Uint8Array {
  return encodeFrame(type, utf8Bytes(text));
}

export function encodeEndFrame(args: {
  reply: string;
  transcript: string;
  ok?: boolean;
}): Uint8Array {
  return encodeJsonFrame(FRAME.END, {
    reply: args.reply,
    transcript: args.transcript,
    ok: args.ok !== false,
  });
}

export function encodeErrorFrame(message: string): Uint8Array {
  return encodeJsonFrame(FRAME.ERROR, { message });
}

export function concatBytes(
  a: Uint8Array,
  b: Uint8Array,
): Uint8Array<ArrayBuffer> {
  const out = new Uint8Array(new ArrayBuffer(a.length + b.length));
  out.set(a, 0);
  out.set(b, a.length);
  return out;
}

export function bytesToArrayBuffer(bytes: Uint8Array): ArrayBuffer {
  return bytes.buffer.slice(
    bytes.byteOffset,
    bytes.byteOffset + bytes.byteLength,
  ) as ArrayBuffer;
}

/** Allocate the next frame seq before any await so concurrent pushes stay unique. */
export function allocUtterSeq(counter: { next: number }): number {
  const seq = counter.next;
  if (!Number.isInteger(seq) || seq < 0) {
    throw new Error("seq counter must be a non-negative integer");
  }
  counter.next = seq + 1;
  return seq;
}

export type StreamPush = (
  type: number,
  payload: ArrayBuffer,
) => Promise<void>;

export type StreamWriter = {
  userTranscript: (text: string) => void;
  replyDelta: (text: string) => void;
  audio: (pcm: Uint8Array) => void;
  flushAudio: () => Promise<void>;
  end: (args: { reply: string; transcript: string }) => Promise<void>;
  error: (message: string) => Promise<void>;
  wait: () => Promise<void>;
};

/**
 * Queue utter frames. AUDIO stays on its own mutation chain; REPLY_DELTA and
 * USER_TRANSCRIPT push immediately so karaoke is not stuck behind PCM writes.
 * Each Realtime transcript delta is one REPLY_DELTA (pass-through).
 */
export function streamWriter(push: StreamPush): StreamWriter {
  const audio = new AudioChunker();
  let audioChain = Promise.resolve();
  const pending: Promise<void>[] = [];
  let lastTranscript = "";
  let pcmWritten = 0;

  const track = (p: Promise<void>) => {
    pending.push(p);
  };

  const waitPending = async () => {
    if (pending.length === 0) return;
    await Promise.all(pending.splice(0, pending.length));
  };

  const enqueueAudio = (payload: ArrayBuffer) => {
    audioChain = audioChain.then(() => push(FRAME.AUDIO, payload));
    track(audioChain);
  };

  const enqueueText = (type: number, payload: ArrayBuffer) => {
    track(push(type, payload));
  };

  const emitAudioChunks = (chunks: Uint8Array[]) => {
    for (const chunk of chunks) {
      enqueueAudio(bytesToArrayBuffer(chunk));
    }
  };

  return {
    userTranscript: (text) => {
      if (!text || text === lastTranscript) return;
      lastTranscript = text;
      enqueueText(FRAME.USER_TRANSCRIPT, bytesToArrayBuffer(utf8Bytes(text)));
    },
    replyDelta: (text) => {
      const shown = puckText(text);
      if (!shown) return;
      enqueueText(FRAME.REPLY_DELTA, bytesToArrayBuffer(utf8Bytes(shown)));
    },
    audio: (pcm) => {
      const slice = clipPcmToCap(pcm, pcmWritten, STREAM_PCM_SOFT_CAP_BYTES);
      if (slice.length === 0) return;
      pcmWritten += slice.length;
      emitAudioChunks(audio.push(slice));
    },
    flushAudio: async () => {
      emitAudioChunks(audio.flush());
      await waitPending();
    },
    end: async ({ reply, transcript }) => {
      emitAudioChunks(audio.flush());
      await waitPending();
      await push(
        FRAME.END,
        bytesToArrayBuffer(
          utf8Bytes(
            JSON.stringify({ reply: puckText(reply), transcript, ok: true }),
          ),
        ),
      );
    },
    error: async (message) => {
      await waitPending();
      await push(
        FRAME.ERROR,
        bytesToArrayBuffer(utf8Bytes(JSON.stringify({ message }))),
      );
    },
    wait: () => waitPending(),
  };
}

/** HTTP pump: emit a row as soon as it exists, even if a lower seq is in flight. */
export type UtterPumpState = {
  contiguous: number;
  seen: Set<number>;
};

export function takeFreshUtterFrames<T extends { seq: number }>(
  batch: T[],
  state: UtterPumpState,
): T[] {
  const fresh: T[] = [];
  for (const frame of batch) {
    if (!Number.isInteger(frame.seq) || frame.seq < 0) continue;
    if (state.seen.has(frame.seq)) continue;
    state.seen.add(frame.seq);
    fresh.push(frame);
  }
  while (state.seen.has(state.contiguous + 1)) {
    state.contiguous += 1;
  }
  return fresh;
}

/** Coalesce PCM into AUDIO payloads: first flush ASAP, then ~1024–2048, max 4096. */
export class AudioChunker {
  #buf: Uint8Array = new Uint8Array(0);
  #emitted = false;

  push(pcm: Uint8Array): Uint8Array[] {
    if (pcm.length === 0) return [];
    this.#buf = concatBytes(this.#buf, pcm);
    return this.#drain(false);
  }

  flush(): Uint8Array[] {
    return this.#drain(true);
  }

  #drain(force: boolean): Uint8Array[] {
    const out: Uint8Array[] = [];
    if (!this.#emitted && this.#buf.length > 0) {
      out.push(this.#shift(Math.min(this.#buf.length, AUDIO_FRAME_MAX)));
      this.#emitted = true;
    }
    while (this.#buf.length >= AUDIO_FRAME_MAX) {
      out.push(this.#shift(AUDIO_FRAME_MAX));
    }
    while (this.#buf.length >= AUDIO_FLUSH_MIN) {
      out.push(this.#shift(Math.min(this.#buf.length, AUDIO_FLUSH_HOT)));
    }
    if (force && this.#buf.length > 0) {
      while (this.#buf.length > 0) {
        out.push(this.#shift(Math.min(this.#buf.length, AUDIO_FRAME_MAX)));
      }
    }
    return out;
  }

  #shift(n: number): Uint8Array {
    const chunk = this.#buf.subarray(0, n);
    const copy = new Uint8Array(new ArrayBuffer(chunk.length));
    copy.set(chunk);
    this.#buf = this.#buf.subarray(n);
    return copy;
  }
}

export function wavFromPcmBytes(
  pcm: Uint8Array,
  sampleRate = SAMPLE_RATE,
): ArrayBuffer {
  const header = new Uint8Array(44);
  const view = new DataView(header.buffer);
  header.set([0x52, 0x49, 0x46, 0x46], 0);
  view.setUint32(4, 36 + pcm.length, true);
  header.set([0x57, 0x41, 0x56, 0x45, 0x66, 0x6d, 0x74, 0x20], 8);
  view.setUint32(16, 16, true);
  view.setUint16(20, 1, true);
  view.setUint16(22, 1, true);
  view.setUint32(24, sampleRate, true);
  view.setUint32(28, sampleRate * 2, true);
  view.setUint16(32, 2, true);
  view.setUint16(34, 16, true);
  header.set([0x64, 0x61, 0x74, 0x61], 36);
  view.setUint32(40, pcm.length, true);
  return bytesToArrayBuffer(concatBytes(header, pcm));
}

/** ~10 ms of silence when mute (or no AUDIO) wraps the same turn as a WAV. */
export function silentWav(sampleRate = SAMPLE_RATE): ArrayBuffer {
  return wavFromPcmBytes(new Uint8Array((sampleRate / 100) * 2), sampleRate);
}

export type FoldedUtter = {
  transcript: string;
  reply: string;
  pcm: Uint8Array;
  error: string | null;
  ended: boolean;
};

/** Thin WAV fallback: same frames as the stream path, wrapped at the end. */
export function foldUtterFrames(
  frames: Array<{ type: number; payload: Uint8Array }>,
): FoldedUtter {
  let transcript = "";
  let reply = "";
  let pcm = new Uint8Array(new ArrayBuffer(0));
  let error: string | null = null;
  let ended = false;
  for (const frame of frames) {
    if (frame.type === FRAME.AUDIO) {
      pcm = concatBytes(pcm, frame.payload);
      continue;
    }
    if (frame.type === FRAME.END) {
      ended = true;
      try {
        const parsed: unknown = JSON.parse(utf8String(frame.payload));
        if (parsed && typeof parsed === "object") {
          const rec = parsed as { reply?: unknown; transcript?: unknown };
          if (typeof rec.reply === "string") reply = rec.reply;
          if (typeof rec.transcript === "string") transcript = rec.transcript;
        }
      } catch {
        error = error ?? "bad END frame";
      }
      continue;
    }
    if (frame.type === FRAME.ERROR) {
      try {
        const parsed: unknown = JSON.parse(utf8String(frame.payload));
        if (
          parsed &&
          typeof parsed === "object" &&
          "message" in parsed &&
          typeof (parsed as { message: unknown }).message === "string"
        ) {
          error = (parsed as { message: string }).message;
        } else {
          error = "stream failed";
        }
      } catch {
        error = "stream failed";
      }
    }
  }
  return { transcript, reply, pcm, error, ended };
}

export function legacyWavFromFold(fold: FoldedUtter): ArrayBuffer {
  const pcm = clampFullWavPcm(fold.pcm);
  return pcm.length > 0 ? wavFromPcmBytes(pcm) : silentWav();
}

export function pcmFromWavBytes(wav: ArrayBuffer): Uint8Array {
  const bytes = new Uint8Array(wav);
  if (bytes.length >= 12 && ascii(bytes, 0, 4) === "RIFF") {
    let offset = 12;
    while (offset + 8 <= bytes.length) {
      const id = ascii(bytes, offset, 4);
      const size = new DataView(
        bytes.buffer,
        bytes.byteOffset + offset + 4,
        4,
      ).getUint32(0, true);
      if (id === "data") {
        const end =
          size === 0xffffffff || size === 0x7fffffff
            ? bytes.length
            : Math.min(bytes.length, offset + 8 + size);
        return bytes.subarray(offset + 8, end);
      }
      offset += 8 + size + (size % 2);
    }
  }
  return bytes;
}

function ascii(bytes: Uint8Array, start: number, len: number): string {
  return String.fromCharCode(...bytes.subarray(start, start + len));
}
