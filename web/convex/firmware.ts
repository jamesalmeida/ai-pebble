import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import {
  internalMutation,
  internalQuery,
  query,
} from "./_generated/server";

const firmwareDoc = v.object({
  version: v.number(),
  sha256: v.string(),
  size: v.number(),
  storageId: v.id("_storage"),
  publishedAt: v.number(),
});

/** Latest published OTA version. Signed-in parents only; no blob/HMAC. */
export const publishedVersion = query({
  args: {},
  returns: v.union(v.object({ version: v.number() }), v.null()),
  handler: async (ctx) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return null;
    const row = await ctx.db.query("firmware").order("desc").first();
    if (!row) return null;
    return { version: row.version };
  },
});

export const getLatest = internalQuery({
  args: {},
  returns: v.union(firmwareDoc, v.null()),
  handler: async (ctx) => {
    const row = await ctx.db.query("firmware").order("desc").first();
    if (!row) return null;
    return {
      version: row.version,
      sha256: row.sha256,
      size: row.size,
      storageId: row.storageId,
      publishedAt: row.publishedAt,
    };
  },
});

export const publish = internalMutation({
  args: {
    version: v.number(),
    sha256: v.string(),
    size: v.number(),
    storageId: v.id("_storage"),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    const old = await ctx.db.query("firmware").order("desc").take(8);
    for (const row of old) {
      await ctx.storage.delete(row.storageId);
      await ctx.db.delete(row._id);
    }
    await ctx.db.insert("firmware", {
      version: args.version,
      sha256: args.sha256,
      size: args.size,
      storageId: args.storageId,
      publishedAt: Date.now(),
    });
    return null;
  },
});
