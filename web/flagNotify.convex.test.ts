/**
 * Flag email claim / debounce (#55), via convex-test.
 * Run with: npx vitest run flagNotify.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test, vi } from "vitest";
import { api, internal } from "./convex/_generated/api";
import schema from "./convex/schema";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

async function seedOwnerAndOther(t: ReturnType<typeof convexTest>) {
  return await t.run(async (ctx) => {
    const ownerId = await ctx.db.insert("users", {
      email: "owner@example.test",
    });
    const otherId = await ctx.db.insert("users", {
      email: "other@example.test",
    });
    const deviceId = await ctx.db.insert("devices", {
      ownerUserId: ownerId,
      name: "Kitchen",
      tokenHash: "hash",
      createdAt: Date.now(),
    });
    const settingsId = await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    const threadId = await ctx.db.insert("threads", {
      deviceId,
      startedAt: Date.now(),
    });
    return { ownerId, otherId, deviceId, settingsId, threadId };
  });
}

test("claim emails the owner once per thread and debounce bursts", async () => {
  const t = convexTest(schema, modules);
  const { deviceId, threadId } = await seedOwnerAndOther(t);

  const first = await t.mutation(internal.flagNotify.claim, {
    deviceId,
    threadId,
    reason: "passwords",
    severity: "medium",
  });
  expect(first?.to).toBe("owner@example.test");
  expect(first?.deviceName).toBe("Kitchen");
  expect(first?.deskUrl).toContain(
    `device=${encodeURIComponent(deviceId)}`,
  );

  const sameThread = await t.mutation(internal.flagNotify.claim, {
    deviceId,
    threadId,
    reason: "passwords",
    severity: "high",
  });
  expect(sameThread).toBeNull();

  const otherThreadId = await t.run(async (ctx) => {
    return await ctx.db.insert("threads", {
      deviceId,
      startedAt: Date.now(),
    });
  });
  const burst = await t.mutation(internal.flagNotify.claim, {
    deviceId,
    threadId: otherThreadId,
    reason: "strangers",
    severity: "high",
  });
  expect(burst).toBeNull();
});

test("claim skips a user without an email", async () => {
  const t = convexTest(schema, modules);
  const { deviceId, threadId, ownerId } = await seedOwnerAndOther(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(ownerId, { email: "" });
  });
  const claimed = await t.mutation(internal.flagNotify.claim, {
    deviceId,
    threadId,
    reason: "passwords",
    severity: "medium",
  });
  expect(claimed).toBeNull();
});

test("markFlagsSeen clears debounce so the next flag can notify", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, threadId } = await seedOwnerAndOther(t);

  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "Ask a grown-up.",
    flagged: true,
    flagReason: "passwords",
    flagSeverity: "medium",
  });
  expect(
    await t.mutation(internal.flagNotify.claim, {
      deviceId,
      threadId,
      reason: "passwords",
      severity: "medium",
    }),
  ).not.toBeNull();

  await t
    .withIdentity(identity(String(ownerId)))
    .mutation(api.messages.markFlagsSeen, { deviceId });

  expect(
    await t.mutation(internal.flagNotify.claim, {
      deviceId,
      threadId,
      reason: "passwords",
      severity: "medium",
    }),
  ).not.toBeNull();
});

test("persistUtterTurn schedules notify; unset Resend is a no-op", async () => {
  const t = convexTest(schema, modules);
  const { deviceId } = await seedOwnerAndOther(t);

  vi.useFakeTimers();
  const threadId = await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId,
    wantNew: true,
    userText: "what's a password?",
    reply: "Ask a grown-up.",
    nameNote: null,
    flagged: true,
    flagReason: "passwords",
    flagSeverity: "medium",
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();

  const notifies = await t.run(async (ctx) => {
    return await ctx.db
      .query("flagNotifies")
      .withIndex("by_thread", (q) => q.eq("threadId", threadId))
      .collect();
  });
  // Env unset → action logs and does not claim, so deploy stays safe.
  expect(notifies).toEqual([]);
});
