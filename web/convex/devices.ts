import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query } from "./_generated/server";
import { DEFAULT_SYSTEM_PROMPT, newDeviceToken, sha256Hex } from "./lib";

export const list = query({
  args: {},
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
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const token = newDeviceToken();
    const tokenHash = await sha256Hex(token);
    const deviceId = await ctx.db.insert("devices", {
      ownerUserId: userId,
      name: args.name.trim() || "Pebble",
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
    });
    return { deviceId, token };
  },
});
