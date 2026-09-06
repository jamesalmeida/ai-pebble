/**
 * History thread titles (#38): optional threads.title, first-write-wins.
 * Run with: npx vitest run threadTitle.convex.test.ts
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

async function seedOwnerAndThread(t: ReturnType<typeof convexTest>) {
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
    const threadId = await ctx.db.insert("threads", {
      deviceId,
      startedAt: Date.now(),
    });
    return { ownerId, otherId, deviceId, threadId };
  });
}

test("untitled threads still list with timestamp only", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, threadId } = await seedOwnerAndThread(t);

  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "user",
    text: "tell me a dinosaur story",
  });
  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "Once there was a tiny t-rex.",
  });

  const history = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.messages.listHistory, { deviceId });
  expect(history.threads).toHaveLength(1);
  expect(history.threads[0]?.title).toBeUndefined();
  expect(history.threads[0]?.startedAt).toBeTypeOf("number");
});

test("setTitleIfEmpty writes once and listHistory returns it", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, threadId } = await seedOwnerAndThread(t);

  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "user",
    text: "what is two plus two?",
  });
  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "2 + 2 = 4",
  });

  const first = await t.mutation(internal.deviceInternal.setTitleIfEmpty, {
    threadId,
    title: "adding two plus two",
  });
  expect(first).toBe(true);

  const again = await t.mutation(internal.deviceInternal.setTitleIfEmpty, {
    threadId,
    title: "should not overwrite this",
  });
  expect(again).toBe(false);

  const history = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.messages.listHistory, { deviceId });
  expect(history.threads[0]?.title).toBe("Adding Two Plus Two");
});

test("titleSeed uses first usable turn and reports titled", async () => {
  const t = convexTest(schema, modules);
  const { threadId, deviceId } = await seedOwnerAndThread(t);

  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "user",
    text: "I didn't catch that.",
  });
  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "Hmm, I am not sure. Ask me again?",
  });
  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "user",
    text: "tell me a dinosaur story",
  });
  await t.mutation(internal.deviceInternal.appendMessage, {
    deviceId,
    threadId,
    role: "assistant",
    text: "Once there was a tiny t-rex.",
  });

  const seed = await t.query(internal.deviceInternal.titleSeed, { threadId });
  expect(seed).toEqual({
    titled: false,
    userText: "tell me a dinosaur story",
    assistantText: "Once there was a tiny t-rex.",
  });

  await t.mutation(internal.deviceInternal.setTitleIfEmpty, {
    threadId,
    title: "Dinosaur Story Time",
  });
  expect(await t.query(internal.deviceInternal.titleSeed, { threadId })).toEqual({
    titled: true,
  });
});

test("persistUtterTurn leaves title unset when generation fails soft", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerAndThread(t);

  vi.useFakeTimers();
  const threadId = await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId,
    wantNew: true,
    userText: "tell me a dinosaur story",
    reply: "Once there was a tiny t-rex.",
    nameNote: null,
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();

  const afterJob = await t.run(async (ctx) => ctx.db.get(threadId));
  expect(afterJob?.title).toBeUndefined();

  const history = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.messages.listHistory, { deviceId });
  const row = history.threads.find((th) => th._id === threadId);
  expect(row?.title).toBeUndefined();
  expect(row?.startedAt).toBeTypeOf("number");
});

test("persistUtterTurn does not overwrite an existing title", async () => {
  const t = convexTest(schema, modules);
  const { deviceId } = await seedOwnerAndThread(t);

  vi.useFakeTimers();
  const threadId = await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId,
    wantNew: true,
    userText: "tell me a dinosaur story",
    reply: "Once there was a tiny t-rex.",
    nameNote: null,
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();
  const wrote = await t.mutation(internal.deviceInternal.setTitleIfEmpty, {
    threadId,
    title: "Manual Parent Rename",
  });
  expect(wrote).toBe(true);

  vi.useFakeTimers();
  await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId,
    wantNew: false,
    userText: "another question about space",
    reply: "Rockets go very fast.",
    nameNote: null,
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();

  const thread = await t.run(async (ctx) => ctx.db.get(threadId));
  expect(thread?.title).toBe("Manual Parent Rename");
});
