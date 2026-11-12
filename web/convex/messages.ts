import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query, QueryCtx, MutationCtx } from "./_generated/server";
import { Doc, Id } from "./_generated/dataModel";
import { deleteFlagNotifiesForDevice } from "./flagNotify";
import {
  filterEarlierMessages,
  filterHistoryThreads,
} from "./historyFilter";

const flagSeverity = v.union(
  v.literal("low"),
  v.literal("medium"),
  v.literal("high"),
);

const historyMessage = v.object({
  _id: v.id("messages"),
  role: v.union(
    v.literal("user"),
    v.literal("assistant"),
    v.literal("system"),
  ),
  text: v.string(),
  createdAt: v.number(),
  flagged: v.optional(v.boolean()),
  flagReason: v.optional(v.string()),
  flagSeverity: v.optional(flagSeverity),
  flaggedAt: v.optional(v.number()),
  flagSeenAt: v.optional(v.number()),
  favorited: v.optional(v.boolean()),
  favoritedAt: v.optional(v.number()),
  via: v.optional(v.literal("app")),
});

const historyThread = v.object({
  _id: v.id("threads"),
  startedAt: v.number(),
  title: v.optional(v.string()),
  flagged: v.boolean(),
  messages: v.array(historyMessage),
});

const historyBundle = v.object({
  threads: v.array(historyThread),
  earlier: v.array(historyMessage),
  unreadFlagCount: v.number(),
});

const HISTORY_THREAD_TAKE = 40;
const HISTORY_THREAD_MSG_TAKE = 40;
const HISTORY_EARLIER_TAKE = 80;

function toHistoryMessage(m: Doc<"messages">) {
  return {
    _id: m._id,
    role: m.role,
    text: m.text,
    createdAt: m.createdAt,
    flagged: m.flagged,
    flagReason: m.flagReason,
    flagSeverity: m.flagSeverity,
    flaggedAt: m.flaggedAt,
    flagSeenAt: m.flagSeenAt,
    favorited: m.favorited,
    favoritedAt: m.favoritedAt,
    via: m.via,
  };
}

async function requireOwnedDevice(
  ctx: QueryCtx | MutationCtx,
  deviceId: Id<"devices">,
) {
  const userId = await getAuthUserId(ctx);
  if (!userId) return null;
  const device = await ctx.db.get(deviceId);
  if (!device || device.ownerUserId !== userId) return null;
  return device;
}

export const listForDevice = query({
  args: { deviceId: v.id("devices") },
  handler: async (ctx, args) => {
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return [];
    return await ctx.db
      .query("messages")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(100);
  },
});

export const unreadFlagCount = query({
  args: { deviceId: v.id("devices") },
  returns: v.number(),
  handler: async (ctx, args) => {
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return 0;
    const flagged = await ctx.db
      .query("messages")
      .withIndex("by_device_and_flagged", (q) =>
        q.eq("deviceId", args.deviceId).eq("flagged", true),
      )
      .take(100);
    return flagged.filter(
      (m) => m.role === "assistant" && m.flagSeenAt === undefined,
    ).length;
  },
});

type HistoryMessage = ReturnType<typeof toHistoryMessage>;
type HistoryThread = {
  _id: Id<"threads">;
  startedAt: number;
  title?: string;
  flagged: boolean;
  messages: HistoryMessage[];
};
type HistoryBundle = {
  threads: HistoryThread[];
  earlier: HistoryMessage[];
  unreadFlagCount: number;
};

const emptyHistory: HistoryBundle = {
  threads: [],
  earlier: [],
  unreadFlagCount: 0,
};

async function unreadFlagCountForDevice(
  ctx: QueryCtx,
  deviceId: Id<"devices">,
): Promise<number> {
  const flagged = await ctx.db
    .query("messages")
    .withIndex("by_device_and_flagged", (q) =>
      q.eq("deviceId", deviceId).eq("flagged", true),
    )
    .take(100);
  return flagged.filter(
    (m) => m.role === "assistant" && m.flagSeenAt === undefined,
  ).length;
}

async function loadHistoryScope(
  ctx: QueryCtx,
  deviceId: Id<"devices">,
): Promise<{ threads: HistoryThread[]; earlier: HistoryMessage[] }> {
  const threadRows = await ctx.db
    .query("threads")
    .withIndex("by_device", (q) => q.eq("deviceId", deviceId))
    .order("desc")
    .take(HISTORY_THREAD_TAKE);

  const threads: HistoryThread[] = [];
  for (const thread of threadRows) {
    // Newest first so a long thread keeps showing what was just said.
    const newest = await ctx.db
      .query("messages")
      .withIndex("by_thread", (q) => q.eq("threadId", thread._id))
      .order("desc")
      .take(HISTORY_THREAD_MSG_TAKE);
    const msgs = newest.reverse();
    threads.push({
      _id: thread._id,
      startedAt: thread.startedAt,
      title: thread.title,
      flagged: msgs.some((m) => m.flagged === true),
      messages: msgs.map(toHistoryMessage),
    });
  }

  const recent = await ctx.db
    .query("messages")
    .withIndex("by_device", (q) => q.eq("deviceId", deviceId))
    .order("desc")
    .take(HISTORY_EARLIER_TAKE);
  const earlier = recent
    .filter((m) => m.threadId === undefined)
    .reverse()
    .map(toHistoryMessage);

  return { threads, earlier };
}

export const listHistory = query({
  args: {
    deviceId: v.id("devices"),
    q: v.optional(v.string()),
  },
  returns: historyBundle,
  handler: async (ctx, args) => {
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return emptyHistory;

    const loaded = await loadHistoryScope(ctx, args.deviceId);
    const threads = filterHistoryThreads(loaded.threads, { q: args.q });
    const earlier = filterEarlierMessages(loaded.earlier, { q: args.q });
    const unreadFlagCount = await unreadFlagCountForDevice(ctx, args.deviceId);
    return { threads, earlier, unreadFlagCount };
  },
});

export const exportHistory = query({
  args: {
    deviceId: v.id("devices"),
    fromMs: v.optional(v.number()),
    toMs: v.optional(v.number()),
  },
  returns: v.object({
    deviceName: v.string(),
    friendName: v.string(),
    fromMs: v.optional(v.number()),
    toMs: v.optional(v.number()),
    threads: v.array(historyThread),
    earlier: v.array(historyMessage),
  }),
  handler: async (ctx, args) => {
    const range = {
      ...(args.fromMs !== undefined ? { fromMs: args.fromMs } : {}),
      ...(args.toMs !== undefined ? { toMs: args.toMs } : {}),
    };
    const empty = {
      deviceName: "",
      friendName: "Ara",
      ...range,
      threads: [],
      earlier: [],
    };
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return empty;

    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    const friendName = settings?.assistantName?.trim() || "Ara";

    const loaded = await loadHistoryScope(ctx, args.deviceId);
    return {
      deviceName: device.name,
      friendName,
      ...range,
      threads: filterHistoryThreads(loaded.threads, range),
      earlier: filterEarlierMessages(loaded.earlier, range),
    };
  },
});

export const markFlagsSeen = mutation({
  args: { deviceId: v.id("devices") },
  returns: v.object({ marked: v.number() }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const flagged = await ctx.db
      .query("messages")
      .withIndex("by_device_and_flagged", (q) =>
        q.eq("deviceId", args.deviceId).eq("flagged", true),
      )
      .take(100);
    const now = Date.now();
    let marked = 0;
    for (const m of flagged) {
      if (m.flagSeenAt === undefined) {
        await ctx.db.patch(m._id, { flagSeenAt: now });
        marked += 1;
      }
    }
    await deleteFlagNotifiesForDevice(ctx, args.deviceId);
    return { marked };
  },
});
