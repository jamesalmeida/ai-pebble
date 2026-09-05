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

export const recentMessages = internalQuery({
  args: { deviceId: v.id("devices") },
  handler: async (ctx, args) => {
    const rows = await ctx.db
      .query("messages")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(6);
    return rows.reverse();
  },
});

export const appendMessage = internalMutation({
  args: {
    deviceId: v.id("devices"),
    role: v.union(v.literal("user"), v.literal("assistant")),
    text: v.string(),
  },
  handler: async (ctx, args) => {
    await ctx.db.insert("messages", {
      deviceId: args.deviceId,
      role: args.role,
      text: args.text,
      createdAt: Date.now(),
    });
  },
});
