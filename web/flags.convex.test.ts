/**
 * Owner-only flag visibility + auto-pause, via convex-test.
 * Run with: npx vitest run flags.convex.test.ts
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

test("owner sees flagged history; other user sees none", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId, threadId } = await seedOwnerAndOther(t);

  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "user",
    text: "what's a password?",
    flagged: true,
    flagReason: "passwords",
    flagSeverity: "medium",
  });
  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "Ask a grown-up.",
    flagged: true,
    flagReason: "passwords",
    flagSeverity: "medium",
  });

  const asOwner = t.withIdentity(identity(String(ownerId)));
  const history = await asOwner.query(api.messages.listHistory, { deviceId });
  expect(history.unreadFlagCount).toBe(1);
  expect(history.threads[0]?.flagged).toBe(true);
  expect(history.threads[0]?.messages.some((m) => m.flagged)).toBe(true);

  expect(await asOwner.query(api.messages.unreadFlagCount, { deviceId })).toBe(
    1,
  );

  const asOther = t.withIdentity(identity(String(otherId)));
  const hidden = await asOther.query(api.messages.listHistory, { deviceId });
  expect(hidden.unreadFlagCount).toBe(0);
  expect(hidden.threads).toEqual([]);
  expect(await asOther.query(api.messages.unreadFlagCount, { deviceId })).toBe(
    0,
  );

  const anon = await t.query(api.messages.listHistory, { deviceId });
  expect(anon.unreadFlagCount).toBe(0);
  expect(anon.threads).toEqual([]);
});

test("markFlagsSeen is owner-only and clears the unread badge", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId, threadId } = await seedOwnerAndOther(t);

  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "Ask a grown-up.",
    flagged: true,
    flagReason: "passwords",
    flagSeverity: "medium",
  });

  await expect(
    t
      .withIdentity(identity(String(otherId)))
      .mutation(api.messages.markFlagsSeen, { deviceId }),
  ).rejects.toThrow(/Device not found/);

  const result = await t
    .withIdentity(identity(String(ownerId)))
    .mutation(api.messages.markFlagsSeen, { deviceId });
  expect(result.marked).toBe(1);

  expect(
    await t
      .withIdentity(identity(String(ownerId)))
      .query(api.messages.unreadFlagCount, { deviceId }),
  ).toBe(0);
});

test("persistUtterTurn writes user, optional name note, and assistant", async () => {
  const t = convexTest(schema, modules);
  const { deviceId } = await seedOwnerAndOther(t);

  vi.useFakeTimers();
  const threadId = await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId,
    wantNew: true,
    userText: "hi",
    reply: "hello",
    nameNote: "Kid asked to be called Sam.",
    flagged: true,
    flagReason: "passwords",
    flagSeverity: "medium",
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();

  const rows = await t.run(async (ctx) => {
    return await ctx.db
      .query("messages")
      .withIndex("by_thread", (q) => q.eq("threadId", threadId))
      .collect();
  });
  expect(rows.map((m) => m.role)).toEqual(["user", "system", "assistant"]);
  expect(rows[0]?.flagged).toBe(true);
  expect(rows[2]?.flagged).toBe(true);
});

test("utter stream store push/takeAfter/cleanup", async () => {
  const t = convexTest(schema, modules);
  const requestId = "stream-test-1";
  await t.mutation(internal.utterStreamStore.open, { requestId });
  const hello = new TextEncoder().encode("hi");
  await t.mutation(internal.utterStreamStore.push, {
    requestId,
    seq: 0,
    type: 3,
    payload: hello.buffer.slice(
      hello.byteOffset,
      hello.byteOffset + hello.byteLength,
    ),
  });
  const batch = await t.query(internal.utterStreamStore.takeAfter, {
    requestId,
    afterSeq: -1,
  });
  expect(batch).toHaveLength(1);
  expect(batch[0]?.type).toBe(3);
  expect(batch[0]?.seq).toBe(0);

  await t.mutation(internal.utterStreamStore.finish, {
    requestId,
    status: "done",
  });
  await t.mutation(internal.utterStreamStore.cleanup, { requestId });
  expect(
    await t.query(internal.utterStreamStore.getStatus, { requestId }),
  ).toBeNull();
});

test("auto-pause on flag is off by default and optional", async () => {
  const t = convexTest(schema, modules);
  const { deviceId, settingsId } = await seedOwnerAndOther(t);

  const off = await t.mutation(internal.deviceInternal.applyFlagFromSpeech, {
    deviceId,
    reason: "passwords",
    severity: "medium",
  });
  expect(off.paused).toBe(false);
  const still = await t.run(async (ctx) => ctx.db.get(settingsId));
  expect(still?.paused).toBe(false);

  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { autoPauseOnFlag: true });
  });
  const on = await t.mutation(internal.deviceInternal.applyFlagFromSpeech, {
    deviceId,
    reason: "passwords",
    severity: "medium",
  });
  expect(on.paused).toBe(true);
  const paused = await t.run(async (ctx) => ctx.db.get(settingsId));
  expect(paused?.paused).toBe(true);
});
