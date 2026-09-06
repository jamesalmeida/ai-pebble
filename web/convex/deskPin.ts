import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query, MutationCtx } from "./_generated/server";
import { Id } from "./_generated/dataModel";
import {
  PIN_LOCK_MS,
  PIN_MAX_FAILED_ATTEMPTS,
  PIN_PBKDF2_ITERATIONS,
  hashDeskPin,
  hashesEqual,
  parseDeskPin,
  pinLockRemainingMs,
  randomSaltHex,
} from "./deskPinLib";

const pinResult = v.object({
  ok: v.boolean(),
  reason: v.optional(
    v.union(
      v.literal("invalid"),
      v.literal("wrong"),
      v.literal("locked"),
      v.literal("need_current"),
      v.literal("not_set"),
    ),
  ),
});

type PinReason = "invalid" | "wrong" | "locked" | "need_current" | "not_set";

type PinResult =
  | { ok: true }
  | { ok: false; reason: PinReason };

function fail(reason: PinReason): PinResult {
  return { ok: false, reason };
}

function ok(): PinResult {
  return { ok: true };
}

async function pinRowForUser(ctx: MutationCtx, userId: Id<"users">) {
  return await ctx.db
    .query("deskPins")
    .withIndex("by_user", (q) => q.eq("userId", userId))
    .unique();
}

async function pinMatches(
  pin: string,
  salt: string,
  hash: string,
  iterations: number,
): Promise<boolean> {
  const computed = await hashDeskPin(pin, salt, iterations);
  return hashesEqual(computed, hash);
}

async function registerFailure(
  ctx: MutationCtx,
  row: NonNullable<Awaited<ReturnType<typeof pinRowForUser>>>,
  now: number,
): Promise<PinReason> {
  const failedAttempts = row.failedAttempts + 1;
  if (failedAttempts >= PIN_MAX_FAILED_ATTEMPTS) {
    await ctx.db.patch(row._id, {
      failedAttempts: 0,
      lockedUntil: now + PIN_LOCK_MS,
    });
    return "locked";
  }
  await ctx.db.patch(row._id, { failedAttempts });
  return "wrong";
}

async function registerSuccess(
  ctx: MutationCtx,
  row: NonNullable<Awaited<ReturnType<typeof pinRowForUser>>>,
) {
  if (row.failedAttempts !== 0 || row.lockedUntil !== undefined) {
    await ctx.db.patch(row._id, {
      failedAttempts: 0,
      lockedUntil: undefined,
    });
  }
}

export const status = query({
  args: {},
  returns: v.object({ enabled: v.boolean() }),
  handler: async (ctx) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return { enabled: false };
    const row = await ctx.db
      .query("deskPins")
      .withIndex("by_user", (q) => q.eq("userId", userId))
      .unique();
    return { enabled: row !== null };
  },
});

export const set = mutation({
  args: {
    pin: v.string(),
    currentPin: v.optional(v.string()),
  },
  returns: pinResult,
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const pin = parseDeskPin(args.pin);
    if (!pin) return fail("invalid");
    const existing = await pinRowForUser(ctx, userId);
    const now = Date.now();
    if (existing) {
      if (pinLockRemainingMs(existing.lockedUntil, now) > 0) {
        return fail("locked");
      }
      const current = args.currentPin ? parseDeskPin(args.currentPin) : null;
      if (!current) return fail("need_current");
      const match = await pinMatches(
        current,
        existing.salt,
        existing.hash,
        existing.iterations,
      );
      if (!match) {
        return fail(await registerFailure(ctx, existing, now));
      }
      await registerSuccess(ctx, existing);
    }
    const salt = randomSaltHex();
    const hash = await hashDeskPin(pin, salt, PIN_PBKDF2_ITERATIONS);
    if (existing) {
      await ctx.db.patch(existing._id, {
        salt,
        hash,
        iterations: PIN_PBKDF2_ITERATIONS,
        failedAttempts: 0,
        lockedUntil: undefined,
      });
    } else {
      await ctx.db.insert("deskPins", {
        userId,
        salt,
        hash,
        iterations: PIN_PBKDF2_ITERATIONS,
        failedAttempts: 0,
        createdAt: now,
      });
    }
    return ok();
  },
});

export const clear = mutation({
  args: { currentPin: v.string() },
  returns: pinResult,
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const existing = await pinRowForUser(ctx, userId);
    if (!existing) return fail("not_set");
    const now = Date.now();
    if (pinLockRemainingMs(existing.lockedUntil, now) > 0) {
      return fail("locked");
    }
    const current = parseDeskPin(args.currentPin);
    if (!current) return fail("invalid");
    const match = await pinMatches(
      current,
      existing.salt,
      existing.hash,
      existing.iterations,
    );
    if (!match) {
      return fail(await registerFailure(ctx, existing, now));
    }
    await ctx.db.delete(existing._id);
    return ok();
  },
});

export const verify = mutation({
  args: { pin: v.string() },
  returns: pinResult,
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const existing = await pinRowForUser(ctx, userId);
    if (!existing) return fail("not_set");
    const now = Date.now();
    if (pinLockRemainingMs(existing.lockedUntil, now) > 0) {
      return fail("locked");
    }
    const pin = parseDeskPin(args.pin);
    if (!pin) return fail("invalid");
    const match = await pinMatches(
      pin,
      existing.salt,
      existing.hash,
      existing.iterations,
    );
    if (!match) {
      return fail(await registerFailure(ctx, existing, now));
    }
    await registerSuccess(ctx, existing);
    return ok();
  },
});
