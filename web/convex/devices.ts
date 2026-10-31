import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { internal } from "./_generated/api";
import type { Id, TableNames } from "./_generated/dataModel";
import { internalMutation, mutation, query } from "./_generated/server";
import { BRT_DEFAULT, VOL_DEFAULT } from "./deviceLevels";
import { DEFAULT_SYSTEM_PROMPT, newDeviceToken, sha256Hex } from "./lib";

const deviceDoc = v.object({
  _id: v.id("devices"),
  _creationTime: v.number(),
  ownerUserId: v.id("users"),
  name: v.string(),
  tokenHash: v.string(),
  createdAt: v.number(),
  firmwareVersion: v.optional(v.number()),
  firmwareSeenAt: v.optional(v.number()),
});

export function normalizeDeviceName(name: string): string {
  return name.trim() || "Pebble";
}

export const list = query({
  args: {},
  returns: v.array(deviceDoc),
  handler: async (ctx) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return [];
    return await ctx.db
      .query("devices")
      .withIndex("by_owner", (q) => q.eq("ownerUserId", userId))
      .collect();
  },
});

export const create = mutation({
  args: { name: v.string() },
  returns: v.object({
    deviceId: v.id("devices"),
    token: v.string(),
  }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const token = newDeviceToken();
    const tokenHash = await sha256Hex(token);
    const deviceId = await ctx.db.insert("devices", {
      ownerUserId: userId,
      name: normalizeDeviceName(args.name),
      tokenHash,
      createdAt: Date.now(),
    });
    await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      systemPrompt: DEFAULT_SYSTEM_PROMPT,
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
      brightness: BRT_DEFAULT,
      volume: VOL_DEFAULT,
      responseTimer: false,
    });
    return { deviceId, token };
  },
});

export const rename = mutation({
  args: {
    deviceId: v.id("devices"),
    name: v.string(),
  },
  returns: v.object({ name: v.string() }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const name = normalizeDeviceName(args.name);
    await ctx.db.patch(args.deviceId, { name });
    return { name };
  },
});

/** Rows removed per purge pass; the pass reschedules itself until empty. */
const PURGE_BATCH = 200;

/**
 * Delete a pebble (#111). The device row and its settings go immediately, so
 * its token stops working on the next request; History, memories, Wi-Fi,
 * flag-notify and latency rows are purged in scheduled batches.
 */
export const remove = mutation({
  args: { deviceId: v.id("devices") },
  returns: v.null(),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (settings) await ctx.db.delete(settings._id);
    await ctx.db.delete(args.deviceId);
    await ctx.scheduler.runAfter(0, internal.devices.purgeDeviceData, {
      deviceId: args.deviceId,
    });
    return null;
  },
});

export const purgeDeviceData = internalMutation({
  args: { deviceId: v.id("devices") },
  returns: v.null(),
  handler: async (ctx, { deviceId }) => {
    let budget = PURGE_BATCH;
    const take = async (rows: Promise<Array<{ _id: Id<TableNames> }>>) => {
      for (const row of await rows) {
        await ctx.db.delete(row._id);
        budget--;
      }
    };
    await take(ctx.db.query("messages").withIndex("by_device", (q) => q.eq("deviceId", deviceId)).take(budget));
    if (budget > 0) await take(ctx.db.query("threads").withIndex("by_device", (q) => q.eq("deviceId", deviceId)).take(budget));
    if (budget > 0) await take(ctx.db.query("memories").withIndex("by_device", (q) => q.eq("deviceId", deviceId)).take(budget));
    if (budget > 0) await take(ctx.db.query("flagNotifies").withIndex("by_device", (q) => q.eq("deviceId", deviceId)).take(budget));
    if (budget > 0) await take(ctx.db.query("latencySamples").withIndex("by_device", (q) => q.eq("deviceId", deviceId)).take(budget));
    if (budget > 0) await take(ctx.db.query("deviceWifi").withIndex("by_deviceId", (q) => q.eq("deviceId", deviceId)).take(budget));
    if (budget === 0) {
      await ctx.scheduler.runAfter(0, internal.devices.purgeDeviceData, { deviceId });
    }
    return null;
  },
});
