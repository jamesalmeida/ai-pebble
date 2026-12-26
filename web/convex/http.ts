import { httpRouter } from "convex/server";
import { toPcmWav } from "./imaAdpcm";
import { parseWifiReport } from "./wifiReport";
import { encodeWifiPriority, wifiPriorityHmacMessage } from "./wifiPriority";
import { httpAction, type ActionCtx } from "./_generated/server";
import { internal } from "./_generated/api";
import type { Id } from "./_generated/dataModel";
import { getAuthUserId } from "@convex-dev/auth/server";
import { auth } from "./auth";
import {
  firmwareHmacMessage,
  hmacSha256Hex,
  sha256BytesHex,
  sha256Hex,
} from "./lib";
import { assistantNameInstruction } from "./assistantName";
import { childNameInstruction } from "./childName";
import { memoryFactsInstruction } from "./memory";
import {
  localClockInstruction,
  QUIET_HOURS_423_BODY,
  utterRefuseReason,
} from "./quietHours";
import {
  FRAME,
  UTTER_STREAM_CONTENT_TYPE,
  encodeErrorFrame,
  encodeFrame,
  encodeMetaFrame,
  foldUtterFrames,
  legacyWavFromFold,
  takeFreshUtterFrames,
  utf8Bytes,
  parsePebbleFirmwareVersion,
  wantsPebbleMute,
  wantsPebbleStream,
  type UtterPumpState,
  puckText,
} from "./utterStream";
import {
  deviceLatencyReportHasMarks,
  mergeDeviceLatencyReport,
  newLatencyTurnId,
  parseDeviceLatencyBody,
  parseDeviceLatencyHeaders,
  type DeviceLatencyReport,
} from "./latencyLib";
import { resolveVoiceChoice } from "./voiceCatalog";

const http = httpRouter();
auth.addHttpRoutes(http);

const MAX_FIRMWARE_BYTES = 6_500_000;

function bearerToken(request: Request): string {
  const header = request.headers.get("Authorization") ?? "";
  return header.replace(/^Bearer\s+/i, "").trim();
}

type UtterTarget = NonNullable<
  Awaited<ReturnType<typeof lookupDeviceByToken>>
>;

async function lookupDeviceByToken(ctx: ActionCtx, token: string) {
  const tokenHash = await sha256Hex(token);
  return await ctx.runQuery(internal.deviceInternal.getByTokenHash, {
    tokenHash,
  });
}

http.route({
  path: "/v1/utter",
  method: "POST",
  handler: httpAction(async (ctx, request) => {
    const header = request.headers.get("Authorization") ?? "";
    const token = header.replace(/^Bearer\s+/i, "").trim();
    if (!token) {
      return new Response("missing device token", { status: 401 });
    }

    const found = await lookupDeviceByToken(ctx, token);
    if (!found?.device || !found.settings) {
      return new Response("unknown device", { status: 401 });
    }
    return await handleUtter(ctx, request, found, "puck");
  }),
});

/**
 * The iOS app speaks as one of the signed-in parent's pebbles: same thread,
 * memories, names, voice, pause and quiet hours as the puck. Auth is the
 * Convex Auth JWT (`Authorization: Bearer <jwt>`) plus `X-Pebble-Device`.
 * Always streams; never records firmware, brightness/volume or latency rows.
 */
http.route({
  path: "/v1/app/utter",
  method: "POST",
  handler: httpAction(async (ctx, request) => {
    // A malformed or expired JWT throws here; answer 401 so the app
    // refreshes its token and retries once.
    let userId: Id<"users"> | null = null;
    try {
      userId = await getAuthUserId(ctx);
    } catch {
      userId = null;
    }
    if (!userId) {
      return new Response("not signed in", { status: 401 });
    }
    const deviceId = (request.headers.get("X-Pebble-Device") ?? "").trim();
    if (!deviceId) {
      return new Response("missing pebble", { status: 400 });
    }
    const found = await ctx.runQuery(internal.deviceInternal.getOwnedForApp, {
      deviceId,
      userId,
    });
    if (!found?.device || !found.settings) {
      return new Response("unknown pebble", { status: 404 });
    }
    return await handleUtter(ctx, request, found, "app");
  }),
});

async function handleUtter(
  ctx: ActionCtx,
  request: Request,
  found: UtterTarget,
  client: "puck" | "app",
): Promise<Response> {
  const settings = found.settings!;
  const app = client === "app";
  // Pause and quiet hours refuse before reading WAV / STT / TTS.
  // Arithmetic only — no extra query. Allowed turns are unchanged.
  const refuse = utterRefuseReason(settings, Date.now());
  // fw 53 reads X-Pebble-Refused to show "paused" / "quiet time"
  // instead of a red net? face. Body text unchanged for older firmware.
  if (refuse === "paused") {
    return new Response("device paused", {
      status: 423,
      headers: { "X-Pebble-Refused": "paused" },
    });
  }
  if (refuse === "quiet") {
    return new Response(QUIET_HOURS_423_BODY, {
      status: 423,
      headers: { "X-Pebble-Refused": "quiet" },
    });
  }

  const threadHeader = (request.headers.get("X-Thread") ?? "continue")
    .trim()
    .toLowerCase();
  const wantNew = threadHeader === "new";
  // #103: read thread recap + memories while the WAV body is still arriving,
  // in one query instead of three serial round trips.
  const [uploaded, context] = await Promise.all([
    request.arrayBuffer(),
    ctx.runQuery(internal.deviceInternal.utterContext, {
      deviceId: found.device._id,
      wantNew,
    }),
  ]);
  // fw 56 uploads IMA ADPCM (4x smaller on weak Wi-Fi); everything
  // downstream reads plain PCM16. PCM uploads pass through unchanged.
  const wav = toPcmWav(uploaded);
  if (wav.byteLength < 100) {
    return new Response("empty audio", { status: 400 });
  }
  const { history, memoryFacts } = context;
  const autoPauseOnFlag = settings.autoPauseOnFlag === true;
  const clockLine = localClockInstruction(settings.quietHoursTimeZone);
  const systemPrompt = `${settings.systemPrompt}\n${childNameInstruction(settings.childName)}\n${assistantNameInstruction(settings.assistantName)}\n${memoryFactsInstruction(memoryFacts)}`;
  const prior = history.map(
    (m: { role: "user" | "assistant"; text: string }) => ({
      role: m.role,
      text: m.text,
    }),
  );

  const mute = wantsPebbleMute(request.headers);
  // The app is not the puck: never record its version as the pebble's
  // firmware, and keep the #89 device/server latency pairs puck-only.
  const firmwareVersion = app
    ? null
    : parsePebbleFirmwareVersion(request.headers);
  const responseTimer = !app && settings.responseTimer === true;
  const idlePreconnect = !app && settings.idlePreconnect === true;
  // Mint once per utter — sync, no I/O. META `tid` only (≤32). Echo on /v1/latency.
  const turnId = responseTimer ? newLatencyTurnId() : undefined;
  // Legacy / non-stream only. Streaming first-audio is unknown while this
  // POST is open — fw 30 must fire POST /v1/latency after I2S starts.
  const deviceLatency = responseTimer
    ? parseDeviceLatencyHeaders(request.headers)
    : {};
  const utter: UtterArgs = {
    wav,
    deviceId: found.device._id,
    wantNew,
    systemPrompt,
    clockLine,
    history: prior,
    voiceId: settings.voiceId,
    voiceProvider: settings.voiceProvider,
    voiceModel: settings.voiceModel,
    autoPauseOnFlag,
    assistantName: settings.assistantName,
    mute,
    brightness: settings.brightness,
    volume: settings.volume,
    ribbonTheme: settings.ribbonTheme,
    firmwareVersion: firmwareVersion ?? undefined,
    responseTimer,
    idlePreconnect,
    deviceLatency,
    turnId,
    via: app ? "app" : undefined,
  };
  // Soft landing flag. Stream + mute are the product; no-header WAV is a thin wrap.
  if (app || wantsPebbleStream(request.headers)) {
    return await streamUtter(ctx, utter);
  }
  return await wavFallbackUtter(ctx, utter);
}

const STREAM_POLL_MS = 20;
/** Must outlast a ~60 s streamed story plus S2S setup (VOICE_TIMEOUT_MS is 75 s). */
const STREAM_TIMEOUT_MS = 90_000;
const STREAM_TAKE = 32;

async function takeUtterBatch(
  ctx: ActionCtx,
  requestId: string,
  pump: UtterPumpState,
): Promise<Array<{ seq: number; type: number; payload: ArrayBuffer }>> {
  const fresh: Array<{ seq: number; type: number; payload: ArrayBuffer }> = [];
  let cursor = pump.contiguous;
  for (;;) {
    const batch = await ctx.runQuery(internal.utterStreamStore.takeAfter, {
      requestId,
      afterSeq: cursor,
    });
    if (batch.length === 0) break;
    fresh.push(...takeFreshUtterFrames(batch, pump));
    const last = batch[batch.length - 1];
    if (last && last.seq > cursor) cursor = last.seq;
    if (batch.length < STREAM_TAKE) break;
  }
  return fresh;
}

type UtterArgs = {
  wav: ArrayBuffer;
  deviceId: Id<"devices">;
  wantNew: boolean;
  systemPrompt: string;
  clockLine: string;
  history: Array<{ role: "user" | "assistant"; text: string }>;
  voiceId: string;
  voiceProvider?: string;
  voiceModel?: string;
  autoPauseOnFlag: boolean;
  assistantName?: string;
  mute: boolean;
  brightness?: number;
  volume?: number;
  ribbonTheme?: string;
  firmwareVersion?: number;
  responseTimer: boolean;
  idlePreconnect: boolean;
  deviceLatency: DeviceLatencyReport;
  turnId?: string;
  via?: "app";
};

async function pumpUtterFrames(
  ctx: ActionCtx,
  args: UtterArgs,
  onFrame: (type: number, payload: Uint8Array) => Promise<void>,
): Promise<void> {
  const requestId = crypto.randomUUID();
  await ctx.runMutation(internal.utterStreamStore.open, { requestId });
  const actionPromise = ctx.runAction(internal.xai.voiceTurnStream, {
    requestId,
    wav: args.wav,
    systemPrompt: args.systemPrompt,
    clockLine: args.clockLine,
    history: args.history,
    voiceId: args.voiceId,
    voiceProvider: args.voiceProvider,
    voiceModel: args.voiceModel,
    deviceId: args.deviceId,
    autoPauseOnFlag: args.autoPauseOnFlag,
    assistantName: args.assistantName,
    wantNew: args.wantNew,
    mute: args.mute,
    firmwareVersion: args.firmwareVersion,
    via: args.via,
  });
  const pump: UtterPumpState = { contiguous: -1, seen: new Set<number>() };
  const started = Date.now();
  try {
    let sawTerminal = false;
    while (!sawTerminal) {
      if (Date.now() - started > STREAM_TIMEOUT_MS) {
        await onFrame(
          FRAME.ERROR,
          utf8Bytes(JSON.stringify({ message: "stream timed out" })),
        );
        break;
      }
      const batch = await takeUtterBatch(ctx, requestId, pump);
      for (const frame of batch) {
        await onFrame(frame.type, new Uint8Array(frame.payload));
        if (frame.type === FRAME.END || frame.type === FRAME.ERROR) {
          sawTerminal = true;
        }
      }
      if (sawTerminal) break;
      const status = await ctx.runQuery(internal.utterStreamStore.getStatus, {
        requestId,
      });
      if (status?.status === "error" && batch.length === 0) {
        await onFrame(
          FRAME.ERROR,
          utf8Bytes(
            JSON.stringify({
              message: status.errorMessage || "stream failed",
            }),
          ),
        );
        break;
      }
      if (status?.status === "done" && batch.length === 0) {
        break;
      }
      await new Promise((r) => setTimeout(r, STREAM_POLL_MS));
    }
    try {
      await actionPromise;
    } catch (err) {
      console.error("voiceTurnStream rejected", err);
    }
  } finally {
    try {
      await ctx.runMutation(internal.utterStreamStore.cleanup, { requestId });
    } catch (err) {
      console.error("utter stream cleanup failed", err);
    }
  }
}

function scheduleLatencySample(
  ctx: ActionCtx,
  args: {
    deviceId: Id<"devices">;
    source: "device" | "server";
    firmwareVersion?: number;
    tFirstAudioMs?: number;
    tMetaMs?: number;
    turnId?: string;
    voiceEngine?: string;
  },
): void {
  const payload: {
    deviceId: Id<"devices">;
    source: "device" | "server";
    firmwareVersion?: number;
    tFirstAudioMs?: number;
    tMetaMs?: number;
    turnId?: string;
    voiceEngine?: string;
  } = {
    deviceId: args.deviceId,
    source: args.source,
  };
  if (args.tFirstAudioMs !== undefined) payload.tFirstAudioMs = args.tFirstAudioMs;
  // tMetaMs is Convex-internal (server sample). Device header is First-Audio only.
  if (args.source === "server" && args.tMetaMs !== undefined) {
    payload.tMetaMs = args.tMetaMs;
  }
  if (args.firmwareVersion !== undefined) {
    payload.firmwareVersion = args.firmwareVersion;
  }
  if (args.turnId !== undefined) payload.turnId = args.turnId;
  if (args.voiceEngine !== undefined) payload.voiceEngine = args.voiceEngine;
  void ctx.scheduler
    .runAfter(0, internal.latency.recordSample, payload)
    .catch((err) => {
      console.error("latency record failed", err);
    });
}

function attachLatencyTap(
  ctx: ActionCtx,
  args: UtterArgs,
  requestStartedAt: number,
  onFrame: (type: number, payload: Uint8Array) => Promise<void>,
  tMetaMs?: number,
): (type: number, payload: Uint8Array) => Promise<void> {
  if (!args.responseTimer) return onFrame;
  let loggedServer = false;
  return async (type, payload) => {
    await onFrame(type, payload);
    if (loggedServer || type !== FRAME.AUDIO) return;
    loggedServer = true;
    scheduleLatencySample(ctx, {
      deviceId: args.deviceId,
      source: "server",
      tFirstAudioMs: Date.now() - requestStartedAt,
      tMetaMs,
      firmwareVersion: args.firmwareVersion,
      turnId: args.turnId,
      voiceEngine: voiceEngineLabel(args),
    });
  };
}

function voiceEngineLabel(args: UtterArgs): string {
  const voice = resolveVoiceChoice({
    provider: args.voiceProvider,
    model: args.voiceModel,
    voiceId: args.voiceId,
  });
  return `${voice.provider}/${voice.model}`;
}

async function streamUtter(
  ctx: ActionCtx,
  args: UtterArgs,
): Promise<Response> {
  const { readable, writable } = new TransformStream<Uint8Array, Uint8Array>();
  const writer = writable.getWriter();
  const requestStartedAt = Date.now();

  void (async () => {
    try {
      await writer.write(
        encodeMetaFrame({
          brt: args.brightness,
          vol: args.volume,
          rib: args.ribbonTheme,
          rtt: args.responseTimer,
          tid: args.turnId,
          ipc: args.via ? undefined : args.idlePreconnect,
        }),
      );
      const tMetaMs = Date.now() - requestStartedAt;
      if (
        args.responseTimer &&
        deviceLatencyReportHasMarks(args.deviceLatency)
      ) {
        scheduleLatencySample(ctx, {
          deviceId: args.deviceId,
          source: "device",
          firmwareVersion: args.firmwareVersion,
          turnId: args.turnId,
          ...args.deviceLatency,
        });
      }
      await pumpUtterFrames(
        ctx,
        args,
        attachLatencyTap(
          ctx,
          args,
          requestStartedAt,
          async (type, payload) => {
            await writer.write(encodeFrame(type, payload));
          },
          tMetaMs,
        ),
      );
    } catch (err) {
      console.error("utter stream pump failed", err);
      try {
        await writer.write(
          encodeErrorFrame(
            err instanceof Error ? err.message : "stream failed",
          ),
        );
      } catch {
        // writer may already be closed
      }
    } finally {
      try {
        await writer.close();
      } catch {
        // already closed
      }
    }
  })();

  return new Response(readable, {
    status: 200,
    headers: {
      "Content-Type": UTTER_STREAM_CONTENT_TYPE,
      "X-Pebble-Stream": "1",
      "Cache-Control": "no-store",
    },
  });
}

/** Same turn as stream; wrap AUDIO + END as today's full WAV until firmware opts in. */
async function wavFallbackUtter(
  ctx: ActionCtx,
  args: UtterArgs,
): Promise<Response> {
  const collected: Array<{ type: number; payload: Uint8Array }> = [];
  const requestStartedAt = Date.now();
  if (args.responseTimer && deviceLatencyReportHasMarks(args.deviceLatency)) {
    scheduleLatencySample(ctx, {
      deviceId: args.deviceId,
      source: "device",
      firmwareVersion: args.firmwareVersion,
      turnId: args.turnId,
      ...args.deviceLatency,
    });
  }
  try {
    await pumpUtterFrames(
      ctx,
      args,
      attachLatencyTap(ctx, args, requestStartedAt, async (type, payload) => {
        collected.push({ type, payload });
      }),
    );
  } catch (err) {
    console.error("utter wav fallback failed", err);
    return new Response(
      err instanceof Error ? err.message : "utter failed",
      { status: 502 },
    );
  }
  const fold = foldUtterFrames(collected);
  if (fold.error) {
    return new Response(fold.error, { status: 502 });
  }
  if (!fold.ended) {
    return new Response("utter failed", { status: 502 });
  }
  return new Response(legacyWavFromFold(fold), {
    status: 200,
    headers: {
      "Content-Type": "audio/wav",
      "X-Transcript": encodeURIComponent(fold.transcript),
      "X-Reply": encodeURIComponent(puckText(fold.reply)),
    },
  });
}

http.route({
  path: "/v1/health",
  method: "GET",
  handler: httpAction(async () => new Response("ok")),
});

/**
 * #89 device first-audio report (fw 30 streaming).
 * Same Bearer as /v1/utter. Header and/or JSON body. 204 always when
 * the token is valid — toggle off / missing marks is a no-op (fire-and-forget).
 * Optional `X-Pebble-Turn-Id` and/or JSON `turnId` echo locked META `tid`
 * (opaque ≤32; never META `turn` / `requestId`) so the desk can pair this
 * row with the server first-byte sample.
 */
http.route({
  path: "/v1/latency",
  method: "POST",
  handler: httpAction(async (ctx, request) => {
    const token = bearerToken(request);
    if (!token) {
      return new Response("missing device token", { status: 401 });
    }
    const tokenHash = await sha256Hex(token);
    const found = await ctx.runQuery(internal.deviceInternal.getByTokenHash, {
      tokenHash,
    });
    if (!found?.device || !found.settings) {
      return new Response("unknown device", { status: 401 });
    }

    const headerMarks = parseDeviceLatencyHeaders(request.headers);
    const bodyMarks = parseDeviceLatencyBody(await readOptionalJson(request));
    const merged = mergeDeviceLatencyReport(headerMarks, bodyMarks);
    const firmwareVersion =
      merged.firmwareVersion ??
      parsePebbleFirmwareVersion(request.headers) ??
      undefined;

    if (deviceLatencyReportHasMarks(merged)) {
      await ctx.runMutation(internal.latency.recordSample, {
        deviceId: found.device._id,
        source: "device",
        tFirstAudioMs: merged.tFirstAudioMs,
        ...(firmwareVersion !== undefined ? { firmwareVersion } : {}),
        ...(merged.turnId !== undefined ? { turnId: merged.turnId } : {}),
        ...(merged.stages ? { stages: merged.stages } : {}),
      });
    }
    return new Response(null, { status: 204 });
  }),
});

async function readOptionalJson(request: Request): Promise<unknown> {
  const text = await request.text();
  if (!text.trim()) return undefined;
  try {
    return JSON.parse(text) as unknown;
  } catch {
    return undefined;
  }
}

http.route({
  path: "/v1/firmware",
  method: "GET",
  handler: httpAction(async (ctx, request) => {
    const reportReceivedAt = Date.now();
    const token = bearerToken(request);
    if (!token) return new Response("missing device token", { status: 401 });
    const tokenHash = await sha256Hex(token);
    const found = await ctx.runQuery(internal.deviceInternal.getByTokenHash, {
      tokenHash,
    });
    if (!found?.device) return new Response("unknown device", { status: 401 });

    const wifiReport = parseWifiReport(request.headers.get("X-Pebble-Wifi"));
    if (wifiReport) {
      // Existing check only; no work added to the utter/audio path. A report
      // failure must not prevent the signed firmware manifest from loading.
      try {
        await ctx.scheduler.runAfter(0, internal.wifi.record, {
          deviceId: found.device._id,
          ...wifiReport,
          reportedAt: reportReceivedAt,
        });
      } catch {
        console.warn("Wi-Fi report scheduling failed");
      }
    }

    const reported = parsePebbleFirmwareVersion(request.headers);
    if (reported !== null) {
      await ctx.runMutation(internal.deviceInternal.recordFirmwareVersion, {
        deviceId: found.device._id,
        version: reported,
      });
    }

    const hmacKey = process.env.FIRMWARE_HMAC_KEY ?? "";
    if (hmacKey.length < 16) {
      return new Response("firmware hmac not configured", { status: 503 });
    }

    const row = await ctx.runQuery(internal.firmware.getLatest, {});
    if (!row) return new Response("no firmware", { status: 404 });

    const hmac = await hmacSha256Hex(
      hmacKey,
      firmwareHmacMessage(row.version, row.sha256, row.size),
    );
    const wifiFields: {wifiOrder?: string; wifiOrderHmac?: string} = {};
    // Independent signed command; old firmware safely ignores these fields.
    // Failure here must never block a valid OTA manifest.
    try {
      const priority = await ctx.runQuery(internal.wifi.getPriority, {deviceId: found.device._id});
      if (priority) {
        const payload = encodeWifiPriority(priority.ssids, priority.revision);
        wifiFields.wifiOrder = payload;
        wifiFields.wifiOrderHmac = await hmacSha256Hex(hmacKey, wifiPriorityHmacMessage(token, payload));
      }
    } catch {
      console.warn("Wi-Fi priority unavailable for firmware check");
    }
    return Response.json(
      {
        ...wifiFields,
        version: row.version,
        sha256: row.sha256,
        size: row.size,
        hmac,
      },
      {
        headers: {
          "Cache-Control": "no-store",
        },
      },
    );
  }),
});

http.route({
  path: "/v1/firmware.bin",
  method: "GET",
  handler: httpAction(async (ctx, request) => {
    const token = bearerToken(request);
    if (!token) return new Response("missing device token", { status: 401 });
    const tokenHash = await sha256Hex(token);
    const found = await ctx.runQuery(internal.deviceInternal.getByTokenHash, {
      tokenHash,
    });
    if (!found?.device) return new Response("unknown device", { status: 401 });

    const row = await ctx.runQuery(internal.firmware.getLatest, {});
    if (!row) return new Response("no firmware", { status: 404 });
    const blob = await ctx.storage.get(row.storageId);
    if (!blob) return new Response("missing blob", { status: 404 });
    return new Response(blob, {
      status: 200,
      headers: {
        "Content-Type": "application/octet-stream",
        "Content-Length": String(row.size),
        "Cache-Control": "no-store",
        "X-Firmware-Version": String(row.version),
        "X-Firmware-SHA256": row.sha256,
      },
    });
  }),
});

http.route({
  path: "/v1/firmware",
  method: "PUT",
  handler: httpAction(async (ctx, request) => {
    const expected = process.env.FIRMWARE_PUBLISH_SECRET ?? "";
    if (expected.length < 16) {
      return new Response("publish secret not configured", { status: 503 });
    }
    const token = bearerToken(request);
    if (token !== expected) {
      return new Response("unauthorized", { status: 401 });
    }

    const versionRaw = request.headers.get("X-Firmware-Version") ?? "";
    const version = Number(versionRaw);
    if (!Number.isInteger(version) || version < 1) {
      return new Response("need X-Firmware-Version integer", { status: 400 });
    }

    const buf = await request.arrayBuffer();
    if (buf.byteLength < 100 * 1024) {
      return new Response("firmware too small", { status: 400 });
    }
    if (buf.byteLength > MAX_FIRMWARE_BYTES) {
      return new Response("firmware too large", { status: 413 });
    }

    const sha256 = await sha256BytesHex(buf);
    const storageId = await ctx.storage.store(
      new Blob([new Uint8Array(buf)], { type: "application/octet-stream" }),
    );
    await ctx.runMutation(internal.firmware.publish, {
      version,
      sha256,
      size: buf.byteLength,
      storageId,
    });
    return Response.json({ version, sha256, size: buf.byteLength });
  }),
});

export default http;
