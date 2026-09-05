import { httpRouter } from "convex/server";
import { httpAction } from "./_generated/server";
import { internal } from "./_generated/api";
import { auth } from "./auth";
import { sha256Hex } from "./lib";

const http = httpRouter();
auth.addHttpRoutes(http);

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

    const history = await ctx.runQuery(internal.deviceInternal.recentMessages, {
      deviceId: found.device._id,
    });
    const child = found.settings.childName.trim();
    const systemPrompt = child
      ? `${found.settings.systemPrompt}\nThe child's name is ${child}.`
      : found.settings.systemPrompt;
    const prior = history.map(
      (m: { role: "user" | "assistant"; text: string }) => ({
        role: m.role,
        text: m.text,
      }),
    );

    let userText = "";
    let reply = "";
    let audio: ArrayBuffer | null = null;

    try {
      const turn = await ctx.runAction(internal.xai.voiceTurn, {
        wav,
        systemPrompt,
        history: prior,
        voiceId: found.settings.voiceId,
      });
      userText = turn.transcript;
      reply = turn.reply;
      audio = turn.audio;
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
        reply = await ctx.runAction(internal.xai.chat, {
          systemPrompt,
          history: prior,
          userText,
        });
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

    await ctx.runMutation(internal.deviceInternal.appendMessage, {
      deviceId: found.device._id,
      role: "user",
      text: userText,
    });
    await ctx.runMutation(internal.deviceInternal.appendMessage, {
      deviceId: found.device._id,
      role: "assistant",
      text: reply,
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

export default http;
