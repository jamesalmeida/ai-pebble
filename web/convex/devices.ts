import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query } from "./_generated/server";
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
