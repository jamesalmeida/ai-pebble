/**
 * Favorites / desk replay (#67), via convex-test.
 * Run with: npx vitest run favorites.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test } from "vitest";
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

async function seedFavorites(t: ReturnType<typeof convexTest>) {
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
    const porchId = await ctx.db.insert("devices", {
      ownerUserId: ownerId,
      name: "Porch",
      tokenHash: "hash-porch",
      createdAt: 2,
    });
    await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      assistantName: "Ara",
      systemPrompt: "be kind",
      voiceId: "leo",
      paused: false,
      autoPauseOnFlag: false,
    });
    const dragon = await ctx.db.insert("threads", {
      deviceId,
      startedAt: 2_000,
      title: "Dragon story",
    });
    const userMsg = await ctx.db.insert("messages", {
      deviceId,
      threadId: dragon,
      role: "user",
      text: "tell me a dragon story",
      createdAt: 2_100,
    });
    const assistantMsg = await ctx.db.insert("messages", {
      deviceId,
      threadId: dragon,
      role: "assistant",
      text: "Once upon a time a kind dragon.",
      createdAt: 2_200,
    });
    const otherAssistant = await ctx.db.insert("messages", {
      deviceId,
      threadId: dragon,
      role: "assistant",
      text: "The dragon liked soup.",
      createdAt: 2_300,
    });
    const emptyAssistant = await ctx.db.insert("messages", {
      deviceId,
      role: "assistant",
      text: "   ",
      createdAt: 2_400,
    });
    return {
      ownerId,
      otherId,
      deviceId,
      porchId,
      userMsg,
      assistantMsg,
      otherAssistant,
      emptyAssistant,
    };
  });
}

test("owner can star and unstar an assistant reply", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, assistantMsg, otherAssistant } =
    await seedFavorites(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const empty = await asOwner.query(api.favorites.listFavorites, { deviceId });
  expect(empty.favorites).toEqual([]);

  const starred = await asOwner.mutation(api.favorites.setFavorite, {
    messageId: assistantMsg,
    favorited: true,
  });
  expect(starred.favorited).toBe(true);
  expect(starred.favoritedAt).toBeTypeOf("number");

  await asOwner.mutation(api.favorites.setFavorite, {
    messageId: otherAssistant,
    favorited: true,
  });

  const listed = await asOwner.query(api.favorites.listFavorites, { deviceId });
  expect(listed.favorites.map((f) => f.text)).toEqual([
    "The dragon liked soup.",
    "Once upon a time a kind dragon.",
  ]);
  expect(listed.favorites[0]?.threadTitle).toBe("Dragon story");

  const history = await asOwner.query(api.messages.listHistory, { deviceId });
  const inThread = history.threads[0]?.messages.find(
    (m) => m._id === assistantMsg,
  );
  expect(inThread?.favorited).toBe(true);

  const restar = await asOwner.mutation(api.favorites.setFavorite, {
    messageId: assistantMsg,
    favorited: true,
  });
  expect(restar.favoritedAt).toBe(starred.favoritedAt);

  await asOwner.mutation(api.favorites.setFavorite, {
    messageId: assistantMsg,
    favorited: false,
  });
  const after = await asOwner.query(api.favorites.listFavorites, { deviceId });
  expect(after.favorites.map((f) => f._id)).toEqual([otherAssistant]);
});

test("favorites stay on one pebble and refuse user rows", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, porchId, userMsg, assistantMsg } =
    await seedFavorites(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.favorites.setFavorite, {
    messageId: assistantMsg,
    favorited: true,
  });
  const porch = await asOwner.query(api.favorites.listFavorites, {
    deviceId: porchId,
  });
  expect(porch.favorites).toEqual([]);

  await expect(
    asOwner.mutation(api.favorites.setFavorite, {
      messageId: userMsg,
      favorited: true,
    }),
  ).rejects.toThrow("Only assistant replies can be favorited");

  const kitchen = await asOwner.query(api.favorites.listFavorites, {
    deviceId,
  });
  expect(kitchen.favorites).toHaveLength(1);
});

test("favorites are owner-only", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId, assistantMsg } = await seedFavorites(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));
  const asOther = t.withIdentity(identity(String(otherId)));

  await asOwner.mutation(api.favorites.setFavorite, {
    messageId: assistantMsg,
    favorited: true,
  });

  const hidden = await asOther.query(api.favorites.listFavorites, { deviceId });
  expect(hidden.favorites).toEqual([]);

  const anonList = await t.query(api.favorites.listFavorites, { deviceId });
  expect(anonList.favorites).toEqual([]);

  await expect(
    asOther.mutation(api.favorites.setFavorite, {
      messageId: assistantMsg,
      favorited: false,
    }),
  ).rejects.toThrow("Device not found");

  await expect(
    t.mutation(api.favorites.setFavorite, {
      messageId: assistantMsg,
      favorited: true,
    }),
  ).rejects.toThrow("Not signed in");
});

test("replaySource is owner-only assistant text plus device voice", async () => {
  const t = convexTest(schema, modules);
  const {
    ownerId,
    otherId,
    assistantMsg,
    userMsg,
    emptyAssistant,
  } = await seedFavorites(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));
  const asOther = t.withIdentity(identity(String(otherId)));

  expect(
    await asOwner.query(internal.favorites.replaySource, {
      messageId: assistantMsg,
    }),
  ).toEqual({
    text: "Once upon a time a kind dragon.",
    voiceId: "leo",
  });

  expect(
    await asOwner.query(internal.favorites.replaySource, {
      messageId: userMsg,
    }),
  ).toBeNull();

  expect(
    await asOwner.query(internal.favorites.replaySource, {
      messageId: emptyAssistant,
    }),
  ).toBeNull();

  expect(
    await asOther.query(internal.favorites.replaySource, {
      messageId: assistantMsg,
    }),
  ).toBeNull();

  expect(
    await t.query(internal.favorites.replaySource, {
      messageId: assistantMsg,
    }),
  ).toBeNull();
});
