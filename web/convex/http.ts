import { httpRouter } from "convex/server";
import { httpAction, type ActionCtx } from "./_generated/server";
import { internal } from "./_generated/api";
import type { Id } from "./_generated/dataModel";
import { auth } from "./auth";
import {
  firmwareHmacMessage,
  hmacSha256Hex,
  sha256BytesHex,
  sha256Hex,
} from "./lib";
import { childNameInstruction } from "./childName";
import { resolveTurnFlag, withUnpauseAsk } from "./flag";
import type { FlagHit } from "./flag";
import {
  FRAME,
  UTTER_STREAM_CONTENT_TYPE,
  encodeErrorFrame,
  encodeFrame,
  encodeMetaFrame,
  silentWav,
  wantsPebbleMute,
  wantsPebbleStream,
} from "./utterStream";

const http = httpRouter();
auth.addHttpRoutes(http);

const MAX_FIRMWARE_BYTES = 6_500_000;

function bearerToken(request: Request): string {
  const header = request.headers.get("Authorization") ?? "";
  return header.replace(/^Bearer\s+/i, "").trim();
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

    const tokenHash = await sha256Hex(token);
    const found = await ctx.runQuery(internal.deviceInternal.getByTokenHash, {
      tokenHash,
    });
    if (!found?.device || !found.settings) {
      return new Response("unknown device", { status: 401 });
    }
    if (found.settings.paused) {
      return new Response("device paused", { status: 423 });
    }

    const wav = await request.arrayBuffer();
    if (wav.byteLength < 100) {
      return new Response("empty audio", { status: 400 });
    }

    const threadHeader = (request.headers.get("X-Thread") ?? "continue")
      .trim()
      .toLowerCase();
    const wantNew = threadHeader === "new";
    const openId = wantNew
      ? null
      : await ctx.runQuery(internal.deviceInternal.openThreadId, {
          deviceId: found.device._id,
        });
    const history = openId
      ? await ctx.runQuery(internal.deviceInternal.recentInThread, {
          threadId: openId,
        })
      : [];
    const autoPauseOnFlag = found.settings.autoPauseOnFlag === true;
    const systemPrompt = `${found.settings.systemPrompt}\n${childNameInstruction(found.settings.childName)}`;
    const prior = history.map(
      (m: { role: "user" | "assistant"; text: string }) => ({
        role: m.role,
        text: m.text,
      }),
    );

    const stream = wantsPebbleStream(request.headers);
    const mute = wantsPebbleMute(request.headers);
    if (stream) {
      return await streamUtter(ctx, {
        wav,
        deviceId: found.device._id,
        wantNew,
        systemPrompt,
        history: prior,
        voiceId: found.settings.voiceId,
        autoPauseOnFlag,
        mute,
      });
    }

    let userText = "";
    let reply = "";
    let audio: ArrayBuffer | null = null;
    let nameNote: string | null = null;
    let toolFlag: FlagHit | null = null;

    if (!mute) {
      try {
        const turn = await ctx.runAction(internal.xai.voiceTurn, {
          wav,
          systemPrompt,
          history: prior,
          voiceId: found.settings.voiceId,
          deviceId: found.device._id,
          autoPauseOnFlag,
        });
        userText = turn.transcript;
        reply = turn.reply;
        audio = turn.audio;
        nameNote = turn.nameNote;
        toolFlag = turn.flag;
      } catch (err) {
        console.error("s2s failed, falling back to stt/chat/tts", err);
      }
    }

    if (!audio) {
      try {
        userText = await ctx.runAction(internal.xai.transcribe, { wav });
      } catch (err) {
        console.error(err);
        return new Response("stt failed", { status: 502 });
      }
      if (!userText) userText = "I didn't catch that.";

      try {
        const chat = await ctx.runAction(internal.xai.chat, {
          systemPrompt,
          history: prior,
          userText,
          deviceId: found.device._id,
          autoPauseOnFlag,
        });
        reply = chat.reply;
        nameNote = chat.nameNote;
        toolFlag = chat.flag;
      } catch (err) {
        console.error(err);
        return new Response("chat failed", { status: 502 });
      }

      if (mute) {
        audio = silentWav();
      } else {
        try {
          audio = await ctx.runAction(internal.xai.speak, {
            text: reply,
            voiceId: found.settings.voiceId,
          });
        } catch (err) {
          console.error(err);
          return new Response("tts failed", { status: 502 });
        }
      }
    }

    const flag = resolveTurnFlag(toolFlag, userText, reply);
    if (flag) {
      const applied = await ctx.runMutation(
        internal.deviceInternal.applyFlagFromSpeech,
        {
          deviceId: found.device._id,
          reason: flag.reason,
          severity: flag.severity,
        },
      );
      if (applied.paused) {
        const spoken = withUnpauseAsk(reply);
        if (spoken !== reply) {
          reply = spoken;
          if (!mute) {
            try {
              audio = await ctx.runAction(internal.xai.speak, {
                text: reply,
                voiceId: found.settings.voiceId,
              });
            } catch (err) {
              console.error(
                "tts after auto-pause failed; keeping prior audio",
                err,
              );
            }
          }
        }
      }
    }

    await ctx.runMutation(internal.deviceInternal.persistUtterTurn, {
      deviceId: found.device._id,
      wantNew,
      userText,
      reply,
      nameNote,
      ...(flag
        ? {
            flagged: true as const,
            flagReason: flag.reason,
            flagSeverity: flag.severity,
          }
        : {}),
    });

    return new Response(audio, {
      status: 200,
      headers: {
        "Content-Type": "audio/wav",
        "X-Transcript": encodeURIComponent(userText),
        "X-Reply": encodeURIComponent(reply),
      },
    });
  }),
});

const STREAM_POLL_MS = 20;
const STREAM_TIMEOUT_MS = 40_000;

async function streamUtter(
  ctx: ActionCtx,
  args: {
    wav: ArrayBuffer;
    deviceId: Id<"devices">;
    wantNew: boolean;
    systemPrompt: string;
    history: Array<{ role: "user" | "assistant"; text: string }>;
    voiceId: string;
    autoPauseOnFlag: boolean;
    mute: boolean;
  },
): Promise<Response> {
  const requestId = crypto.randomUUID();
  await ctx.runMutation(internal.utterStreamStore.open, { requestId });

  const actionPromise = ctx.runAction(internal.xai.voiceTurnStream, {
    requestId,
    wav: args.wav,
    systemPrompt: args.systemPrompt,
    history: args.history,
    voiceId: args.voiceId,
    deviceId: args.deviceId,
    autoPauseOnFlag: args.autoPauseOnFlag,
    wantNew: args.wantNew,
    mute: args.mute,
  });

  const { readable, writable } = new TransformStream<Uint8Array, Uint8Array>();
  const writer = writable.getWriter();

  void (async () => {
    let lastSeq = -1;
    const started = Date.now();
    try {
      await writer.write(encodeMetaFrame());
      let sawTerminal = false;
      while (!sawTerminal) {
        if (Date.now() - started > STREAM_TIMEOUT_MS) {
          await writer.write(encodeErrorFrame("stream timed out"));
          break;
        }
        const batch = await ctx.runQuery(internal.utterStreamStore.takeAfter, {
          requestId,
          afterSeq: lastSeq,
        });
        for (const frame of batch) {
          lastSeq = frame.seq;
          const payload = new Uint8Array(frame.payload);
          await writer.write(encodeFrame(frame.type, payload));
          if (frame.type === FRAME.END || frame.type === FRAME.ERROR) {
            sawTerminal = true;
          }
        }
        if (sawTerminal) break;
        const status = await ctx.runQuery(internal.utterStreamStore.getStatus, {
          requestId,
        });
        if (status?.status === "error" && batch.length === 0) {
          await writer.write(
            encodeErrorFrame(status.errorMessage || "stream failed"),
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
      try {
        await ctx.runMutation(internal.utterStreamStore.cleanup, { requestId });
      } catch (err) {
        console.error("utter stream cleanup failed", err);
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

http.route({
  path: "/v1/health",
  method: "GET",
  handler: httpAction(async () => new Response("ok")),
});

http.route({
  path: "/v1/firmware",
  method: "GET",
  handler: httpAction(async (ctx, request) => {
    const token = bearerToken(request);
    if (!token) return new Response("missing device token", { status: 401 });
    const tokenHash = await sha256Hex(token);
    const found = await ctx.runQuery(internal.deviceInternal.getByTokenHash, {
      tokenHash,
    });
    if (!found?.device) return new Response("unknown device", { status: 401 });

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
    return Response.json(
      {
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
