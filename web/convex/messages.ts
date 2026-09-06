import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query, QueryCtx, MutationCtx } from "./_generated/server";
import { Doc, Id } from "./_generated/dataModel";
import { deleteFlagNotifiesForDevice } from "./flagNotify";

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
});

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

export const listHistory = query({
  args: { deviceId: v.id("devices") },
  returns: v.object({
    threads: v.array(
      v.object({
        _id: v.id("threads"),
        startedAt: v.number(),
        title: v.optional(v.string()),
        flagged: v.boolean(),
        messages: v.array(historyMessage),
      }),
    ),
    earlier: v.array(historyMessage),
    unreadFlagCount: v.number(),
  }),
  handler: async (ctx, args) => {
    const empty = { threads: [], earlier: [], unreadFlagCount: 0 };
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return empty;

    const threadRows = await ctx.db
      .query("threads")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(40);

    const threads = [];
    for (const thread of threadRows) {
      const msgs = await ctx.db
        .query("messages")
        .withIndex("by_thread", (q) => q.eq("threadId", thread._id))
        .order("asc")
        .take(40);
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
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(80);
    const earlier = recent
      .filter((m) => m.threadId === undefined)
      .reverse()
      .map(toHistoryMessage);

    const flagged = await ctx.db
      .query("messages")
      .withIndex("by_device_and_flagged", (q) =>
        q.eq("deviceId", args.deviceId).eq("flagged", true),
      )
      .take(100);
    const unreadFlagCount = flagged.filter(
      (m) => m.role === "assistant" && m.flagSeenAt === undefined,
    ).length;

    return { threads, earlier, unreadFlagCount };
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
