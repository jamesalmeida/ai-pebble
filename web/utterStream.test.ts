import assert from "node:assert/strict";
import { test } from "node:test";
import {
  AUDIO_FLUSH_HOT,
  AUDIO_FLUSH_MIN,
  AUDIO_FRAME_MAX,
  AudioChunker,
  CONVEX_BYTES_MAX,
  FRAME,
  FULL_WAV_PCM_CAP_BYTES,
  SAMPLE_RATE,
  STREAM_META,
  STREAM_PCM_SOFT_CAP_BYTES,
  streamMetaPayload,
  normalizeRibbonTheme,
  WAV_HEADER_BYTES,
  allocUtterSeq,
  clampFullWavPcm,
  clipPcmToCap,
  decodeFrames,
  encodeEndFrame,
  encodeErrorFrame,
  encodeFrame,
  encodeMetaFrame,
  encodeTextFrame,
  foldUtterFrames,
  legacyWavFromFold,
  pcmFromWavBytes,
  silentWav,
  streamWriter,
  takeFreshUtterFrames,
  utf8String,
  parsePebbleFirmwareVersion,
  wantsPebbleMute,
  wantsPebbleStream,
} from "./convex/utterStream.ts";
import { BRT_DEFAULT, VOL_DEFAULT } from "./convex/deviceLevels.ts";

function concat(...parts: Uint8Array[]): Uint8Array {
  const n = parts.reduce((sum, p) => sum + p.length, 0);
  const out = new Uint8Array(n);
  let o = 0;
  for (const p of parts) {
    out.set(p, o);
    o += p.length;
  }
  return out;
}

test("X-Pebble-Mute: 1 is independent of stream opt-in", () => {
  assert.equal(wantsPebbleMute(new Headers()), false);
  assert.equal(wantsPebbleMute(new Headers({ "X-Pebble-Mute": "1" })), true);
  assert.equal(wantsPebbleMute(new Headers({ "x-pebble-mute": "1" })), true);
  assert.equal(wantsPebbleMute(new Headers({ "X-Pebble-Mute": "0" })), false);
  assert.equal(
    wantsPebbleStream(new Headers({ "X-Pebble-Mute": "1" })),
    false,
  );
  assert.equal(
    wantsPebbleMute(
      new Headers({ "X-Pebble-Stream": "1", "X-Pebble-Mute": "1" }),
    ),
    true,
  );
  assert.equal(
    wantsPebbleStream(
      new Headers({ "X-Pebble-Stream": "1", "X-Pebble-Mute": "1" }),
    ),
    true,
  );
});

test("X-Pebble-Firmware parses a positive integer and ignores junk", () => {
  assert.equal(parsePebbleFirmwareVersion(new Headers()), null);
  assert.equal(
    parsePebbleFirmwareVersion(new Headers({ "X-Pebble-Firmware": "27" })),
    27,
  );
  assert.equal(
    parsePebbleFirmwareVersion(new Headers({ "x-pebble-firmware": " 21 " })),
    21,
  );
  assert.equal(
    parsePebbleFirmwareVersion(new Headers({ "X-Pebble-Firmware": "0" })),
    null,
  );
  assert.equal(
    parsePebbleFirmwareVersion(new Headers({ "X-Pebble-Firmware": "fw27" })),
    null,
  );
});

test("X-Pebble-Stream: 1 is a soft landing flag; absent stays the WAV wrap", () => {
  assert.equal(wantsPebbleStream(new Headers()), false);
  assert.equal(wantsPebbleStream(new Headers({ "X-Pebble-Stream": "1" })), true);
  assert.equal(
    wantsPebbleStream(new Headers({ "x-pebble-stream": "1" })),
    true,
  );
  assert.equal(wantsPebbleStream(new Headers({ "X-Pebble-Stream": " 1 " })), true);
  assert.equal(wantsPebbleStream(new Headers({ "X-Pebble-Stream": "0" })), false);
  assert.equal(
    wantsPebbleStream(new Headers({ "X-Pebble-Stream": "true" })),
    false,
  );
});

test("frame encode/decode round-trips type, big-endian length, and payload", () => {
  const payload = new Uint8Array([1, 2, 3, 9]);
  const wire = encodeFrame(FRAME.AUDIO, payload);
  assert.equal(wire[0], FRAME.AUDIO);
  assert.equal(wire[1], 0);
  assert.equal(wire[2], 0);
  assert.equal(wire[3], 0);
  assert.equal(wire[4], 4);
  const { frames, rest } = decodeFrames(wire);
  assert.equal(frames.length, 1);
  assert.equal(frames[0]?.type, FRAME.AUDIO);
  assert.deepEqual(Array.from(frames[0]?.payload ?? []), [1, 2, 3, 9]);
  assert.equal(rest.length, 0);
});

test("decodeFrames walks a concatenated META / REPLY_DELTA / AUDIO / END stream", () => {
  const meta = encodeMetaFrame();
  const delta = encodeTextFrame(FRAME.REPLY_DELTA, "hello");
  const audio = encodeFrame(FRAME.AUDIO, new Uint8Array(16).fill(7));
  const end = encodeEndFrame({ reply: "hello", transcript: "hi" });
  const { frames, rest } = decodeFrames(concat(meta, delta, audio, end));
  assert.equal(rest.length, 0);
  assert.equal(frames.length, 4);
  assert.equal(frames[0]?.type, FRAME.META);
  const parsed = JSON.parse(utf8String(frames[0]!.payload)) as ReturnType<
    typeof streamMetaPayload
  >;
  assert.deepEqual(parsed, {
    v: 1,
    sampleRate: SAMPLE_RATE,
    channels: 1,
    encoding: "pcm_s16le",
    brt: BRT_DEFAULT,
    vol: VOL_DEFAULT,
  });
  assert.equal(parsed.v, STREAM_META.v);
  assert.equal(frames[1]?.type, FRAME.REPLY_DELTA);
  assert.equal(utf8String(frames[1]!.payload), "hello");
  assert.equal(frames[2]?.type, FRAME.AUDIO);
  assert.equal(frames[2]?.payload.length, 16);
  assert.equal(frames[3]?.type, FRAME.END);
  assert.deepEqual(JSON.parse(utf8String(frames[3]!.payload)), {
    reply: "hello",
    transcript: "hi",
    ok: true,
  });
});

test("META includes rtt: 1 only when the admin response timer is on", () => {
  const on = encodeMetaFrame({ brt: 70, vol: 80, rtt: true });
  assert.deepEqual(JSON.parse(utf8String(decodeFrames(on).frames[0]!.payload)), {
    ...STREAM_META,
    brt: 70,
    vol: 80,
    rtt: 1,
  });

  const numeric = encodeMetaFrame({ rtt: 1 });
  assert.equal(
    (JSON.parse(utf8String(decodeFrames(numeric).frames[0]!.payload)) as {
      rtt?: number;
    }).rtt,
    1,
  );

  const off = encodeMetaFrame({ brt: 70, vol: 80, rtt: false });
  assert.deepEqual(JSON.parse(utf8String(decodeFrames(off).frames[0]!.payload)), {
    ...STREAM_META,
    brt: 70,
    vol: 80,
  });
  assert.equal(
    (
      JSON.parse(utf8String(decodeFrames(encodeMetaFrame()).frames[0]!.payload)) as {
        rtt?: number;
      }
    ).rtt,
    undefined,
  );

  const zero = encodeMetaFrame({ brt: 70, vol: 80, rtt: 0 });
  assert.deepEqual(JSON.parse(utf8String(decodeFrames(zero).frames[0]!.payload)), {
    ...STREAM_META,
    brt: 70,
    vol: 80,
  });
});

test("META includes tid only when rtt is on", () => {
  const on = encodeMetaFrame({
    brt: 70,
    vol: 80,
    rtt: true,
    tid: "abcd1234ef567890",
  });
  const onJson = JSON.parse(
    utf8String(decodeFrames(on).frames[0]!.payload),
  ) as Record<string, unknown>;
  assert.deepEqual(onJson, {
    ...STREAM_META,
    brt: 70,
    vol: 80,
    rtt: 1,
    tid: "abcd1234ef567890",
  });
  assert.equal("turn" in onJson, false);
  assert.equal("requestId" in onJson, false);
  assert.equal("responseTimer" in onJson, false);

  const off = encodeMetaFrame({
    brt: 70,
    vol: 80,
    rtt: false,
    tid: "abcd1234ef567890",
  });
  const offJson = JSON.parse(
    utf8String(decodeFrames(off).frames[0]!.payload),
  ) as Record<string, unknown>;
  assert.deepEqual(offJson, {
    ...STREAM_META,
    brt: 70,
    vol: 80,
  });
  assert.equal("tid" in offJson, false);
  assert.equal("rtt" in offJson, false);

  const maxTid = "a".repeat(32);
  const max = encodeMetaFrame({ rtt: true, tid: maxTid });
  assert.equal(
    (
      JSON.parse(utf8String(decodeFrames(max).frames[0]!.payload)) as {
        tid?: string;
      }
    ).tid,
    maxTid,
  );

  const tooLong = encodeMetaFrame({ rtt: true, tid: "a".repeat(33) });
  assert.equal(
    (
      JSON.parse(utf8String(decodeFrames(tooLong).frames[0]!.payload)) as {
        tid?: string;
      }
    ).tid,
    undefined,
  );

  const junk = encodeMetaFrame({ rtt: true, tid: "bad tid!" });
  assert.deepEqual(
    JSON.parse(utf8String(decodeFrames(junk).frames[0]!.payload)) as {
      rtt?: number;
      tid?: string;
    },
    { ...STREAM_META, brt: 70, vol: 80, rtt: 1 },
  );
});

test("META includes clamped brt/vol from already-loaded settings", () => {
  const custom = encodeMetaFrame({ brt: 40, vol: 20 });
  const { frames } = decodeFrames(custom);
  assert.deepEqual(JSON.parse(utf8String(frames[0]!.payload)), {
    ...STREAM_META,
    brt: 40,
    vol: 20,
  });

  const unset = encodeMetaFrame();
  assert.deepEqual(JSON.parse(utf8String(decodeFrames(unset).frames[0]!.payload)), {
    ...STREAM_META,
    brt: BRT_DEFAULT,
    vol: VOL_DEFAULT,
  });

  const outOfRange = encodeMetaFrame({ brt: 1, vol: 200 });
  assert.deepEqual(
    JSON.parse(utf8String(decodeFrames(outOfRange).frames[0]!.payload)),
    { ...STREAM_META, brt: 10, vol: 100 },
  );
});

test("decodeFrames holds a partial trailing frame in rest", () => {
  const full = encodeTextFrame(FRAME.USER_TRANSCRIPT, "kid");
  const truncated = full.subarray(0, 6);
  const { frames, rest } = decodeFrames(concat(full, truncated));
  assert.equal(frames.length, 1);
  assert.equal(utf8String(frames[0]!.payload), "kid");
  assert.deepEqual(Array.from(rest), Array.from(truncated));
});

test("ERROR frame is JSON { message }", () => {
  const wire = encodeErrorFrame("voice session failed");
  const { frames } = decodeFrames(wire);
  assert.equal(frames[0]?.type, FRAME.ERROR);
  assert.deepEqual(JSON.parse(utf8String(frames[0]!.payload)), {
    message: "voice session failed",
  });
});

test("AudioChunker flushes first AUDIO immediately, then 1024–2048, max 4096", () => {
  const chunker = new AudioChunker();
  const first = chunker.push(new Uint8Array(80).fill(1));
  assert.equal(first.length, 1);
  assert.equal(first[0]?.length, 80);

  const tiny = chunker.push(new Uint8Array(200).fill(2));
  assert.equal(tiny.length, 0);

  const hot = chunker.push(new Uint8Array(AUDIO_FLUSH_MIN).fill(3));
  assert.equal(hot.length, 1);
  assert.ok((hot[0]?.length ?? 0) >= AUDIO_FLUSH_MIN);
  assert.ok((hot[0]?.length ?? 0) <= AUDIO_FLUSH_HOT);

  const huge = chunker.push(new Uint8Array(AUDIO_FRAME_MAX + 100).fill(4));
  assert.ok(huge.some((c) => c.length === AUDIO_FRAME_MAX));
  for (const c of huge) {
    assert.ok(c.length <= AUDIO_FRAME_MAX);
  }
  const tail = chunker.flush();
  for (const c of tail) {
    assert.ok(c.length <= AUDIO_FRAME_MAX);
  }
});

test("allocUtterSeq is synchronous so concurrent pushes stay monotonic", async () => {
  const counter = { next: 0 };
  const assigned: number[] = [];
  const work = async (delayMs: number) => {
    const seq = allocUtterSeq(counter);
    assigned.push(seq);
    await new Promise((r) => setTimeout(r, delayMs));
  };
  await Promise.all([work(15), work(5), work(0)]);
  assert.deepEqual(assigned, [0, 1, 2]);
  assert.equal(counter.next, 3);
});

test("REPLY_DELTA enqueue is not chained behind AUDIO mutations", async () => {
  const started: number[] = [];
  const finished: number[] = [];
  const release: Array<() => void> = [];
  const push = (type: number, _payload: ArrayBuffer) => {
    started.push(type);
    return new Promise<void>((resolve) => {
      release.push(() => {
        finished.push(type);
        resolve();
      });
    });
  };

  const sink = streamWriter(push);
  sink.audio(new Uint8Array(80));
  sink.replyDelta("he");
  sink.replyDelta("llo");
  await Promise.resolve();

  assert.equal(started.filter((t) => t === FRAME.REPLY_DELTA).length, 2);
  assert.equal(started.includes(FRAME.AUDIO), true);
  assert.equal(finished.length, 0);

  const textIdx = started
    .map((t, i) => (t === FRAME.REPLY_DELTA ? i : -1))
    .filter((i) => i >= 0);
  const audioIdx = started.indexOf(FRAME.AUDIO);
  for (const i of textIdx) release[i]!();
  await Promise.resolve();
  assert.deepEqual(finished, [FRAME.REPLY_DELTA, FRAME.REPLY_DELTA]);
  assert.equal(finished.includes(FRAME.AUDIO), false);

  release[audioIdx]!();
  await sink.wait();
  assert.equal(finished.at(-1), FRAME.AUDIO);
});

test("end waits for outstanding text before pushing END", async () => {
  const order: string[] = [];
  let releaseText: (() => void) | undefined;
  const push = (type: number, _payload: ArrayBuffer) => {
    if (type === FRAME.REPLY_DELTA) {
      return new Promise<void>((resolve) => {
        releaseText = () => {
          order.push("delta");
          resolve();
        };
      });
    }
    if (type === FRAME.END) {
      order.push("end");
      return Promise.resolve();
    }
    return Promise.resolve();
  };

  const sink = streamWriter(push);
  sink.replyDelta("hi");
  const ended = sink.end({ reply: "hi", transcript: "q" });
  await Promise.resolve();
  assert.equal(order.includes("end"), false);
  releaseText!();
  await ended;
  assert.deepEqual(order, ["delta", "end"]);
});

test("HTTP pump emits REPLY_DELTA even when a lower AUDIO seq is still missing", () => {
  const state = { contiguous: -1, seen: new Set<number>() };
  const first = takeFreshUtterFrames(
    [{ seq: 2, type: FRAME.REPLY_DELTA }],
    state,
  );
  assert.deepEqual(
    first.map((f) => f.seq),
    [2],
  );
  assert.equal(state.contiguous, -1);

  const second = takeFreshUtterFrames(
    [
      { seq: 0, type: FRAME.AUDIO },
      { seq: 1, type: FRAME.AUDIO },
      { seq: 2, type: FRAME.REPLY_DELTA },
    ],
    state,
  );
  assert.deepEqual(
    second.map((f) => f.seq),
    [0, 1],
  );
  assert.equal(state.contiguous, 2);
});

test("REPLY_DELTA bytes never change AUDIO chunking", () => {
  const chunker = new AudioChunker();
  const text = encodeTextFrame(FRAME.REPLY_DELTA, "word ");
  const audio = chunker.push(new Uint8Array(64).fill(9));
  assert.equal(audio[0]?.length, 64);
  assert.notEqual(audio[0]?.[0], text[0]);
});

test("WAV fallback folds the same frames: AUDIO+END wrap PCM; mute is silent + text", () => {
  const pcm = new Uint8Array(8).fill(3);
  const withAudio = foldUtterFrames([
    { type: FRAME.REPLY_DELTA, payload: new TextEncoder().encode("hi") },
    { type: FRAME.AUDIO, payload: pcm },
    {
      type: FRAME.END,
      payload: new TextEncoder().encode(
        JSON.stringify({ reply: "hi", transcript: "hey", ok: true }),
      ),
    },
  ]);
  assert.equal(withAudio.ended, true);
  assert.equal(withAudio.error, null);
  assert.equal(withAudio.reply, "hi");
  assert.equal(withAudio.transcript, "hey");
  assert.deepEqual(Array.from(withAudio.pcm), Array.from(pcm));
  assert.deepEqual(
    Array.from(new Uint8Array(pcmFromWavBytes(legacyWavFromFold(withAudio)))),
    Array.from(pcm),
  );

  const muted = foldUtterFrames([
    { type: FRAME.REPLY_DELTA, payload: new TextEncoder().encode("ok") },
    {
      type: FRAME.END,
      payload: new TextEncoder().encode(
        JSON.stringify({ reply: "ok", transcript: "q", ok: true }),
      ),
    },
  ]);
  assert.equal(muted.pcm.length, 0);
  const silent = new Uint8Array(pcmFromWavBytes(legacyWavFromFold(muted)));
  assert.ok(silent.length > 0);
  assert.ok(silent.every((b) => b === 0));

  const failed = foldUtterFrames([
    {
      type: FRAME.ERROR,
      payload: new TextEncoder().encode(JSON.stringify({ message: "boom" })),
    },
  ]);
  assert.equal(failed.error, "boom");
  assert.equal(failed.ended, false);
});

test("silentWav is a tiny valid PCM WAV with no audible samples", () => {
  const wav = silentWav();
  assert.ok(wav.byteLength < 512);
  const pcm = pcmFromWavBytes(wav);
  assert.ok(pcm.length > 0);
  assert.ok(pcm.length % 2 === 0);
  assert.ok(pcm.every((b) => b === 0));
});

test("clipPcmToCap sample-aligns and stops at the stream / WAV budgets", () => {
  assert.equal(STREAM_PCM_SOFT_CAP_BYTES, SAMPLE_RATE * 2 * 60);
  assert.equal(FULL_WAV_PCM_CAP_BYTES, SAMPLE_RATE * 2 * 30);
  assert.ok(FULL_WAV_PCM_CAP_BYTES + WAV_HEADER_BYTES <= CONVEX_BYTES_MAX);

  const first = clipPcmToCap(new Uint8Array(100), 0, 64);
  assert.equal(first.length, 64);
  const rest = clipPcmToCap(new Uint8Array(100), 64, 64);
  assert.equal(rest.length, 0);
  const oddCap = clipPcmToCap(new Uint8Array(9), 0, 7);
  assert.equal(oddCap.length, 6);
  assert.equal(clampFullWavPcm(new Uint8Array(FULL_WAV_PCM_CAP_BYTES + 80)).length, FULL_WAV_PCM_CAP_BYTES);
});

test("streamWriter drops AUDIO after the ~60s soft cap and still ends", async () => {
  const audioBytes: number[] = [];
  let ended = false;
  const push = (type: number, payload: ArrayBuffer) => {
    if (type === FRAME.AUDIO) audioBytes.push(payload.byteLength);
    if (type === FRAME.END) ended = true;
    return Promise.resolve();
  };
  const sink = streamWriter(push);
  sink.audio(new Uint8Array(STREAM_PCM_SOFT_CAP_BYTES - 16).fill(1));
  sink.audio(new Uint8Array(64).fill(2));
  sink.audio(new Uint8Array(32).fill(3));
  sink.replyDelta("once upon a time");
  await sink.end({ reply: "once upon a time", transcript: "story" });
  const total = audioBytes.reduce((n, b) => n + b, 0);
  assert.equal(total, STREAM_PCM_SOFT_CAP_BYTES);
  assert.equal(ended, true);
});

test("legacy WAV wrap clamps over-long PCM instead of overflowing v.bytes()", () => {
  const pcm = new Uint8Array(FULL_WAV_PCM_CAP_BYTES + 4_000).fill(5);
  const fold = foldUtterFrames([
    { type: FRAME.AUDIO, payload: pcm },
    {
      type: FRAME.END,
      payload: new TextEncoder().encode(
        JSON.stringify({ reply: "long", transcript: "story", ok: true }),
      ),
    },
  ]);
  assert.equal(fold.pcm.length, pcm.length);
  const wav = legacyWavFromFold(fold);
  assert.ok(wav.byteLength <= CONVEX_BYTES_MAX);
  assert.equal(pcmFromWavBytes(wav).length, FULL_WAV_PCM_CAP_BYTES);
});

test("pcmFromWavBytes strips a RIFF header and leaves raw PCM", () => {
  const pcm = new Uint8Array([9, 8, 7, 6]);
  const wav = new Uint8Array(44 + pcm.length);
  const view = new DataView(wav.buffer);
  wav.set([0x52, 0x49, 0x46, 0x46], 0); // RIFF
  view.setUint32(4, 36 + pcm.length, true);
  wav.set([0x57, 0x41, 0x56, 0x45, 0x66, 0x6d, 0x74, 0x20], 8);
  view.setUint32(16, 16, true);
  view.setUint16(20, 1, true);
  view.setUint16(22, 1, true);
  view.setUint32(24, SAMPLE_RATE, true);
  view.setUint32(28, SAMPLE_RATE * 2, true);
  view.setUint16(32, 2, true);
  view.setUint16(34, 16, true);
  wav.set([0x64, 0x61, 0x74, 0x61], 36);
  view.setUint32(40, pcm.length, true);
  wav.set(pcm, 44);
  assert.deepEqual(Array.from(pcmFromWavBytes(wav.buffer)), [9, 8, 7, 6]);
});

test("META carries a valid ribbon theme as rib and drops a bad one (fw 59)", () => {
  // Prism: 5 strands + 7 sliders, the firmware default.
  const prism = Uint8Array.from([
    1, 5, 0x2f, 0x6b, 0xff, 0x38, 0xd6, 0xff, 0xff, 0xf1, 0xb8, 0xff, 0x9a, 0x2e, 0xff, 0x3b, 0x4e,
    55, 35, 30, 55, 25, 55, 70,
  ]);
  const b64 = btoa(String.fromCharCode(...prism));
  assert.equal(streamMetaPayload({ rib: b64 }).rib, b64);
  assert.equal(normalizeRibbonTheme(b64), b64);
  assert.equal("rib" in streamMetaPayload({}), false);
  const bad = (bytes: number[]) => btoa(String.fromCharCode(...bytes));
  for (const raw of [
    bad([2, ...prism.slice(1)]), // version
    bad([1, 1, 1, 2, 3, 1, 2, 3, 4, 5, 6, 7]), // one strand
    bad([...prism.slice(0, -1)]), // short
    bad([...prism.slice(0, -1), 101]), // slider over 100
    "not base64!",
    "",
  ]) {
    assert.equal(normalizeRibbonTheme(raw), null, raw);
    assert.equal("rib" in streamMetaPayload({ rib: raw }), false);
  }
});

test("META carries idlePreconnect as ipc 1/0 when provided and omits when unset (#148)", () => {
  assert.equal("ipc" in streamMetaPayload({}), false);
  assert.equal(streamMetaPayload({ ipc: true }).ipc, 1);
  assert.equal(streamMetaPayload({ ipc: false }).ipc, 0);
  assert.equal(streamMetaPayload({ ipc: 1 }).ipc, 1);
  assert.equal(streamMetaPayload({ ipc: 0 }).ipc, 0);
});
