/**
 * Parent flag email (#55). Convex only — firmware unchanged.
 * Scheduled from persistUtterTurn via runAfter(0) after History write.
 * Resend I/O lives here so /v1/utter META/AUDIO/REPLY_DELTA never wait.
 */

import { v } from "convex/values";
import { internal } from "./_generated/api";
import { Id } from "./_generated/dataModel";
import {
  internalAction,
  internalMutation,
  MutationCtx,
} from "./_generated/server";
import {
  DEFAULT_PARENT_DESK_URL,
  deliverFlagEmail,
  flagNotifySubject,
  flagNotifyText,
  ownerAccountEmail,
  parentDeskUrl,
  shouldSkipFlagNotify,
} from "./flagNotifyLib";

export {
  DEFAULT_PARENT_DESK_URL,
  FLAG_NOTIFY_DEBOUNCE_MS,
  RESEND_EMAILS_URL,
  deliverFlagEmail,
  flagNotifySubject,
  flagNotifyText,
  ownerAccountEmail,
  parentDeskUrl,
  shouldSkipFlagNotify,
} from "./flagNotifyLib";

const flagSeverity = v.union(
  v.literal("low"),
  v.literal("medium"),
  v.literal("high"),
);

export async function deleteFlagNotifiesForDevice(
  ctx: MutationCtx,
  deviceId: Id<"devices">,
): Promise<number> {
  const rows = await ctx.db
    .query("flagNotifies")
    .withIndex("by_device", (q) => q.eq("deviceId", deviceId))
    .take(50);
  for (const row of rows) {
    await ctx.db.delete(row._id);
  }
  return rows.length;
}

const claimResult = v.union(
  v.null(),
  v.object({
    to: v.string(),
    deviceName: v.string(),
    reason: v.string(),
    severity: flagSeverity,
    deskUrl: v.string(),
  }),
);

export const claim = internalMutation({
  args: {
    deviceId: v.id("devices"),
    threadId: v.id("threads"),
    reason: v.string(),
    severity: flagSeverity,
  },
  returns: claimResult,
  handler: async (ctx, args) => {
    const device = await ctx.db.get(args.deviceId);
    if (!device) return null;
    const thread = await ctx.db.get(args.threadId);
    if (!thread || thread.deviceId !== args.deviceId) return null;

    const existingOnThread = await ctx.db
      .query("flagNotifies")
      .withIndex("by_thread", (q) => q.eq("threadId", args.threadId))
      .unique();
    const latestOnDevice = await ctx.db
      .query("flagNotifies")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .order("desc")
      .first();
    const now = Date.now();
    if (
      shouldSkipFlagNotify({
        threadNotifiedAt: existingOnThread?.notifiedAt ?? null,
        deviceLastNotifiedAt: latestOnDevice?.notifiedAt ?? null,
        now,
      })
    ) {
      return null;
    }

    const owner = await ctx.db.get(device.ownerUserId);
    const to = ownerAccountEmail(owner);
    if (!to) return null;

    await ctx.db.insert("flagNotifies", {
      deviceId: args.deviceId,
      threadId: args.threadId,
      notifiedAt: now,
    });

    const deskBase =
      process.env.PARENT_DESK_URL?.trim() || DEFAULT_PARENT_DESK_URL;
    return {
      to,
      deviceName: device.name.trim() || "Pebble",
      reason: args.reason.trim() || "ask a grown-up",
      severity: args.severity,
      deskUrl: parentDeskUrl(deskBase, args.deviceId),
    };
  },
});

export const clearForDevice = internalMutation({
  args: { deviceId: v.id("devices") },
  returns: v.number(),
  handler: async (ctx, args) => {
    return await deleteFlagNotifiesForDevice(ctx, args.deviceId);
  },
});

function readNotifyEnv():
  | { ok: true; apiKey: string; from: string }
  | { ok: false; reason: "unset" } {
  const apiKey = process.env.RESEND_API_KEY?.trim() ?? "";
  const from = process.env.FLAG_NOTIFY_FROM?.trim() ?? "";
  if (!apiKey || !from) {
    console.warn(
      "flag notify skipped: set Convex env RESEND_API_KEY and FLAG_NOTIFY_FROM",
    );
    return { ok: false, reason: "unset" };
  }
  return { ok: true, apiKey, from };
}

const notifyResult = v.object({
  sent: v.boolean(),
  reason: v.string(),
});

export const notifyNewFlag = internalAction({
  args: {
    deviceId: v.id("devices"),
    threadId: v.id("threads"),
    reason: v.string(),
    severity: flagSeverity,
  },
  returns: notifyResult,
  handler: async (
    ctx,
    args,
  ): Promise<{ sent: boolean; reason: string }> => {
    const env = readNotifyEnv();
    if (!env.ok) return { sent: false, reason: env.reason };

    const claimed = await ctx.runMutation(internal.flagNotify.claim, {
      deviceId: args.deviceId,
      threadId: args.threadId,
      reason: args.reason,
      severity: args.severity,
    });
    if (!claimed) return { sent: false, reason: "skipped" };

    return await deliverFlagEmail({
      apiKey: env.apiKey,
      from: env.from,
      to: claimed.to,
      subject: flagNotifySubject(claimed.deviceName),
      text: flagNotifyText(claimed),
    });
  },
});
