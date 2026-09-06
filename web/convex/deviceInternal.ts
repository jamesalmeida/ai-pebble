import { v } from "convex/values";
import { internalMutation, internalQuery } from "./_generated/server";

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

const historyTurn = v.object({
  role: v.union(v.literal("user"), v.literal("assistant")),
  text: v.string(),
});

function utcDay(ms: number): string {
  return new Date(ms).toISOString().slice(0, 10);
}

export const openThreadId = internalQuery({
  args: { deviceId: v.id("devices") },
  returns: v.union(v.id("threads"), v.null()),
  handler: async (ctx, args) => {
    const latest = await ctx.db
      .query("threads")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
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
  },
});

export const recentInThread = internalQuery({
  args: { threadId: v.id("threads") },
  returns: v.array(historyTurn),
  handler: async (ctx, args) => {
    const rows = await ctx.db
      .query("messages")
      .withIndex("by_thread", (q) => q.eq("threadId", args.threadId))
      .order("desc")
      .take(6);
    return rows.reverse().map((m) => ({ role: m.role, text: m.text }));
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

export const appendMessage = internalMutation({
  args: {
    deviceId: v.id("devices"),
    threadId: v.id("threads"),
    role: v.union(v.literal("user"), v.literal("assistant")),
    text: v.string(),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    await ctx.db.insert("messages", {
      deviceId: args.deviceId,
      threadId: args.threadId,
      role: args.role,
      text: args.text,
      createdAt: Date.now(),
    });
    return null;
  },
});
