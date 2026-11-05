import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { internalMutation, internalQuery, mutation, query } from "./_generated/server";
import { validWifiReport } from "./wifiReport";
import { effectivePriority, MAX_WIFI_REVISION } from "./wifiPriority";

const snapshot = v.object({
  ssids: v.array(v.string()),
  connected: v.union(v.string(), v.null()),
  reportedAt: v.number(),
  appliedRevision: v.optional(v.number()),
});

export const getForDevice = query({
  args: { deviceId: v.id("devices") },
  returns: v.union(v.null(), v.object({
    ...snapshot.fields,
    priority: v.array(v.string()),
    revision: v.number(),
  })),
  handler: async (ctx, { deviceId }) => {
    const userId = await getAuthUserId(ctx);
    const device = await ctx.db.get(deviceId);
    if (!userId || !device || device.ownerUserId !== userId) throw new Error("Device not found");
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", (q) => q.eq("deviceId", deviceId)).unique();
    return row ? {
      ssids: row.ssids, connected: row.connected, reportedAt: row.reportedAt,
      appliedRevision: row.appliedRevision ?? 0,
      priority: effectivePriority(row.ssids, row.priority), revision: row.priorityRevision ?? 0,
    } : null;
  },
});

export const reorder = mutation({
  args: { deviceId: v.id("devices"), ssids: v.array(v.string()), expectedRevision: v.number() },
  returns: v.number(),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    const device = await ctx.db.get(args.deviceId);
    if (!userId || !device || device.ownerUserId !== userId) throw new Error("Device not found");
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", q => q.eq("deviceId", args.deviceId)).unique();
    if (!row) throw new Error("Wait for the puck to report its networks first");
    if ((row.priorityRevision ?? 0) !== args.expectedRevision) throw new Error("Priority changed. Try again with the latest list.");
    if (!validWifiReport({ssids: args.ssids, connected: null}) || args.ssids.length !== row.ssids.length || args.ssids.some(s => !row.ssids.includes(s))) {
      throw new Error("Saved networks changed. Refresh the list and try again.");
    }
    const revision = Math.max(row.priorityRevision ?? 0, row.appliedRevision ?? 0) + 1;
    if (revision > MAX_WIFI_REVISION) throw new Error("Wi-Fi priority revision limit reached");
    await ctx.db.patch(row._id, { priority: args.ssids, priorityRevision: revision });
    return revision;
  },
});

// fw 58: a linked phone delivers an order straight to the puck over Bluetooth,
// then records it here so the app doesn't wait for the next firmware check.
export const confirmApplied = mutation({
  args: { deviceId: v.id("devices"), revision: v.number() },
  returns: v.null(),
  handler: async (ctx, { deviceId, revision }) => {
    const userId = await getAuthUserId(ctx);
    const device = await ctx.db.get(deviceId);
    if (!userId || !device || device.ownerUserId !== userId) throw new Error("Device not found");
    if (!Number.isInteger(revision) || revision < 1 || revision > MAX_WIFI_REVISION) throw new Error("Invalid revision");
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", q => q.eq("deviceId", deviceId)).unique();
    if (row && revision > (row.appliedRevision ?? 0)) await ctx.db.patch(row._id, { appliedRevision: revision });
    return null;
  },
});

// fw 58: called only after the puck confirms over Bluetooth that it dropped this
// network, so a later report can't bring it back. Passwords never pass through here.
export const forget = mutation({
  args: { deviceId: v.id("devices"), ssid: v.string() },
  returns: v.null(),
  handler: async (ctx, { deviceId, ssid }) => {
    const userId = await getAuthUserId(ctx);
    const device = await ctx.db.get(deviceId);
    if (!userId || !device || device.ownerUserId !== userId) throw new Error("Device not found");
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", q => q.eq("deviceId", deviceId)).unique();
    if (!row) return null;
    await ctx.db.patch(row._id, {
      ssids: row.ssids.filter(s => s !== ssid),
      priority: row.priority?.filter(s => s !== ssid),
      connected: row.connected === ssid ? null : row.connected,
    });
    return null;
  },
});

export const getPriority = internalQuery({
  args: { deviceId: v.id("devices") },
  returns: v.union(v.null(), v.object({ ssids: v.array(v.string()), revision: v.number() })),
  handler: async (ctx, {deviceId}) => {
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", q => q.eq("deviceId", deviceId)).unique();
    return row?.priority && row.priorityRevision ? { ssids: row.priority, revision: row.priorityRevision } : null;
  },
});

// Called only after the firmware HTTP route authenticates the device token.
export const record = internalMutation({
  args: { deviceId: v.id("devices"), ...snapshot.fields },
  returns: v.null(),
  handler: async (ctx, args) => {
    const applied = args.appliedRevision ?? 0;
    if (!validWifiReport(args) || !Number.isFinite(args.reportedAt) || !Number.isInteger(applied) || applied < 0 || applied > MAX_WIFI_REVISION) throw new Error("Invalid Wi-Fi report");
    if (!(await ctx.db.get(args.deviceId))) return null;
    const row = await ctx.db.query("deviceWifi").withIndex("by_deviceId", (q) => q.eq("deviceId", args.deviceId)).unique();
    if (row && row.reportedAt >= args.reportedAt) return null;
    // Reports never overwrite a parent's desired priority/revision.
    const report = {...args, appliedRevision: applied};
    if (row) await ctx.db.patch(row._id, report);
    else await ctx.db.insert("deviceWifi", report);
    return null;
  },
});
