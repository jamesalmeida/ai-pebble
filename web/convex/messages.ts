import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { query } from "./_generated/server";

const historyMessage = v.object({
  _id: v.id("messages"),
  role: v.union(
    v.literal("user"),
    v.literal("assistant"),
    v.literal("system"),
  ),
  text: v.string(),
  createdAt: v.number(),
});

export const listForDevice = query({
  args: { deviceId: v.id("devices") },
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return [];
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) return [];
    return await ctx.db
      .query("messages")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(100);
  },
});

export const listHistory = query({
  args: { deviceId: v.id("devices") },
  returns: v.object({
    threads: v.array(
      v.object({
        _id: v.id("threads"),
        startedAt: v.number(),
        messages: v.array(historyMessage),
      }),
    ),
    earlier: v.array(historyMessage),
  }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return { threads: [], earlier: [] };
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      return { threads: [], earlier: [] };
    }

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
        messages: msgs.map((m) => ({
          _id: m._id,
          role: m.role,
          text: m.text,
          createdAt: m.createdAt,
        })),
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
      .map((m) => ({
        _id: m._id,
        role: m.role,
        text: m.text,
        createdAt: m.createdAt,
      }));

    return { threads, earlier };
  },
});
