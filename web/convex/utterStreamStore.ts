import { v } from "convex/values";
import { internalMutation, internalQuery } from "./_generated/server";

const sessionStatus = v.union(
  v.literal("open"),
  v.literal("done"),
  v.literal("error"),
);

export const open = internalMutation({
  args: { requestId: v.string() },
  returns: v.null(),
  handler: async (ctx, args) => {
    const existing = await ctx.db
      .query("utterStreams")
      .withIndex("by_requestId", (q) => q.eq("requestId", args.requestId))
      .unique();
    if (existing) {
      throw new Error("utter stream already open");
    }
    await ctx.db.insert("utterStreams", {
      requestId: args.requestId,
      status: "open",
    });
    return null;
  },
});

export const push = internalMutation({
  args: {
    requestId: v.string(),
    seq: v.number(),
    type: v.number(),
    payload: v.bytes(),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    if (!Number.isInteger(args.seq) || args.seq < 0) {
      throw new Error("seq must be a non-negative integer");
    }
    if (!Number.isInteger(args.type) || args.type < 1 || args.type > 6) {
      throw new Error("invalid frame type");
    }
    const session = await ctx.db
      .query("utterStreams")
      .withIndex("by_requestId", (q) => q.eq("requestId", args.requestId))
      .unique();
    if (!session || session.status !== "open") {
      throw new Error("utter stream is not open");
    }
    await ctx.db.insert("utterStreamFrames", {
      requestId: args.requestId,
      seq: args.seq,
      type: args.type,
      payload: args.payload,
    });
    return null;
  },
});

export const takeAfter = internalQuery({
  args: {
    requestId: v.string(),
    afterSeq: v.number(),
  },
  returns: v.array(
    v.object({
      seq: v.number(),
      type: v.number(),
      payload: v.bytes(),
    }),
  ),
  handler: async (ctx, args) => {
    const rows = await ctx.db
      .query("utterStreamFrames")
      .withIndex("by_request_seq", (q) =>
        q.eq("requestId", args.requestId).gt("seq", args.afterSeq),
      )
      .take(32);
    return rows.map((row) => ({
      seq: row.seq,
      type: row.type,
      payload: row.payload,
    }));
  },
});

export const getStatus = internalQuery({
  args: { requestId: v.string() },
  returns: v.union(
    v.object({
      status: sessionStatus,
      errorMessage: v.union(v.string(), v.null()),
    }),
    v.null(),
  ),
  handler: async (ctx, args) => {
    const session = await ctx.db
      .query("utterStreams")
      .withIndex("by_requestId", (q) => q.eq("requestId", args.requestId))
      .unique();
    if (!session) return null;
    return {
      status: session.status,
      errorMessage: session.errorMessage ?? null,
    };
  },
});

export const finish = internalMutation({
  args: {
    requestId: v.string(),
    status: v.union(v.literal("done"), v.literal("error")),
    errorMessage: v.optional(v.string()),
  },
  returns: v.null(),
  handler: async (ctx, args) => {
    const session = await ctx.db
      .query("utterStreams")
      .withIndex("by_requestId", (q) => q.eq("requestId", args.requestId))
      .unique();
    if (!session) return null;
    await ctx.db.patch(session._id, {
      status: args.status,
      errorMessage: args.errorMessage,
    });
    return null;
  },
});

export const cleanup = internalMutation({
  args: { requestId: v.string() },
  returns: v.null(),
  handler: async (ctx, args) => {
    for (;;) {
      const frames = await ctx.db
        .query("utterStreamFrames")
        .withIndex("by_request_seq", (q) => q.eq("requestId", args.requestId))
        .take(64);
      if (frames.length === 0) break;
      for (const row of frames) {
        await ctx.db.delete(row._id);
      }
    }
    const session = await ctx.db
      .query("utterStreams")
      .withIndex("by_requestId", (q) => q.eq("requestId", args.requestId))
      .unique();
    if (session) await ctx.db.delete(session._id);
    return null;
  },
});
