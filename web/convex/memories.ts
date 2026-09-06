import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query, QueryCtx, MutationCtx } from "./_generated/server";
import { Id } from "./_generated/dataModel";
import { memoryBudgetUsed } from "./memory";

const memoryDoc = v.object({
  _id: v.id("memories"),
  _creationTime: v.number(),
  deviceId: v.id("devices"),
  text: v.string(),
  source: v.union(v.literal("model"), v.literal("parent")),
  createdAt: v.number(),
});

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
  returns: v.object({
    memories: v.array(memoryDoc),
    usedChars: v.number(),
  }),
  handler: async (ctx, args) => {
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return { memories: [], usedChars: 0 };
    const rows = await ctx.db
      .query("memories")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .collect();
    const memories = rows.slice().sort((a, b) => b.createdAt - a.createdAt);
    return {
      memories,
      usedChars: memoryBudgetUsed(memories.map((row) => row.text)),
    };
  },
});

export const remove = mutation({
  args: {
    deviceId: v.id("devices"),
    memoryId: v.id("memories"),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const row = await ctx.db.get(args.memoryId);
    if (!row || row.deviceId !== args.deviceId) {
      throw new Error("Memory not found");
    }
    await ctx.db.delete(args.memoryId);
    return null;
  },
});

export const clear = mutation({
  args: { deviceId: v.id("devices") },
  returns: v.object({ deleted: v.number() }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const rows = await ctx.db
      .query("memories")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .collect();
    for (const row of rows) {
      await ctx.db.delete(row._id);
    }
    return { deleted: rows.length };
  },
});
