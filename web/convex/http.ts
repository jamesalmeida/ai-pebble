import { httpRouter } from "convex/server";
import { httpAction } from "./_generated/server";
import { internal } from "./_generated/api";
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

    let userText = "";
    let reply = "";
    let audio: ArrayBuffer | null = null;
    let nameNote: string | null = null;
    let toolFlag: FlagHit | null = null;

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
          try {
            audio = await ctx.runAction(internal.xai.speak, {
              text: reply,
              voiceId: found.settings.voiceId,
            });
          } catch (err) {
            console.error("tts after auto-pause failed; keeping prior audio", err);
          }
        }
      }
    }

    const threadId = await ctx.runMutation(
      internal.deviceInternal.resolveThread,
      {
        deviceId: found.device._id,
        wantNew,
      },
    );
    const flagFields = flag
      ? {
          flagged: true as const,
          flagReason: flag.reason,
          flagSeverity: flag.severity,
        }
      : {};
    await ctx.runMutation(internal.deviceInternal.appendMessage, {
      deviceId: found.device._id,
      threadId,
      role: "user",
      text: userText,
      ...flagFields,
    });
    if (nameNote) {
      await ctx.runMutation(internal.deviceInternal.appendMessage, {
        deviceId: found.device._id,
        threadId,
        role: "system",
        text: nameNote,
      });
    }
    await ctx.runMutation(internal.deviceInternal.appendMessage, {
      deviceId: found.device._id,
      threadId,
      role: "assistant",
      text: reply,
      ...flagFields,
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
