import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query } from "./_generated/server";
import { normalizeStoredAssistantName } from "./assistantName";
import { normalizeStoredChildName } from "./childName";

const settingsDoc = v.object({
  _id: v.id("settings"),
  _creationTime: v.number(),
  deviceId: v.id("devices"),
  childName: v.string(),
  assistantName: v.optional(v.string()),
  systemPrompt: v.string(),
  voiceId: v.string(),
  paused: v.boolean(),
  autoPauseOnFlag: v.optional(v.boolean()),
  quietHoursStart: v.optional(v.string()),
  quietHoursEnd: v.optional(v.string()),
});

export const getForDevice = query({
  args: { deviceId: v.id("devices") },
  returns: v.union(settingsDoc, v.null()),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return null;
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) return null;
    return await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
  },
});

export const update = mutation({
  args: {
    deviceId: v.id("devices"),
    childName: v.string(),
    assistantName: v.optional(v.string()),
    systemPrompt: v.string(),
    voiceId: v.string(),
    paused: v.boolean(),
    autoPauseOnFlag: v.optional(v.boolean()),
    quietHoursStart: v.optional(v.string()),
    quietHoursEnd: v.optional(v.string()),
  },
  returns: v.object({
    childName: v.string(),
    assistantName: v.string(),
  }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const existing = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!existing) throw new Error("Settings missing");
    // Whitespace-only is a real clear — persist "" so the next utter
    // does not keep injecting the previous name.
    const childName = normalizeStoredChildName(args.childName);
    const assistantName = normalizeStoredAssistantName(args.assistantName ?? "");
    await ctx.db.patch(existing._id, {
      childName,
      assistantName,
      systemPrompt: args.systemPrompt,
      voiceId: args.voiceId,
      paused: args.paused,
      autoPauseOnFlag: args.autoPauseOnFlag ?? existing.autoPauseOnFlag ?? false,
      quietHoursStart: args.quietHoursStart,
      quietHoursEnd: args.quietHoursEnd,
    });
    return { childName, assistantName };
  },
});
