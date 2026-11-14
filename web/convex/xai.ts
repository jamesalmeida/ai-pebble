"use node";

import { internalAction, type ActionCtx } from "./_generated/server";
import { internal } from "./_generated/api";
import type { Id } from "./_generated/dataModel";
import { v } from "convex/values";
import WebSocket from "ws";
import {
  ASSISTANT_NAME_CHAT_TOOLS,
  ASSISTANT_NAME_VOICE_TOOLS,
  INAPPROPRIATE_ASSISTANT_NAME_REASON,
  assistantNameCritical,
  assistantNameToolInstructions,
  assistantNameToolResultMessage,
  inferAssistantNameIntent,
  isAssistantNameTool,
  stripLeadingNameIntro,
} from "./assistantName";
import {
  CHILD_NAME_CHAT_TOOLS,
  CHILD_NAME_VOICE_TOOLS,
  childNameToolInstructions,
  inferChildNameIntent,
  isChildNameTool,
  toolResultMessage,
} from "./childName";
import {
  FLAG_CHAT_TOOLS,
  FLAG_VOICE_TOOLS,
  FlagHit,
  UNPAUSE_ASK,
  flagToolInstructions,
  flagToolPayload,
  isFlagTool,
  parseFlagToolArgs,
  resolveTurnFlag,
  withUnpauseAsk,
} from "./flag";
import {
  FORGET_CHAT_TOOLS,
  FORGET_VOICE_TOOLS,
  REMEMBER_CHAT_TOOLS,
  REMEMBER_VOICE_TOOLS,
  forgetToolResultMessage,
  isForgetTool,
  isRememberTool,
  parseForgetTopicArg,
  parseRememberToolArgs,
  rememberToolInstructions,
  rememberToolResultMessage,
  inferForgetIntent,
} from "./memory";
import {
  STREAM_PCM_SOFT_CAP_BYTES,
  allocUtterSeq,
  clampFullWavPcm,
  clipPcmToCap,
  pcmFromWavBytes,
  streamWriter,
  wavFromPcmBytes,
} from "./utterStream";
import {
  VOICE_CRITICAL_LENGTH,
  VOICE_CRITICAL_MATH,
  VOICE_STYLE_RULES,
  createSpokenMathDeltaGate,
  normalizeSpokenMath,
} from "./lib";
import { localClockInstruction } from "./quietHours";
import { PcmDownsampler, resamplePcm16 } from "./pcmResample";
import {
  resolveVoiceChoice,
  xaiVoiceFor,
  type VoiceChoice,
} from "./voiceCatalog";

const XAI = "https://api.x.ai/v1";
const SAMPLE_RATE = 16000;
const OPENAI_RATE = 24000;
/** Must cover a ~60 s streamed story plus session setup / tools. */
const VOICE_TIMEOUT_MS = 75_000;
const CHAT_MAX_TOKENS = 400;
const APPEND_CHUNK = 3200;

function apiKey(): string {
  const key = process.env.XAI_API_KEY;
  if (!key) throw new Error("XAI_API_KEY is not set on the Convex deployment");
  return key;
}

const historyValidator = v.array(
  v.object({
    role: v.union(v.literal("user"), v.literal("assistant")),
    text: v.string(),
  }),
);

function pcmFromWav(wav: ArrayBuffer): Buffer {
  const bytes = Buffer.from(wav);
  if (bytes.length >= 12 && bytes.toString("ascii", 0, 4) === "RIFF") {
    let offset = 12;
    while (offset + 8 <= bytes.length) {
      const id = bytes.toString("ascii", offset, offset + 4);
      const size = bytes.readUInt32LE(offset + 4);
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

function voiceInstructions(
  systemPrompt: string,
  history: Array<{ role: "user" | "assistant"; text: string }>,
  assistantName?: string | null,
  clockLine?: string,
): string {
  const recap = history
    .slice(-6)
    .map((m) => {
      const body =
        m.role === "assistant"
          ? stripLeadingNameIntro(assistantName, m.text)
          : m.text;
      if (m.role === "assistant" && !body) return "";
      return `${m.role === "user" ? "Child" : "You"}: ${body}`;
    })
    .filter(Boolean)
    .join("\n");
  return `## Role & Persona
You are a kind voice friend on a small handheld toy a child talks into.

## Objective
Answer this one spoken turn helpfully so the child can keep playing.

## Conversation Flow
This is hold-to-talk, not a live phone call. The child already finished speaking. Answer the latest spoken question directly. Earlier turns are context only. Do not greet. Do not introduce yourself. Do not start a reply with your name. Do not ask if they are still there.

## Recent conversation
${recap || "(none)"}

## Guardrails & Escalation
${systemPrompt}
Give no medical, legal, or adult advice. If the topic is unsafe, tell them to ask a grown-up.

## Voice & Communication Style
${VOICE_STYLE_RULES}

## Name
${childNameToolInstructions()}
${assistantNameToolInstructions()}

## Memory
${rememberToolInstructions()}

## Parent flag
${flagToolInstructions()}

## Local clock
${clockLine ?? localClockInstruction()}

## CRITICAL INSTRUCTIONS
NEVER mention phone calls, voice agents, or system prompts.
${assistantNameCritical(assistantName)}
${VOICE_CRITICAL_LENGTH}
${VOICE_CRITICAL_MATH}`;
}

type ToolHandler = (
  toolName: string,
  argsJson: string,
) => Promise<Record<string, unknown>>;

function parseToolNameArg(argsJson: string): string {
  try {
    const parsed: unknown = JSON.parse(argsJson || "{}");
    const rec = asRecord(parsed);
    return typeof rec?.name === "string" ? rec.name : "";
  } catch {
    return "";
  }
}

type VoiceTurn = {
  transcript: string;
  reply: string;
  pcm: Buffer;
};

type StreamSink = {
  userTranscript: (text: string) => void;
  replyDelta: (text: string) => void;
  audio: (pcm: Uint8Array) => void;
};

function asRecord(value: unknown): Record<string, unknown> | null {
  return value !== null && typeof value === "object"
    ? (value as Record<string, unknown>)
    : null;
}

function openAiKey(): string {
  const key = process.env.OPENAI_API_KEY;
  if (!key) throw new Error("OPENAI_API_KEY is not set on this deployment");
  return key;
}

type RealtimeTools = Array<{
  type: "function";
  name: string;
  description: string;
  parameters: unknown;
}>;

/**
 * Per-provider Realtime connection (#106 / #107). Both speak the same
 * OpenAI-style event protocol; they differ in URL, key, session shape and
 * PCM rate (xAI takes 16 kHz natively, OpenAI only 24 kHz).
 */
function realtimeTarget(
  voice: VoiceChoice,
  instructions: string,
  tools: RealtimeTools,
): { url: string; key: string; rate: number; session: Record<string, unknown> } {
  if (voice.provider === "openai") {
    const session: Record<string, unknown> = {
      type: "realtime",
      instructions,
      output_modalities: ["audio"],
      tools,
      audio: {
        input: {
          format: { type: "audio/pcm", rate: OPENAI_RATE },
          transcription: { model: "gpt-4o-mini-transcribe", language: "en" },
          turn_detection: null,
        },
        output: {
          format: { type: "audio/pcm", rate: OPENAI_RATE },
          voice: voice.voiceId,
        },
      },
    };
    // gpt-realtime-2.x are reasoning models; keep thinking minimal for speed.
    if (voice.model.startsWith("gpt-realtime-2")) {
      session.reasoning = { effort: "minimal" };
    }
    return {
      url: `wss://api.openai.com/v1/realtime?model=${encodeURIComponent(voice.model)}`,
      key: openAiKey(),
      rate: OPENAI_RATE,
      session,
    };
  }
  return {
    url: `wss://api.x.ai/v1/realtime?model=${encodeURIComponent(voice.model)}&reasoning.effort=none`,
    key: apiKey(),
    rate: SAMPLE_RATE,
    session: {
      voice: voice.voiceId || "eve",
      instructions,
      reasoning: { effort: "none" },
      turn_detection: null,
      tools,
      audio: {
        input: {
          format: { type: "audio/pcm", rate: SAMPLE_RATE },
          transcription: {
            language_hint: "en",
            model: "grok-transcribe",
          },
        },
        output: {
          format: { type: "audio/pcm", rate: SAMPLE_RATE },
        },
      },
    },
  };
}

async function speechToSpeech(args: {
  pcm: Buffer;
  instructions: string;
  voice: VoiceChoice;
  onFunctionCall?: ToolHandler;
  stream?: StreamSink;
}): Promise<VoiceTurn> {
  const target = realtimeTarget(args.voice, args.instructions, [
    ...CHILD_NAME_VOICE_TOOLS,
    ...ASSISTANT_NAME_VOICE_TOOLS,
    ...REMEMBER_VOICE_TOOLS,
    ...FORGET_VOICE_TOOLS,
    ...FLAG_VOICE_TOOLS,
  ] as RealtimeTools);
  const inputPcm =
    target.rate === SAMPLE_RATE
      ? args.pcm
      : Buffer.from(resamplePcm16(new Uint8Array(args.pcm), SAMPLE_RATE, target.rate));
  // Provider PCM → puck 16 kHz, stateful across deltas.
  const downsampler =
    target.rate === SAMPLE_RATE ? null : new PcmDownsampler(target.rate, SAMPLE_RATE);
  const appendChunk = Math.round((APPEND_CHUNK * target.rate) / SAMPLE_RATE / 2) * 2;
  const started = Date.now();

  return await new Promise((resolve, reject) => {
    const ws = new WebSocket(target.url, {
      headers: { Authorization: `Bearer ${target.key}` },
    });

    const audioChunks: Buffer[] = [];
    let streamedPcm = 0;
    let transcript = "";
    let reply = "";
    let settled = false;
    let startedTurn = false;
    let awaitingResponse = false;
    let toolsInFlight = false;
    let expectSpokenAfterTools = false;
    const mathGate = createSpokenMathDeltaGate();
    const pendingCalls: Array<{
      callId: string;
      name: string;
      arguments: string;
    }> = [];
    const eventTypes: string[] = [];
    // #103 stage marks (ms since `started`) for the S2S log line.
    const marks: Record<string, number> = {};
    const mark = (name: string) => {
      if (marks[name] === undefined) marks[name] = Date.now() - started;
    };
    let responseRequested = false;

    const timer = setTimeout(() => {
      fail(new Error("voice session timed out"));
    }, VOICE_TIMEOUT_MS);

    const fail = (err: Error) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      ws.terminate();
      console.log(
        JSON.stringify({
          s2sFailMs: Date.now() - started,
          provider: args.voice.provider,
          model: args.voice.model,
          marks,
          err: err.message,
        }),
      );
      reject(err);
    };

    const succeed = () => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      ws.close();
      console.log(
        JSON.stringify({
          s2sMs: Date.now() - started,
          provider: args.voice.provider,
          model: args.voice.model,
          marks,
          transcriptLen: transcript.length,
          replyLen: reply.length,
          audioBytes: audioChunks.reduce((n, c) => n + c.length, 0),
          events: eventTypes,
        }),
      );
      const flushed = mathGate.finish(reply);
      if (flushed.emit) args.stream?.replyDelta(flushed.emit);
      resolve({
        transcript: transcript.trim(),
        reply: flushed.reply.trim(),
        pcm: Buffer.concat(audioChunks),
      });
    };

    const takePcm = (raw: Buffer) => {
      const pcm = downsampler ? downsampler.push(new Uint8Array(raw)) : raw;
      if (pcm.length === 0) return;
      const slice = clipPcmToCap(
        new Uint8Array(pcm),
        streamedPcm,
        STREAM_PCM_SOFT_CAP_BYTES,
      );
      if (slice.length === 0) {
        if (streamedPcm >= STREAM_PCM_SOFT_CAP_BYTES) succeed();
        return;
      }
      audioChunks.push(Buffer.from(slice));
      streamedPcm += slice.length;
      mark("firstAudio");
      if (!toolsInFlight) args.stream?.audio(slice);
      if (streamedPcm >= STREAM_PCM_SOFT_CAP_BYTES) succeed();
    };

    const send = (obj: unknown) => {
      ws.send(JSON.stringify(obj));
    };

    const startTurn = () => {
      if (startedTurn) return;
      startedTurn = true;
      for (let i = 0; i < inputPcm.length; i += appendChunk) {
        send({
          type: "input_audio_buffer.append",
          audio: inputPcm.subarray(i, i + appendChunk).toString("base64"),
        });
      }
      send({ type: "input_audio_buffer.commit" });
      // #103: the socket processes events in order, so ask for the response
      // now instead of waiting a round trip for `committed`.
      send({ type: "response.create" });
      responseRequested = true;
      mark("turnSent");
    };

    ws.on("open", () => {
      mark("wsOpen");
      send({ type: "session.update", session: target.session });
      // #103: queue the audio right behind session.update (no wait for
      // `session.updated`; saves a round trip before the model starts).
      startTurn();
    });

    ws.on("message", (data, isBinary) => {
      if (isBinary) {
        takePcm(Buffer.from(data as Buffer));
        return;
      }
      let event: Record<string, unknown>;
      try {
        event = JSON.parse(data.toString()) as Record<string, unknown>;
      } catch {
        return;
      }
      const type = typeof event.type === "string" ? event.type : "";
      if (type && type !== "response.output_audio.delta" && type !== "ping") {
        eventTypes.push(type);
      }
      switch (type) {
        case "ping":
          break;
        case "session.updated":
          mark("sessionUpdated");
          startTurn();
          break;
        case "input_audio_buffer.committed":
          mark("committed");
          if (!responseRequested) {
            responseRequested = true;
            send({ type: "response.create" });
          }
          break;
        case "conversation.item.input_audio_transcription.completed":
        case "conversation.item.input_audio_transcription.updated": {
          const text =
            typeof event.transcript === "string" ? event.transcript : "";
          if (text) {
            transcript = text;
            args.stream?.userTranscript(text);
          }
          break;
        }
        case "response.output_audio.delta":
        case "response.audio.delta": {
          if (typeof event.delta === "string" && event.delta) {
            // AUDIO first — never wait on REPLY_DELTA. Soft-cap ~60 s.
            takePcm(Buffer.from(event.delta, "base64"));
          }
          break;
        }
        case "response.output_audio_transcript.delta":
        case "response.audio_transcript.delta": {
          if (typeof event.delta === "string") {
            reply += event.delta;
            if (!toolsInFlight) {
              const extra = mathGate.push(event.delta);
              if (extra) args.stream?.replyDelta(extra);
            }
          }
          break;
        }
        case "response.output_audio_transcript.done":
        case "response.audio_transcript.done": {
          if (typeof event.transcript === "string" && event.transcript) {
            const flushed = mathGate.finish(event.transcript);
            reply = flushed.reply;
            if (!toolsInFlight && flushed.emit) {
              args.stream?.replyDelta(flushed.emit);
            }
          }
          break;
        }
        case "response.function_call_arguments.done": {
          const callId =
            typeof event.call_id === "string" ? event.call_id : "";
          const name = typeof event.name === "string" ? event.name : "";
          const argumentsJson =
            typeof event.arguments === "string" ? event.arguments : "{}";
          if (callId && name) {
            pendingCalls.push({ callId, name, arguments: argumentsJson });
          }
          break;
        }
        case "response.output_item.done": {
          const item = asRecord(event.item);
          if (item?.type === "function_call") {
            const callId =
              typeof item.call_id === "string" ? item.call_id : "";
            const name = typeof item.name === "string" ? item.name : "";
            const argumentsJson =
              typeof item.arguments === "string" ? item.arguments : "{}";
            if (
              callId &&
              name &&
              !pendingCalls.some((c) => c.callId === callId)
            ) {
              pendingCalls.push({ callId, name, arguments: argumentsJson });
            }
          }
          break;
        }
        case "response.created":
          mark("responseCreated");
          awaitingResponse = true;
          break;
        case "response.done":
          if (toolsInFlight) break;
          if (pendingCalls.length > 0 && args.onFunctionCall) {
            const calls = pendingCalls.splice(0, pendingCalls.length);
            toolsInFlight = true;
            expectSpokenAfterTools = true;
            audioChunks.length = 0;
            streamedPcm = 0;
            reply = "";
            mathGate.reset();
            // Pause AUDIO until the post-tool spoken response (same as today).
            void (async () => {
              try {
                for (const call of calls) {
                  const result = await args.onFunctionCall!(
                    call.name,
                    call.arguments,
                  );
                  send({
                    type: "conversation.item.create",
                    item: {
                      type: "function_call_output",
                      call_id: call.callId,
                      output: JSON.stringify(result),
                    },
                  });
                }
                awaitingResponse = true;
                send({ type: "response.create" });
              } catch (err) {
                fail(
                  err instanceof Error
                    ? err
                    : new Error("voice tool failed"),
                );
              } finally {
                toolsInFlight = false;
              }
            })();
            break;
          }
          if (
            awaitingResponse &&
            (audioChunks.length > 0 ||
              reply.trim() ||
              (!expectSpokenAfterTools && transcript.trim()))
          ) {
            succeed();
          }
          break;
        case "error": {
          const err = asRecord(event.error);
          const message =
            (typeof err?.message === "string" && err.message) ||
            (typeof event.message === "string" && event.message) ||
            JSON.stringify(event);
          fail(new Error(`voice error: ${message}`));
          break;
        }
        default:
          break;
      }
    });

    ws.on("error", (err) => fail(err));
    ws.on("close", (code, reason) => {
      if (!settled) {
        fail(new Error(`voice ws closed ${code} ${reason.toString()}`));
      }
    });
  });
}

async function ttsWav(text: string, voiceId: string): Promise<ArrayBuffer> {
  const res = await fetch(`${XAI}/tts`, {
    method: "POST",
    headers: {
      Authorization: `Bearer ${apiKey()}`,
      "Content-Type": "application/json",
    },
    body: JSON.stringify({
      text,
      // xAI TTS even when the live engine is OpenAI (fallback / replay).
      voice_id: xaiVoiceFor(voiceId),
      language: "en",
      output_format: { codec: "wav", sample_rate: SAMPLE_RATE },
    }),
  });
  if (!res.ok) {
    throw new Error(`TTS failed ${res.status}: ${await res.text()}`);
  }
  return await res.arrayBuffer();
}

const nameNoteReturn = v.union(v.string(), v.null());
const flagReturn = v.union(
  v.object({
    reason: v.string(),
    severity: v.union(v.literal("low"), v.literal("medium"), v.literal("high")),
  }),
  v.null(),
);

type ChildNameSpeechResult = {
  ok: boolean;
  childName: string;
  note: string | null;
  reason: string | null;
};

type AssistantNameSpeechResult = {
  ok: boolean;
  assistantName: string;
  note: string | null;
  reason: string | null;
  flag: boolean;
};

type RememberSpeechResult = {
  ok: boolean;
  text: string;
  reason: string | null;
  already: boolean;
  flag: boolean;
  flagReason: string | null;
  flagSeverity: FlagHit["severity"] | null;
  note: string | null;
};

type ForgetSpeechResult = {
  ok: boolean;
  text: string;
  reason: string | null;
  note: string | null;
};

type SpeechToolState = {
  nameNote: string | null;
  flag: FlagHit | null;
  childHandled: boolean;
  assistantHandled: boolean;
  forgetHandled: boolean;
};

function rememberToolPayload(
  result: RememberSpeechResult,
): Record<string, unknown> {
  return {
    ok: result.ok,
    text: result.text,
    reason: result.reason,
    already: result.already,
    message: rememberToolResultMessage(result),
  };
}

function forgetToolPayload(result: ForgetSpeechResult): Record<string, unknown> {
  return {
    ok: result.ok,
    text: result.text,
    reason: result.reason,
    message: forgetToolResultMessage(result),
  };
}

function nameToolAction(
  toolName: string,
  argsJson: string,
): { action: "set" | "clear"; name: string | null } {
  const rawName = parseToolNameArg(argsJson);
  if (toolName === "clear_child_name" || !rawName.trim()) {
    return { action: "clear", name: null };
  }
  return { action: "set", name: rawName };
}

function nameToolPayload(result: ChildNameSpeechResult): Record<string, unknown> {
  return {
    ok: result.ok,
    childName: result.childName,
    reason: result.reason,
    message: toolResultMessage(result),
  };
}

function assistantNameToolPayload(
  result: AssistantNameSpeechResult,
): Record<string, unknown> {
  return {
    ok: result.ok,
    assistantName: result.assistantName,
    reason: result.reason,
    message: assistantNameToolResultMessage(result),
  };
}

function rememberNote(state: SpeechToolState, note: string | null) {
  if (!note) return;
  state.nameNote = state.nameNote ? `${state.nameNote} ${note}` : note;
}

async function handleSpeechTool(
  ctx: ActionCtx,
  args: { deviceId: Id<"devices">; autoPauseOnFlag: boolean },
  state: SpeechToolState,
  toolName: string,
  argsJson: string,
): Promise<Record<string, unknown>> {
  if (isFlagTool(toolName)) {
    state.flag = parseFlagToolArgs(argsJson);
    return flagToolPayload(args.autoPauseOnFlag);
  }
  if (isRememberTool(toolName)) {
    const result: RememberSpeechResult = await ctx.runMutation(
      internal.deviceInternal.applyRememberFromSpeech,
      {
        deviceId: args.deviceId,
        fact: parseRememberToolArgs(argsJson),
      },
    );
    rememberNote(state, result.note);
    if (result.flag && result.flagReason) {
      state.flag = {
        reason: result.flagReason,
        severity: result.flagSeverity ?? "medium",
      };
    }
    return rememberToolPayload(result);
  }
  if (isForgetTool(toolName)) {
    state.forgetHandled = true;
    const result: ForgetSpeechResult = await ctx.runMutation(
      internal.deviceInternal.applyForgetFromSpeech,
      {
        deviceId: args.deviceId,
        topic: parseForgetTopicArg(argsJson),
      },
    );
    rememberNote(state, result.note);
    return forgetToolPayload(result);
  }
  if (isAssistantNameTool(toolName)) {
    state.assistantHandled = true;
    const result: AssistantNameSpeechResult = await ctx.runMutation(
      internal.deviceInternal.applyAssistantNameFromSpeech,
      {
        deviceId: args.deviceId,
        name: parseToolNameArg(argsJson),
      },
    );
    rememberNote(state, result.note);
    if (result.flag) {
      state.flag = {
        reason: INAPPROPRIATE_ASSISTANT_NAME_REASON,
        severity: "medium",
      };
    }
    return assistantNameToolPayload(result);
  }
  if (isChildNameTool(toolName)) {
    state.childHandled = true;
    const call = nameToolAction(toolName, argsJson);
    const result: ChildNameSpeechResult = await ctx.runMutation(
      internal.deviceInternal.applyChildNameFromSpeech,
      {
        deviceId: args.deviceId,
        action: call.action,
        name: call.name,
      },
    );
    rememberNote(state, result.note);
    return nameToolPayload(result);
  }
  return { ok: false, message: "Unknown tool." };
}

async function applyInferredNames(
  ctx: ActionCtx,
  deviceId: Id<"devices">,
  transcript: string,
  state: SpeechToolState,
): Promise<void> {
  const childIntent = !state.childHandled
    ? inferChildNameIntent(transcript)
    : null;
  if (childIntent) {
    const result: ChildNameSpeechResult = await ctx.runMutation(
      internal.deviceInternal.applyChildNameFromSpeech,
      {
        deviceId,
        action: childIntent.action,
        name: childIntent.action === "set" ? childIntent.name : null,
      },
    );
    rememberNote(state, result.note);
  }
  const assistantIntent = !state.assistantHandled
    ? inferAssistantNameIntent(transcript)
    : null;
  if (assistantIntent) {
    const result: AssistantNameSpeechResult = await ctx.runMutation(
      internal.deviceInternal.applyAssistantNameFromSpeech,
      {
        deviceId,
        name: assistantIntent.name,
      },
    );
    rememberNote(state, result.note);
    if (result.flag) {
      state.flag = {
        reason: INAPPROPRIATE_ASSISTANT_NAME_REASON,
        severity: "medium",
      };
    }
  }
  if (!state.forgetHandled) {
    const forgetIntent = inferForgetIntent(transcript);
    if (forgetIntent && (forgetIntent.kind === "last" || forgetIntent.kind === "topic")) {
      const result: ForgetSpeechResult = await ctx.runMutation(
        internal.deviceInternal.applyForgetFromSpeech,
        {
          deviceId,
          topic: forgetIntent.kind === "topic" ? forgetIntent.topic : "",
        },
      );
      rememberNote(state, result.note);
      state.forgetHandled = true;
    }
  }
}

/** One-shot S2S helper (laptop / tests). HTTP /v1/utter uses voiceTurnStream only. */
export const voiceTurn = internalAction({
  args: {
    wav: v.bytes(),
    systemPrompt: v.string(),
    history: historyValidator,
    voiceId: v.string(),
    deviceId: v.id("devices"),
    autoPauseOnFlag: v.boolean(),
    assistantName: v.optional(v.string()),
    clockLine: v.optional(v.string()),
    voiceProvider: v.optional(v.string()),
    voiceModel: v.optional(v.string()),
  },
  returns: v.object({
    transcript: v.string(),
    reply: v.string(),
    audio: v.bytes(),
    nameNote: nameNoteReturn,
    flag: flagReturn,
  }),
  handler: async (
    ctx,
    args,
  ): Promise<{
    transcript: string;
    reply: string;
    audio: ArrayBuffer;
    nameNote: string | null;
    flag: FlagHit | null;
  }> => {
    const pcm = pcmFromWav(args.wav);
    if (pcm.length < 100) {
      throw new Error("empty pcm");
    }
    const state: SpeechToolState = {
      nameNote: null,
      flag: null,
      childHandled: false,
      assistantHandled: false,
      forgetHandled: false,
    };
    const turn = await speechToSpeech({
      pcm,
      instructions: voiceInstructions(
        args.systemPrompt,
        args.history,
        args.assistantName,
        args.clockLine,
      ),
      voice: resolveVoiceChoice({
        provider: args.voiceProvider,
        model: args.voiceModel,
        voiceId: args.voiceId,
      }),
      onFunctionCall: (toolName, argsJson) =>
        handleSpeechTool(ctx, args, state, toolName, argsJson),
    });
    const transcript = turn.transcript || "I didn't catch that.";
    await applyInferredNames(ctx, args.deviceId, transcript, state);
    const reply = turn.reply || "Hmm, I am not sure. Ask me again?";
    const rawPcm =
      turn.pcm.length >= 100
        ? new Uint8Array(turn.pcm)
        : pcmFromWavBytes(await ttsWav(reply, args.voiceId));
    // v.bytes() cannot exceed ~1 MB — clamp instead of 502.
    const audio = wavFromPcmBytes(clampFullWavPcm(rawPcm));
    return {
      transcript,
      reply,
      audio,
      nameNote: state.nameNote,
      flag: state.flag,
    };
  },
});

async function transcribeWav(wav: ArrayBuffer): Promise<string> {
  const form = new FormData();
  form.set("language", "en");
  form.set(
    "file",
    new Blob([wav], { type: "audio/wav" }),
    "utterance.wav",
  );
  const res = await fetch(`${XAI}/stt`, {
    method: "POST",
    headers: { Authorization: `Bearer ${apiKey()}` },
    body: form,
  });
  if (!res.ok) {
    throw new Error(`STT failed ${res.status}: ${await res.text()}`);
  }
  const json = (await res.json()) as { text?: string };
  return (json.text ?? "").trim();
}

export const transcribe = internalAction({
  args: { wav: v.bytes() },
  returns: v.string(),
  handler: async (_ctx, args) => {
    return await transcribeWav(args.wav);
  },
});

type ChatMessage = {
  role: string;
  content?: string | null;
  tool_calls?: Array<{
    id: string;
    type?: string;
    function: { name: string; arguments: string };
  }>;
  tool_call_id?: string;
};

async function runChat(
  ctx: ActionCtx,
  args: {
    systemPrompt: string;
    history: Array<{ role: "user" | "assistant"; text: string }>;
    userText: string;
    deviceId: Id<"devices">;
    autoPauseOnFlag: boolean;
    assistantName?: string | null;
    clockLine?: string;
  },
): Promise<{ reply: string; nameNote: string | null; flag: FlagHit | null }> {
    const clock = args.clockLine ?? localClockInstruction();
    const messages: ChatMessage[] = [
      {
        role: "system",
        content: `${args.systemPrompt}\n${clock}\n${assistantNameCritical(args.assistantName)}\n${VOICE_CRITICAL_MATH}\n${childNameToolInstructions()}\n${assistantNameToolInstructions()}\n${rememberToolInstructions()}\n${flagToolInstructions()}`,
      },
      ...args.history.slice(-6).map((m) => ({
        role: m.role,
        content:
          m.role === "assistant"
            ? stripLeadingNameIntro(args.assistantName, m.text) || "."
            : m.text,
      })),
      { role: "user", content: args.userText },
    ];
    const state: SpeechToolState = {
      nameNote: null,
      flag: null,
      childHandled: false,
      assistantHandled: false,
      forgetHandled: false,
    };

    for (let step = 0; step < 3; step++) {
      const res = await fetch(`${XAI}/chat/completions`, {
        method: "POST",
        headers: {
          Authorization: `Bearer ${apiKey()}`,
          "Content-Type": "application/json",
        },
        body: JSON.stringify({
          model: "grok-4-fast-non-reasoning",
          messages,
          tools: [
            ...CHILD_NAME_CHAT_TOOLS,
            ...ASSISTANT_NAME_CHAT_TOOLS,
            ...REMEMBER_CHAT_TOOLS,
            ...FORGET_CHAT_TOOLS,
            ...FLAG_CHAT_TOOLS,
          ],
          tool_choice: "auto",
          max_tokens: CHAT_MAX_TOKENS,
          temperature: 0.7,
        }),
      });
      if (!res.ok) {
        throw new Error(`Chat failed ${res.status}: ${await res.text()}`);
      }
      const json = (await res.json()) as {
        choices?: Array<{ message?: ChatMessage }>;
      };
      const message = json.choices?.[0]?.message;
      const toolCalls = message?.tool_calls ?? [];
      if (toolCalls.length > 0) {
        messages.push({
          role: "assistant",
          content: message?.content ?? "",
          tool_calls: toolCalls,
        });
        for (const call of toolCalls) {
          const result = await handleSpeechTool(
            ctx,
            args,
            state,
            call.function.name,
            call.function.arguments,
          );
          messages.push({
            role: "tool",
            tool_call_id: call.id,
            content: JSON.stringify(result),
          });
        }
        continue;
      }
      const text = normalizeSpokenMath((message?.content ?? "").trim());
      await applyInferredNames(ctx, args.deviceId, args.userText, state);
      return {
        reply: text || "Hmm, I am not sure. Ask me again?",
        nameNote: state.nameNote,
        flag: state.flag,
      };
    }

    await applyInferredNames(ctx, args.deviceId, args.userText, state);
    return {
      reply: "Hmm, I am not sure. Ask me again?",
      nameNote: state.nameNote,
      flag: state.flag,
    };
}

export const chat = internalAction({
  args: {
    systemPrompt: v.string(),
    history: historyValidator,
    userText: v.string(),
    deviceId: v.id("devices"),
    autoPauseOnFlag: v.boolean(),
    assistantName: v.optional(v.string()),
  },
  returns: v.object({
    reply: v.string(),
    nameNote: nameNoteReturn,
    flag: flagReturn,
  }),
  handler: async (ctx, args) => {
    return await runChat(ctx, args);
  },
});

export const speak = internalAction({
  args: { text: v.string(), voiceId: v.string() },
  returns: v.bytes(),
  handler: async (_ctx, args) => {
    const wav = await ttsWav(args.text, args.voiceId);
    return wavFromPcmBytes(clampFullWavPcm(pcmFromWavBytes(wav)));
  },
});

export const voiceTurnStream = internalAction({
  args: {
    requestId: v.string(),
    wav: v.bytes(),
    systemPrompt: v.string(),
    history: historyValidator,
    voiceId: v.string(),
    voiceProvider: v.optional(v.string()),
    voiceModel: v.optional(v.string()),
    deviceId: v.id("devices"),
    autoPauseOnFlag: v.boolean(),
    assistantName: v.optional(v.string()),
    wantNew: v.boolean(),
    mute: v.boolean(),
    clockLine: v.optional(v.string()),
    firmwareVersion: v.optional(v.number()),
    via: v.optional(v.literal("app")),
  },
  returns: v.object({
    transcript: v.string(),
    reply: v.string(),
    streamedAudio: v.boolean(),
    nameNote: nameNoteReturn,
    flag: flagReturn,
  }),
  handler: async (
    ctx,
    args,
  ): Promise<{
    transcript: string;
    reply: string;
    streamedAudio: boolean;
    nameNote: string | null;
    flag: FlagHit | null;
  }> => {
    const seqCounter = { next: 0 };
    const push = async (type: number, payload: ArrayBuffer) => {
      const seq = allocUtterSeq(seqCounter);
      await ctx.runMutation(internal.utterStreamStore.push, {
        requestId: args.requestId,
        seq,
        type,
        payload,
      });
    };
    const sink = streamWriter(push);
    let streamedAudio = false;
    const countingSink: StreamSink = {
      userTranscript: sink.userTranscript,
      replyDelta: sink.replyDelta,
      audio: (pcm) => {
        if (pcm.length > 0) streamedAudio = true;
        sink.audio(pcm);
      },
    };

    let userText = "";
    let reply = "";
    const state: SpeechToolState = {
      nameNote: null,
      flag: null,
      childHandled: false,
      assistantHandled: false,
      forgetHandled: false,
    };

    if (args.mute) {
      streamedAudio = false;
    } else {
      try {
        const pcm = pcmFromWav(args.wav);
        if (pcm.length < 100) throw new Error("empty pcm");
        const turn = await speechToSpeech({
          pcm,
          instructions: voiceInstructions(
            args.systemPrompt,
            args.history,
            args.assistantName,
            args.clockLine,
          ),
          voice: resolveVoiceChoice({
            provider: args.voiceProvider,
            model: args.voiceModel,
            voiceId: args.voiceId,
          }),
          stream: countingSink,
          onFunctionCall: (toolName, argsJson) =>
            handleSpeechTool(ctx, args, state, toolName, argsJson),
        });
        userText = turn.transcript || "I didn't catch that.";
        await applyInferredNames(ctx, args.deviceId, userText, state);
        reply =
          normalizeSpokenMath(turn.reply) ||
          "Hmm, I am not sure. Ask me again?";
        if (!streamedAudio && turn.pcm.length >= 100) {
          countingSink.audio(turn.pcm);
        }
      } catch (err) {
        console.error("s2s stream failed", err);
        if (streamedAudio) {
          const message =
            err instanceof Error ? err.message : "voice session failed";
          await sink.error(message);
          await ctx.runMutation(internal.utterStreamStore.finish, {
            requestId: args.requestId,
            status: "error",
            errorMessage: message,
          });
          return {
            transcript: userText,
            reply,
            streamedAudio: true,
            nameNote: state.nameNote,
            flag: state.flag,
          };
        }
      }
    }

    if (!streamedAudio) {
      try {
        userText = await transcribeWav(args.wav);
      } catch (err) {
        console.error(err);
        await sink.error("stt failed");
        await ctx.runMutation(internal.utterStreamStore.finish, {
          requestId: args.requestId,
          status: "error",
          errorMessage: "stt failed",
        });
        throw err instanceof Error ? err : new Error("stt failed");
      }
      if (!userText) userText = "I didn't catch that.";
      sink.userTranscript(userText);

      try {
        const chatResult = await runChat(ctx, {
          systemPrompt: args.systemPrompt,
          history: args.history,
          userText,
          deviceId: args.deviceId,
          autoPauseOnFlag: args.autoPauseOnFlag,
          assistantName: args.assistantName,
          clockLine: args.clockLine,
        });
        reply = chatResult.reply;
        state.nameNote = chatResult.nameNote;
        state.flag = chatResult.flag;
      } catch (err) {
        console.error(err);
        await sink.error("chat failed");
        await ctx.runMutation(internal.utterStreamStore.finish, {
          requestId: args.requestId,
          status: "error",
          errorMessage: "chat failed",
        });
        throw err instanceof Error ? err : new Error("chat failed");
      }
      sink.replyDelta(reply);

      if (!args.mute) {
        try {
          const wav = await ttsWav(reply, args.voiceId);
          countingSink.audio(pcmFromWavBytes(wav));
        } catch (err) {
          console.error(err);
          await sink.error("tts failed");
          await ctx.runMutation(internal.utterStreamStore.finish, {
            requestId: args.requestId,
            status: "error",
            errorMessage: "tts failed",
          });
          throw err instanceof Error ? err : new Error("tts failed");
        }
      }
    }

    if (userText && userText !== "I didn't catch that.") {
      sink.userTranscript(userText);
    }

    const flag = resolveTurnFlag(state.flag, userText, reply);
    if (flag) {
      const applied = await ctx.runMutation(
        internal.deviceInternal.applyFlagFromSpeech,
        {
          deviceId: args.deviceId,
          reason: flag.reason,
          severity: flag.severity,
        },
      );
      if (applied.paused) {
        const spoken = withUnpauseAsk(reply);
        if (spoken !== reply) {
          reply = spoken;
          if (!args.mute) {
            try {
              const extra = await ttsWav(UNPAUSE_ASK, args.voiceId);
              countingSink.audio(pcmFromWavBytes(extra));
            } catch (err) {
              console.error(
                "tts after auto-pause failed; keeping streamed audio",
                err,
              );
            }
          }
        }
      }
    }

    await ctx.runMutation(internal.deviceInternal.persistUtterTurn, {
      deviceId: args.deviceId,
      wantNew: args.wantNew,
      userText,
      reply,
      nameNote: state.nameNote,
      firmwareVersion: args.firmwareVersion,
      ...(args.via ? { via: args.via } : {}),
      ...(flag
        ? {
            flagged: true as const,
            flagReason: flag.reason,
            flagSeverity: flag.severity,
          }
        : {}),
    });
    // Title (#38) and flag email (#55) are scheduled from persistUtterTurn
    // after this History write — never before AUDIO / karaoke.

    await sink.end({ reply, transcript: userText });
    await ctx.runMutation(internal.utterStreamStore.finish, {
      requestId: args.requestId,
      status: "done",
    });
    return {
      transcript: userText,
      reply,
      streamedAudio,
      nameNote: state.nameNote,
      flag,
    };
  },
});

const TITLE_TIMEOUT_MS = 8_000;
const TITLE_MAX_TOKENS = 24;

async function suggestThreadTitle(
  userText: string,
  assistantText: string,
): Promise<string | null> {
  const ac = new AbortController();
  const timer = setTimeout(() => ac.abort(), TITLE_TIMEOUT_MS);
  try {
    const res = await fetch(`${XAI}/chat/completions`, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${apiKey()}`,
        "Content-Type": "application/json",
      },
      signal: ac.signal,
      body: JSON.stringify({
        model: "grok-4-fast-non-reasoning",
        messages: [
          {
            role: "system",
            content:
              "Write a 3 to 6 word History title for a parent of a young child. Return only those words. No quotes. No punctuation. Kid-safe and boring. No names, addresses, health, passwords, or secrets. Topic only.",
          },
          {
            role: "user",
            content: `Child: ${userText}\nFriend: ${assistantText}`,
          },
        ],
        max_tokens: TITLE_MAX_TOKENS,
        temperature: 0.2,
      }),
    });
    if (!res.ok) return null;
    const json = (await res.json()) as {
      choices?: Array<{ message?: { content?: string } }>;
    };
    const text = json.choices?.[0]?.message?.content?.trim();
    return text || null;
  } catch {
    return null;
  } finally {
    clearTimeout(timer);
  }
}

/** After History write only. Fail soft — leave threads.title unset. */
export const generateThreadTitle = internalAction({
  args: { threadId: v.id("threads") },
  returns: v.null(),
  handler: async (ctx, args) => {
    try {
      const seed = await ctx.runQuery(internal.deviceInternal.titleSeed, {
        threadId: args.threadId,
      });
      if (!seed || seed.titled) return null;
      const raw = await suggestThreadTitle(seed.userText, seed.assistantText);
      if (!raw) return null;
      await ctx.runMutation(internal.deviceInternal.setTitleIfEmpty, {
        threadId: args.threadId,
        title: raw,
      });
    } catch (err) {
      console.error("thread title failed", err);
    }
    return null;
  },
});
