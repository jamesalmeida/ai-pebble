/**
 * Owner-only History search + export (#65), via convex-test.
 * Run with: npx vitest run history.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test } from "vitest";
import { api } from "./convex/_generated/api";
import schema from "./convex/schema";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

async function seedHistory(t: ReturnType<typeof convexTest>) {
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
      createdAt: 1,
    });
    await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      assistantName: "Ara",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    const dragon = await ctx.db.insert("threads", {
      deviceId,
      startedAt: 2_000,
      title: "Dragon story",
    });
    const math = await ctx.db.insert("threads", {
      deviceId,
      startedAt: 4_000,
      title: "Math homework",
    });
    await ctx.db.insert("messages", {
      deviceId,
      threadId: dragon,
      role: "user",
      text: "tell me a dragon story",
      createdAt: 2_100,
    });
    await ctx.db.insert("messages", {
      deviceId,
      threadId: dragon,
      role: "assistant",
      text: "Once upon a time a kind dragon.",
      createdAt: 2_200,
    });
    await ctx.db.insert("messages", {
      deviceId,
      threadId: math,
      role: "user",
      text: "what is 2 + 2",
      createdAt: 4_100,
    });
    await ctx.db.insert("messages", {
      deviceId,
      threadId: math,
      role: "assistant",
      text: "2 + 2 = 4",
      createdAt: 4_200,
    });
    await ctx.db.insert("messages", {
      deviceId,
      role: "user",
      text: "old hello from earlier",
      createdAt: 500,
    });
    return { ownerId, otherId, deviceId, dragon, math };
  });
}

test("listHistory q matches title or message; empty q is the full list", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedHistory(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const all = await asOwner.query(api.messages.listHistory, { deviceId });
  expect(all.threads).toHaveLength(2);
  expect(all.earlier).toHaveLength(1);

  const byTitle = await asOwner.query(api.messages.listHistory, {
    deviceId,
    q: "dragon",
  });
  expect(byTitle.threads.map((th) => th.title)).toEqual(["Dragon story"]);
  expect(byTitle.earlier).toEqual([]);

  const byText = await asOwner.query(api.messages.listHistory, {
    deviceId,
    q: "2 + 2",
  });
  expect(byText.threads.map((th) => th.title)).toEqual(["Math homework"]);

  const earlierHit = await asOwner.query(api.messages.listHistory, {
    deviceId,
    q: "old hello",
  });
  expect(earlierHit.threads).toEqual([]);
  expect(earlierHit.earlier.map((m) => m.text)).toEqual([
    "old hello from earlier",
  ]);
});

test("search and export are owner-only", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId } = await seedHistory(t);

  const hidden = await t
    .withIdentity(identity(String(otherId)))
    .query(api.messages.listHistory, { deviceId, q: "dragon" });
  expect(hidden.threads).toEqual([]);
  expect(hidden.earlier).toEqual([]);

  const anon = await t.query(api.messages.listHistory, {
    deviceId,
    q: "dragon",
  });
  expect(anon.threads).toEqual([]);

  const stolen = await t
    .withIdentity(identity(String(otherId)))
    .query(api.messages.exportHistory, { deviceId });
  expect(stolen.deviceName).toBe("");
  expect(stolen.threads).toEqual([]);

  const owned = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.messages.exportHistory, { deviceId });
  expect(owned.deviceName).toBe("Kitchen");
  expect(owned.friendName).toBe("Ara");
  expect(owned.threads).toHaveLength(2);
  expect(owned.earlier).toHaveLength(1);
});

test("exportHistory optional date range uses listHistory scope", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedHistory(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const monday = await asOwner.query(api.messages.exportHistory, {
    deviceId,
    fromMs: 1_000,
    toMs: 3_000,
  });
  expect(monday.threads.map((th) => th.title)).toEqual(["Dragon story"]);
  expect(monday.earlier).toEqual([]);

  const earlierOnly = await asOwner.query(api.messages.exportHistory, {
    deviceId,
    fromMs: 400,
    toMs: 800,
  });
  expect(earlierOnly.threads).toEqual([]);
  expect(earlierOnly.earlier.map((m) => m.text)).toEqual([
    "old hello from earlier",
  ]);
});

test("a long thread shows its newest messages, oldest of those first", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedHistory(t);
  const total = 45;
  await t.run(async (ctx) => {
    const threadId = await ctx.db.insert("threads", {
      deviceId,
      startedAt: 9_000,
      title: "Long chat",
    });
    for (let i = 1; i <= total; i++) {
      await ctx.db.insert("messages", {
        deviceId,
        threadId,
        role: i % 2 === 1 ? "user" : "assistant",
        text: `message ${i}`,
        createdAt: 9_000 + i,
      });
    }
  });

  const history = await t
    .withIdentity(identity(ownerId))
    .query(api.messages.listHistory, { deviceId });
  const long = history.threads.find((thread) => thread.title === "Long chat");

  expect(long?.messages).toHaveLength(40);
  expect(long?.messages[0].text).toBe("message 6");
  expect(long?.messages.at(-1)?.text).toBe(`message ${total}`);
});
