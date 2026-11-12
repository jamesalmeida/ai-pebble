import { v } from "convex/values";
import { internal } from "./_generated/api";
import type { Id } from "./_generated/dataModel";
import {
  internalMutation,
  internalQuery,
  type MutationCtx,
  type QueryCtx,
} from "./_generated/server";
import { validateSpokenAssistantName } from "./assistantName";
import { validateSpokenChildName } from "./childName";
import {
  classifyForgetTopic,
  pickForgetTarget,
  validateRememberFact,
} from "./memory";
import { normalizeSpokenMath } from "./lib";
import {
  isUsableTitleSource,
  sanitizeThreadTitle,
  threadHasTitle,
} from "./threadTitle";

export const getByTokenHash = internalQuery({
  args: { tokenHash: v.string() },
  handler: async (ctx, args) => {
    const device = await ctx.db
      .query("devices")
      .withIndex("by_tokenHash", (q) => q.eq("tokenHash", args.tokenHash))
      .unique();
    if (!device) return null;
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", device._id))
      .unique();
    return { device, settings };
  },
});

/**
 * The iOS app talks as one of the signed-in parent's pebbles. Same shape as
 * `getByTokenHash`; null when the id is malformed or the pebble is not theirs.
 */
export const getOwnedForApp = internalQuery({
  args: { deviceId: v.string(), userId: v.id("users") },
  handler: async (ctx, args) => {
    const deviceId = ctx.db.normalizeId("devices", args.deviceId);
    if (!deviceId) return null;
    const device = await ctx.db.get(deviceId);
    if (!device || device.ownerUserId !== args.userId) return null;
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", device._id))
      .unique();
    return { device, settings };
  },
});

const historyTurn = v.object({
  role: v.union(v.literal("user"), v.literal("assistant")),
  text: v.string(),
});

function utcDay(ms: number): string {
  return new Date(ms).toISOString().slice(0, 10);
}

async function openThreadIdFor(
  ctx: QueryCtx,
  deviceId: Id<"devices">,
): Promise<Id<"threads"> | null> {
  const latest = await ctx.db
    .query("threads")
    .withIndex("by_device", (q) => q.eq("deviceId", deviceId))
    .order("desc")
    .first();
  if (!latest) return null;
  const last = await ctx.db
    .query("messages")
    .withIndex("by_thread", (q) => q.eq("threadId", latest._id))
    .order("desc")
    .first();
  if (!last || utcDay(last.createdAt) !== utcDay(Date.now())) return null;
  return latest._id;
}

async function recentTurnsIn(ctx: QueryCtx, threadId: Id<"threads">) {
  const rows = await ctx.db
    .query("messages")
    .withIndex("by_thread", (q) => q.eq("threadId", threadId))
    .order("desc")
    .take(12);
  return rows
    .filter(
      (m): m is typeof m & { role: "user" | "assistant" } =>
        m.role === "user" || m.role === "assistant",
    )
    .slice(0, 6)
    .reverse()
    .map((m) => ({ role: m.role, text: m.text }));
}

/**
 * Everything `/v1/utter` needs after auth, in one round trip (#103):
 * recap of the open thread (unless `X-Thread: new`) plus memory facts.
 */
export const utterContext = internalQuery({
  args: { deviceId: v.id("devices"), wantNew: v.boolean() },
  returns: v.object({
    history: v.array(historyTurn),
    memoryFacts: v.array(v.string()),
  }),
  handler: async (ctx, args) => {
    const [openId, memoryRows] = await Promise.all([
      args.wantNew ? null : openThreadIdFor(ctx, args.deviceId),
      ctx.db
        .query("memories")
        .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
        .collect(),
    ]);
    const history = openId ? await recentTurnsIn(ctx, openId) : [];
    const memoryFacts = memoryRows
      .slice()
      .sort((a, b) => a.createdAt - b.createdAt)
      .map((row) => row.text);
    return { history, memoryFacts };
  },
});

export const resolveThread = internalMutation({
  args: {
    deviceId: v.id("devices"),
    wantNew: v.boolean(),
  },
  returns: v.id("threads"),
  handler: async (ctx, args) => {
    const latest = await ctx.db
      .query("threads")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .first();
    if (!args.wantNew && latest) {
      const last = await ctx.db
        .query("messages")
        .withIndex("by_thread", (q) => q.eq("threadId", latest._id))
        .order("desc")
        .first();
      if (last && utcDay(last.createdAt) === utcDay(Date.now())) {
        return latest._id;
      }
    }
    return await ctx.db.insert("threads", {
      deviceId: args.deviceId,
      startedAt: Date.now(),
    });
  },
});

const flagSeverity = v.union(
  v.literal("low"),
  v.literal("medium"),
  v.literal("high"),
);

async function applyFirmwareVersion(
  ctx: { db: MutationCtx["db"] },
  deviceId: Id<"devices">,
  version: number,
): Promise<void> {
  if (!Number.isInteger(version) || version < 1 || version > 999_999) return;
  const device = await ctx.db.get(deviceId);
  if (!device) return;
  if (device.firmwareVersion === version) return;
  await ctx.db.patch(deviceId, {
    firmwareVersion: version,
    firmwareSeenAt: Date.now(),
  });
}

export const recordFirmwareVersion = internalMutation({
  args: {
    deviceId: v.id("devices"),
    version: v.number(),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    await applyFirmwareVersion(ctx, args.deviceId, args.version);
    return null;
  },
});

export const persistUtterTurn = internalMutation({
  args: {
    deviceId: v.id("devices"),
    wantNew: v.boolean(),
    userText: v.string(),
    reply: v.string(),
    nameNote: v.union(v.string(), v.null()),
    flagged: v.optional(v.boolean()),
    flagReason: v.optional(v.string()),
    flagSeverity: v.optional(flagSeverity),
    firmwareVersion: v.optional(v.number()),
    via: v.optional(v.literal("app")),
  },
  returns: v.id("threads"),
  handler: async (ctx, args) => {
    const latest = await ctx.db
      .query("threads")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .first();
    let threadId = latest?._id;
    if (!args.wantNew && latest) {
      const last = await ctx.db
        .query("messages")
        .withIndex("by_thread", (q) => q.eq("threadId", latest._id))
        .order("desc")
        .first();
      if (!last || utcDay(last.createdAt) !== utcDay(Date.now())) {
        threadId = undefined;
      }
    } else {
      threadId = undefined;
    }
    if (!threadId) {
      threadId = await ctx.db.insert("threads", {
        deviceId: args.deviceId,
        startedAt: Date.now(),
      });
    }
    const createdAt = Date.now();
    const viaField = args.via ? { via: args.via } : {};
    const flagFields = args.flagged
      ? {
          flagged: true as const,
          flagReason: args.flagReason,
          flagSeverity: args.flagSeverity,
          flaggedAt: createdAt,
        }
      : {};
    await ctx.db.insert("messages", {
      deviceId: args.deviceId,
      threadId,
      role: "user",
      text: args.userText,
      createdAt,
      ...viaField,
      ...flagFields,
    });
    if (args.nameNote) {
      await ctx.db.insert("messages", {
        deviceId: args.deviceId,
        threadId,
        role: "system",
        text: args.nameNote,
        createdAt,
      });
    }
    await ctx.db.insert("messages", {
      deviceId: args.deviceId,
      threadId,
      role: "assistant",
      text: normalizeSpokenMath(args.reply),
      createdAt,
      ...viaField,
      ...flagFields,
    });
    const thread = await ctx.db.get(threadId);
    // After History write only — never before AUDIO. Failures leave title unset.
    if (thread && !threadHasTitle(thread.title)) {
      await ctx.scheduler.runAfter(0, internal.xai.generateThreadTitle, {
        threadId,
      });
    }
    if (args.firmwareVersion !== undefined) {
      await applyFirmwareVersion(ctx, args.deviceId, args.firmwareVersion);
    }
    // #55: enqueue only. Resend runs in notifyNewFlag — never on META/AUDIO.
    if (args.flagged) {
      await ctx.scheduler.runAfter(0, internal.flagNotify.notifyNewFlag, {
        deviceId: args.deviceId,
        threadId,
        reason: args.flagReason ?? "ask a grown-up",
        severity: args.flagSeverity ?? "medium",
      });
    }
    return threadId;
  },
});

const titleSeedResult = v.union(
  v.object({ titled: v.literal(true) }),
  v.object({
    titled: v.literal(false),
    userText: v.string(),
    assistantText: v.string(),
  }),
  v.null(),
);

export const titleSeed = internalQuery({
  args: { threadId: v.id("threads") },
  returns: titleSeedResult,
  handler: async (ctx, args) => {
    const thread = await ctx.db.get(args.threadId);
    if (!thread) return null;
    if (threadHasTitle(thread.title)) {
      return { titled: true as const };
    }
    const rows = await ctx.db
      .query("messages")
      .withIndex("by_thread", (q) => q.eq("threadId", args.threadId))
      .order("asc")
      .take(20);
    let userText: string | undefined;
    let assistantText: string | undefined;
    for (const m of rows) {
      if (!userText && m.role === "user" && isUsableTitleSource(m.text)) {
        userText = m.text;
        continue;
      }
      if (
        userText &&
        !assistantText &&
        m.role === "assistant" &&
        isUsableTitleSource(m.text)
      ) {
        assistantText = m.text;
        break;
      }
    }
    if (!userText || !assistantText) return null;
    return {
      titled: false as const,
      userText: userText.slice(0, 400),
      assistantText: assistantText.slice(0, 400),
    };
  },
});

export const setTitleIfEmpty = internalMutation({
  args: {
    threadId: v.id("threads"),
    title: v.string(),
  },
  returns: v.boolean(),
  handler: async (ctx, args) => {
    const thread = await ctx.db.get(args.threadId);
    if (!thread) return false;
    if (threadHasTitle(thread.title)) return false;
    const title = sanitizeThreadTitle(args.title);
    if (!title) return false;
    await ctx.db.patch(args.threadId, { title });
    return true;
  },
});

export const appendMessage = internalMutation({
  args: {
    deviceId: v.id("devices"),
    threadId: v.id("threads"),
    role: v.union(
      v.literal("user"),
      v.literal("assistant"),
      v.literal("system"),
    ),
    text: v.string(),
    flagged: v.optional(v.boolean()),
    flagReason: v.optional(v.string()),
    flagSeverity: v.optional(flagSeverity),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    const createdAt = Date.now();
    await ctx.db.insert("messages", {
      deviceId: args.deviceId,
      threadId: args.threadId,
      role: args.role,
      text: args.text,
      createdAt,
      ...(args.flagged
        ? {
            flagged: true,
            flagReason: args.flagReason,
            flagSeverity: args.flagSeverity,
            flaggedAt: createdAt,
          }
        : {}),
    });
    return null;
  },
});

export const applyFlagFromSpeech = internalMutation({
  args: {
    deviceId: v.id("devices"),
    reason: v.string(),
    severity: flagSeverity,
  },
  returns: v.object({ paused: v.boolean() }),
  handler: async (ctx, args) => {
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!settings) return { paused: false };
    if (settings.autoPauseOnFlag !== true) return { paused: false };
    if (!settings.paused) {
      await ctx.db.patch(settings._id, { paused: true });
    }
    return { paused: true };
  },
});

const childNameSpeechResult = v.object({
  ok: v.boolean(),
  childName: v.string(),
  note: v.union(v.string(), v.null()),
  reason: v.union(v.string(), v.null()),
});

export const applyChildNameFromSpeech = internalMutation({
  args: {
    deviceId: v.id("devices"),
    action: v.union(v.literal("set"), v.literal("clear")),
    name: v.union(v.string(), v.null()),
  },
  returns: childNameSpeechResult,
  handler: async (ctx, args) => {
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!settings) {
      return {
        ok: false,
        childName: "",
        note: null,
        reason: "missing_settings",
      };
    }
    if (args.action === "clear") {
      await ctx.db.patch(settings._id, { childName: "" });
      return {
        ok: true,
        childName: "",
        note: "Kid asked not to be called by a name.",
        reason: null,
      };
    }
    const checked = validateSpokenChildName(args.name ?? "");
    if (!checked.ok) {
      return {
        ok: false,
        childName: settings.childName,
        note: null,
        reason: checked.reason,
      };
    }
    await ctx.db.patch(settings._id, { childName: checked.name });
    return {
      ok: true,
      childName: checked.name,
      note: `Kid asked to be called ${checked.name}.`,
      reason: null,
    };
  },
});

const assistantNameSpeechResult = v.object({
  ok: v.boolean(),
  assistantName: v.string(),
  note: v.union(v.string(), v.null()),
  reason: v.union(v.string(), v.null()),
  flag: v.boolean(),
});

export const applyAssistantNameFromSpeech = internalMutation({
  args: {
    deviceId: v.id("devices"),
    name: v.string(),
  },
  returns: assistantNameSpeechResult,
  handler: async (ctx, args) => {
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!settings) {
      return {
        ok: false,
        assistantName: "",
        note: null,
        reason: "missing_settings",
        flag: false,
      };
    }
    const current = settings.assistantName ?? "";
    const checked = validateSpokenAssistantName(args.name);
    if (!checked.ok) {
      return {
        ok: false,
        assistantName: current,
        note: null,
        reason: checked.reason,
        flag: checked.reason === "blocked",
      };
    }
    await ctx.db.patch(settings._id, { assistantName: checked.name });
    return {
      ok: true,
      assistantName: checked.name,
      note: `Kid named the voice friend ${checked.name}.`,
      reason: null,
      flag: false,
    };
  },
});

const rememberSpeechResult = v.object({
  ok: v.boolean(),
  text: v.string(),
  reason: v.union(v.string(), v.null()),
  already: v.boolean(),
  flag: v.boolean(),
  flagReason: v.union(v.string(), v.null()),
  flagSeverity: v.union(flagSeverity, v.null()),
  note: v.union(v.string(), v.null()),
});

export const applyRememberFromSpeech = internalMutation({
  args: {
    deviceId: v.id("devices"),
    fact: v.string(),
  },
  returns: rememberSpeechResult,
  handler: async (ctx, args) => {
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!settings) {
      return {
        ok: false,
        text: "",
        reason: "missing_settings",
        already: false,
        flag: false,
        flagReason: null,
        flagSeverity: null,
        note: null,
      };
    }
    const rows = await ctx.db
      .query("memories")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .collect();
    const existing = rows.map((row) => row.text);
    const checked = validateRememberFact(args.fact, {
      existing,
      childName: settings.childName,
      assistantName: settings.assistantName ?? "",
    });
    if (!checked.ok) {
      return {
        ok: false,
        text: "",
        reason: checked.reason,
        already: false,
        flag: checked.flag,
        flagReason: checked.flagReason,
        flagSeverity: checked.flagSeverity,
        note: null,
      };
    }
    if (!checked.already) {
      await ctx.db.insert("memories", {
        deviceId: args.deviceId,
        text: checked.text,
        source: "model",
        createdAt: Date.now(),
      });
    }
    return {
      ok: true,
      text: checked.text,
      reason: null,
      already: checked.already,
      flag: false,
      flagReason: null,
      flagSeverity: null,
      note: checked.already ? null : `Remembered: ${checked.text}`,
    };
  },
});

const forgetSpeechResult = v.object({
  ok: v.boolean(),
  text: v.string(),
  reason: v.union(v.string(), v.null()),
  note: v.union(v.string(), v.null()),
});

export const applyForgetFromSpeech = internalMutation({
  args: {
    deviceId: v.id("devices"),
    topic: v.string(),
  },
  returns: forgetSpeechResult,
  handler: async (ctx, args) => {
    const match = classifyForgetTopic(args.topic);
    if (match.kind === "all_refused") {
      return { ok: false, text: "", reason: "all_refused", note: null };
    }
    if (match.kind === "name") {
      return { ok: false, text: "", reason: "name", note: null };
    }
    const rows = await ctx.db
      .query("memories")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .collect();
    if (rows.length === 0) {
      return { ok: false, text: "", reason: "empty", note: null };
    }
    const target = pickForgetTarget(rows, match);
    if (!target) {
      return { ok: false, text: "", reason: "not_found", note: null };
    }
    await ctx.db.delete(target._id);
    return {
      ok: true,
      text: target.text,
      reason: null,
      note: `Forgot: ${target.text}`,
    };
  },
});
