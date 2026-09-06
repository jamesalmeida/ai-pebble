import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import {
  internalQuery,
  mutation,
  query,
  MutationCtx,
  QueryCtx,
} from "./_generated/server";
import { Id } from "./_generated/dataModel";

const FAVORITES_TAKE = 100;

const favoriteRow = v.object({
  _id: v.id("messages"),
  text: v.string(),
  createdAt: v.number(),
  favoritedAt: v.number(),
  threadId: v.optional(v.id("threads")),
  threadTitle: v.optional(v.string()),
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

export const listFavorites = query({
  args: { deviceId: v.id("devices") },
  returns: v.object({
    favorites: v.array(favoriteRow),
  }),
  handler: async (ctx, args) => {
    const device = await requireOwnedDevice(ctx, args.deviceId);
    if (!device) return { favorites: [] };
    const rows = await ctx.db
      .query("messages")
      .withIndex("by_device_and_favorited", (q) =>
        q.eq("deviceId", args.deviceId).eq("favorited", true),
      )
      .take(FAVORITES_TAKE);
    const assistant = rows
      .filter((m) => m.role === "assistant")
      .slice()
      .sort((a, b) => {
        const byStar =
          (b.favoritedAt ?? b.createdAt) - (a.favoritedAt ?? a.createdAt);
        if (byStar !== 0) return byStar;
        return b.createdAt - a.createdAt;
      });
    const favorites = [];
    for (const m of assistant) {
      let threadTitle: string | undefined;
      if (m.threadId) {
        const thread = await ctx.db.get(m.threadId);
        threadTitle = thread?.title;
      }
      favorites.push({
        _id: m._id,
        text: m.text,
        createdAt: m.createdAt,
        favoritedAt: m.favoritedAt ?? m.createdAt,
        threadId: m.threadId,
        threadTitle,
      });
    }
    return { favorites };
  },
});

export const setFavorite = mutation({
  args: {
    messageId: v.id("messages"),
    favorited: v.boolean(),
  },
  returns: v.object({
    favorited: v.boolean(),
    favoritedAt: v.optional(v.number()),
  }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const message = await ctx.db.get(args.messageId);
    if (!message) throw new Error("Message not found");
    const device = await ctx.db.get(message.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    if (message.role !== "assistant") {
      throw new Error("Only assistant replies can be favorited");
    }
    if (args.favorited) {
      const favoritedAt =
        message.favorited === true && message.favoritedAt !== undefined
          ? message.favoritedAt
          : Date.now();
      await ctx.db.patch(message._id, { favorited: true, favoritedAt });
      return { favorited: true, favoritedAt };
    }
    await ctx.db.patch(message._id, { favorited: false });
    return { favorited: false };
  },
});

export const replaySource = internalQuery({
  args: { messageId: v.id("messages") },
  returns: v.union(
    v.object({
      text: v.string(),
      voiceId: v.string(),
    }),
    v.null(),
  ),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return null;
    const message = await ctx.db.get(args.messageId);
    if (!message || message.role !== "assistant") return null;
    const text = message.text.trim();
    if (!text) return null;
    const device = await ctx.db.get(message.deviceId);
    if (!device || device.ownerUserId !== userId) return null;
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", message.deviceId))
      .unique();
    return {
      text,
      voiceId: settings?.voiceId?.trim() || "eve",
    };
  },
});
