import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { internalMutation, query } from "./_generated/server";
import { validWifiReport } from "./wifiReport";

const snapshot = v.object({
  ssids: v.array(v.string()),
  connected: v.union(v.string(), v.null()),
  reportedAt: v.number(),
});

export const getForDevice = query({
  args: { deviceId: v.id("devices") },
  returns: v.union(v.null(), snapshot),
  handler: async (ctx, { deviceId }) => {
    const userId = await getAuthUserId(ctx);
    const device = await ctx.db.get(deviceId);
    if (!userId || !device || device.ownerUserId !== userId) throw new Error("Device not found");
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", (q) => q.eq("deviceId", deviceId)).unique();
    return row ? { ssids: row.ssids, connected: row.connected, reportedAt: row.reportedAt } : null;
  },
});

// Called only after the firmware HTTP route authenticates the device token.
export const record = internalMutation({
  args: { deviceId: v.id("devices"), ...snapshot.fields },
  returns: v.null(),
  handler: async (ctx, args) => {
    if (!validWifiReport(args) || !Number.isFinite(args.reportedAt)) throw new Error("Invalid Wi-Fi report");
    if (!(await ctx.db.get(args.deviceId))) return null;
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", (q) => q.eq("deviceId", args.deviceId)).unique();
    if (row && row.reportedAt >= args.reportedAt) return null;
    if (row) await ctx.db.patch(row._id, args);
    else await ctx.db.insert("deviceWifi", args);
    return null;
  },
});
