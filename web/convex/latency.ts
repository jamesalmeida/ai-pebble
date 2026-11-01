/**
 * #89 admin response-timer log (locked META contract, fw 30 glass timer).
 * Device samples: POST /v1/latency after first successful I2S (streaming;
 * release→ear). Legacy /v1/utter header is still parsed. Server samples:
 * runAfter after first AUDIO is on the wire — not puck-to-ear if Wi-Fi
 * stalled before play. Never store when settings.responseTimer is off.
 * Device mark is tFirstAudioMs only — never extra header names.
 * Optional turnId joins the server row to POST /v1/latency (META `tid` only).
 */

import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { internalMutation, query } from "./_generated/server";
import {
  clampLatencyMs,
  deviceLatencyReportHasMarks,
  parseLatencyTurnId,
} from "./latencyLib";

export const LATENCY_LIST_LIMIT = 40;
const LATENCY_KEEP = 40;
const LATENCY_PRUNE_BATCH = LATENCY_KEEP + 16;

const sourceValidator = v.union(v.literal("device"), v.literal("server"));

// fw 54: per-stage device timings (ms) on device rows.
const deviceStagesValidator = v.optional(
  v.object({
    tWifiMs: v.optional(v.number()),
    tTlsMs: v.optional(v.number()),
    tUploadMs: v.optional(v.number()),
    tHeadersMs: v.optional(v.number()),
    tFirstFrameMs: v.optional(v.number()),
    rssiDbm: v.optional(v.number()),
    failedAttempts: v.optional(v.number()),
    lastFailStage: v.optional(v.string()),
  }),
);

const latencySampleDoc = v.object({
  _id: v.id("latencySamples"),
  _creationTime: v.number(),
  deviceId: v.id("devices"),
  createdAt: v.number(),
  source: sourceValidator,
  tFirstAudioMs: v.optional(v.number()),
  tMetaMs: v.optional(v.number()),
  tFirstDeltaMs: v.optional(v.number()),
  tRecordMs: v.optional(v.number()),
  firmwareVersion: v.optional(v.number()),
  turnId: v.optional(v.string()),
  voiceEngine: v.optional(v.string()),
  stages: deviceStagesValidator,
});

export const listRecent = query({
  args: { deviceId: v.id("devices") },
  returns: v.array(latencySampleDoc),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return [];
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) return [];
    return await ctx.db
      .query("latencySamples")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(LATENCY_LIST_LIMIT);
  },
});

function cleanedMarks(args: {
  source: "device" | "server";
  tFirstAudioMs?: number;
  tMetaMs?: number;
}): { tFirstAudioMs?: number; tMetaMs?: number } {
  const tFirstAudioMs = clampLatencyMs(args.tFirstAudioMs);
  // Device contract is tFirstAudioMs only. tMetaMs is Convex-internal (server).
  const tMetaMs =
    args.source === "server" ? clampLatencyMs(args.tMetaMs) : undefined;
  const marks: { tFirstAudioMs?: number; tMetaMs?: number } = {};
  if (tFirstAudioMs !== undefined) marks.tFirstAudioMs = tFirstAudioMs;
  if (tMetaMs !== undefined) marks.tMetaMs = tMetaMs;
  return marks;
}

export const recordSample = internalMutation({
  args: {
    deviceId: v.id("devices"),
    source: sourceValidator,
    tFirstAudioMs: v.optional(v.number()),
    tMetaMs: v.optional(v.number()),
    tFirstDeltaMs: v.optional(v.number()),
    tRecordMs: v.optional(v.number()),
    firmwareVersion: v.optional(v.number()),
    turnId: v.optional(v.string()),
    voiceEngine: v.optional(v.string()),
    stages: deviceStagesValidator,
  },
  returns: v.union(v.id("latencySamples"), v.null()),
  handler: async (ctx, args) => {
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (settings?.responseTimer !== true) return null;
    const marks = cleanedMarks(args);
    if (!deviceLatencyReportHasMarks(marks)) return null;
    const firmwareVersion =
      typeof args.firmwareVersion === "number" &&
      Number.isInteger(args.firmwareVersion) &&
      args.firmwareVersion >= 1 &&
      args.firmwareVersion <= 999_999
        ? args.firmwareVersion
        : undefined;
    const turnId = parseLatencyTurnId(args.turnId);
    const id = await ctx.db.insert("latencySamples", {
      deviceId: args.deviceId,
      createdAt: Date.now(),
      source: args.source,
      ...marks,
      ...(firmwareVersion !== undefined ? { firmwareVersion } : {}),
      ...(turnId !== undefined ? { turnId } : {}),
      ...(args.source === "server" && args.voiceEngine
        ? { voiceEngine: args.voiceEngine.slice(0, 64) }
        : {}),
      ...(args.source === "device" && args.stages ? { stages: args.stages } : {}),
    });
    const newest = await ctx.db
      .query("latencySamples")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .take(LATENCY_PRUNE_BATCH);
    for (const row of newest.slice(LATENCY_KEEP)) {
      await ctx.db.delete(row._id);
    }
    return id;
  },
});
