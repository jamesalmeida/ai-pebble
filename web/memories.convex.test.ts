/**
 * AI memory (#7 / #56): per-device facts, 2k char budget, parent add/list/delete,
 * speech remember + forget (one fact, never all).
 * Run with: npx vitest run memories.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test } from "vitest";
import { api, internal } from "./convex/_generated/api";
import type { Id } from "./convex/_generated/dataModel";
import schema from "./convex/schema";
import { MEMORY_TOTAL_BUDGET, memoryFactsInstruction } from "./convex/memory";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

async function factsFor(
  t: ReturnType<typeof convexTest>,
  deviceId: Id<"devices">,
): Promise<string[]> {
  const context = await t.query(internal.deviceInternal.utterContext, {
    deviceId,
    wantNew: true,
  });
  return context.memoryFacts;
}

async function seedTwoDevices(t: ReturnType<typeof convexTest>) {
  return await t.run(async (ctx) => {
    const ownerId = await ctx.db.insert("users", {
      email: "owner@example.test",
    });
    const otherId = await ctx.db.insert("users", {
      email: "other@example.test",
    });
    const kitchenId = await ctx.db.insert("devices", {
      ownerUserId: ownerId,
      name: "Kitchen",
      tokenHash: "hash-kitchen",
      createdAt: Date.now(),
    });
    const porchId = await ctx.db.insert("devices", {
      ownerUserId: ownerId,
      name: "Porch",
      tokenHash: "hash-porch",
      createdAt: Date.now(),
    });
    await ctx.db.insert("settings", {
      deviceId: kitchenId,
      childName: "Sam",
      assistantName: "Ara",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    await ctx.db.insert("settings", {
      deviceId: porchId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    return { ownerId, otherId, kitchenId, porchId };
  });
}

test("remember writes a fact that later utterContext injects", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId, porchId } = await seedTwoDevices(t);

  const result = await t.mutation(
    internal.deviceInternal.applyRememberFromSpeech,
    { deviceId: kitchenId, fact: "Sister's name is Ruby" },
  );
  expect(result.ok).toBe(true);
  expect(result.text).toBe("Sister's name is Ruby");
  expect(result.already).toBe(false);
  expect(result.note).toMatch(/Ruby/);

  const kitchenFacts = await factsFor(t, kitchenId);
  expect(kitchenFacts).toEqual(["Sister's name is Ruby"]);
  expect(memoryFactsInstruction(kitchenFacts)).toMatch(/Sister's name is Ruby/);

  const porchFacts = await factsFor(t, porchId);
  expect(porchFacts).toEqual([]);
});

test("kid own-name and assistant-name facts are not stored", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);

  const child = await t.mutation(
    internal.deviceInternal.applyRememberFromSpeech,
    { deviceId: kitchenId, fact: "my name is Sam" },
  );
  expect(child.ok).toBe(false);
  expect(child.reason).toBe("child_name");
  expect(child.flag).toBe(false);

  const friend = await t.mutation(
    internal.deviceInternal.applyRememberFromSpeech,
    { deviceId: kitchenId, fact: "your name is Noodle" },
  );
  expect(friend.ok).toBe(false);
  expect(friend.reason).toBe("assistant_name");

  const facts = await factsFor(t, kitchenId);
  expect(facts).toEqual([]);
});

test("disallowed fact is not stored and asks for a parent flag", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);

  const result = await t.mutation(
    internal.deviceInternal.applyRememberFromSpeech,
    { deviceId: kitchenId, fact: "my password is hunter2" },
  );
  expect(result.ok).toBe(false);
  expect(result.flag).toBe(true);
  expect(result.flagReason).toBe("passwords");

  expect(
    await factsFor(t, kitchenId),
  ).toEqual([]);
});

test("over-budget remember refuses and keeps the oldest fact", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);

  const chunk = "a".repeat(190);
  const stored: string[] = [];
  for (let i = 0; i < 10; i++) {
    const fact = `${chunk}${i}`;
    const saved = await t.mutation(
      internal.deviceInternal.applyRememberFromSpeech,
      { deviceId: kitchenId, fact },
    );
    expect(saved.ok).toBe(true);
    stored.push(fact);
  }

  const over = await t.mutation(
    internal.deviceInternal.applyRememberFromSpeech,
    { deviceId: kitchenId, fact: "b".repeat(120) },
  );
  expect(over.ok).toBe(false);
  expect(over.reason).toBe("budget");

  const facts = await factsFor(t, kitchenId);
  expect(facts).toEqual(stored);
  expect(facts.join("").length).toBeLessThanOrEqual(MEMORY_TOTAL_BUDGET);
});

test("duplicate remember does not insert a second row", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);

  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "likes the color blue",
  });
  const again = await t.mutation(
    internal.deviceInternal.applyRememberFromSpeech,
    { deviceId: kitchenId, fact: "likes the color blue" },
  );
  expect(again.ok).toBe(true);
  expect(again.already).toBe(true);

  const facts = await factsFor(t, kitchenId);
  expect(facts).toEqual(["likes the color blue"]);
});

test("owner can list and delete; other user cannot", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, kitchenId } = await seedTwoDevices(t);

  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "Sister's name is Ruby",
  });
  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "has a dog named Spot",
  });

  const asOwner = t.withIdentity(identity(String(ownerId)));
  const listed = await asOwner.query(api.memories.listForDevice, {
    deviceId: kitchenId,
  });
  expect(listed.memories).toHaveLength(2);
  expect(listed.usedChars).toBeGreaterThan(0);

  const asOther = t.withIdentity(identity(String(otherId)));
  expect(
    await asOther.query(api.memories.listForDevice, { deviceId: kitchenId }),
  ).toEqual({ memories: [], usedChars: 0 });

  await expect(
    asOther.mutation(api.memories.remove, {
      deviceId: kitchenId,
      memoryId: listed.memories[0]!._id,
    }),
  ).rejects.toThrow(/Device not found/);

  await asOwner.mutation(api.memories.remove, {
    deviceId: kitchenId,
    memoryId: listed.memories.find((m) => m.text.includes("Ruby"))!._id,
  });
  const afterDelete = await asOwner.query(api.memories.listForDevice, {
    deviceId: kitchenId,
  });
  expect(afterDelete.memories.map((m) => m.text)).toEqual([
    "has a dog named Spot",
  ]);

  const cleared = await asOwner.mutation(api.memories.clear, {
    deviceId: kitchenId,
  });
  expect(cleared.deleted).toBe(1);
  expect(
    await asOwner.query(api.memories.listForDevice, { deviceId: kitchenId }),
  ).toEqual({ memories: [], usedChars: 0 });
  expect(
    await factsFor(t, kitchenId),
  ).toEqual([]);
});

test("owner can add a parent fact; other user cannot", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, kitchenId } = await seedTwoDevices(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));
  const asOther = t.withIdentity(identity(String(otherId)));

  const added = await asOwner.mutation(api.memories.add, {
    deviceId: kitchenId,
    text: "Loves Saturday pancakes",
  });
  expect(added).toEqual({ ok: true, reason: null, already: false });

  const listed = await asOwner.query(api.memories.listForDevice, {
    deviceId: kitchenId,
  });
  expect(listed.memories).toHaveLength(1);
  expect(listed.memories[0]!.text).toBe("Loves Saturday pancakes");
  expect(listed.memories[0]!.source).toBe("parent");
  expect(listed.usedChars).toBe("Loves Saturday pancakes".length);

  await expect(
    asOther.mutation(api.memories.add, {
      deviceId: kitchenId,
      text: "Should not land",
    }),
  ).rejects.toThrow(/Device not found/);

  const again = await asOwner.mutation(api.memories.add, {
    deviceId: kitchenId,
    text: "Loves Saturday pancakes",
  });
  expect(again.already).toBe(true);
  expect(
    (
      await asOwner.query(api.memories.listForDevice, { deviceId: kitchenId })
    ).memories,
  ).toHaveLength(1);
});

test("parent add shares the 2k budget and safety checks", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, kitchenId } = await seedTwoDevices(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const chunk = "a".repeat(190);
  for (let i = 0; i < 10; i++) {
    const saved = await asOwner.mutation(api.memories.add, {
      deviceId: kitchenId,
      text: `${chunk}${i}`,
    });
    expect(saved.ok).toBe(true);
  }
  const over = await asOwner.mutation(api.memories.add, {
    deviceId: kitchenId,
    text: "b".repeat(120),
  });
  expect(over).toEqual({ ok: false, reason: "budget", already: false });

  const blocked = await asOwner.mutation(api.memories.add, {
    deviceId: kitchenId,
    text: "my password is hunter2",
  });
  expect(blocked.ok).toBe(false);
  expect(blocked.reason).toBe("blocked");
});

test("speech forget drops last or matching fact, never all", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);

  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "Sister's name is Ruby",
  });
  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "has a dog named Spot",
  });
  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "favorite color is green",
  });

  const last = await t.mutation(internal.deviceInternal.applyForgetFromSpeech, {
    deviceId: kitchenId,
    topic: "that",
  });
  expect(last.ok).toBe(true);
  expect(last.text).toBe("favorite color is green");
  expect(last.note).toMatch(/Forgot:/);

  const byTopic = await t.mutation(
    internal.deviceInternal.applyForgetFromSpeech,
    { deviceId: kitchenId, topic: "Ruby" },
  );
  expect(byTopic.ok).toBe(true);
  expect(byTopic.text).toBe("Sister's name is Ruby");

  const leftover = await factsFor(t, kitchenId);
  expect(leftover).toEqual(["has a dog named Spot"]);

  const all = await t.mutation(internal.deviceInternal.applyForgetFromSpeech, {
    deviceId: kitchenId,
    topic: "everything",
  });
  expect(all.ok).toBe(false);
  expect(all.reason).toBe("all_refused");
  expect(
    await factsFor(t, kitchenId),
  ).toEqual(["has a dog named Spot"]);

  const miss = await t.mutation(internal.deviceInternal.applyForgetFromSpeech, {
    deviceId: kitchenId,
    topic: "unicorn",
  });
  expect(miss.ok).toBe(false);
  expect(miss.reason).toBe("not_found");
});

test("speech forget on empty list does not invent a delete", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);
  const empty = await t.mutation(internal.deviceInternal.applyForgetFromSpeech, {
    deviceId: kitchenId,
    topic: "",
  });
  expect(empty.ok).toBe(false);
  expect(empty.reason).toBe("empty");
});

test("paused settings stay independent of stored memories", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);

  await t.mutation(internal.deviceInternal.applyRememberFromSpeech, {
    deviceId: kitchenId,
    fact: "favorite color is green",
  });
  await t.run(async (ctx) => {
    const settings = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", kitchenId))
      .unique();
    expect(settings).toBeTruthy();
    await ctx.db.patch(settings!._id, { paused: true });
  });

  const facts = await factsFor(t, kitchenId);
  expect(facts).toEqual(["favorite color is green"]);
  const settings = await t.run(async (ctx) =>
    ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", kitchenId))
      .unique(),
  );
  expect(settings?.paused).toBe(true);
});

test("utterContext recaps today's open thread unless a new thread is asked for", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId } = await seedTwoDevices(t);
  await t.run(async (ctx) => {
    const now = Date.now();
    const threadId = await ctx.db.insert("threads", {
      deviceId: kitchenId,
      startedAt: now,
    });
    await ctx.db.insert("messages", {
      deviceId: kitchenId,
      threadId,
      role: "user",
      text: "what is 2 + 2?",
      createdAt: now,
    });
    await ctx.db.insert("messages", {
      deviceId: kitchenId,
      threadId,
      role: "assistant",
      text: "2 + 2 = 4.",
      createdAt: now + 1,
    });
  });
  const cont = await t.query(internal.deviceInternal.utterContext, {
    deviceId: kitchenId,
    wantNew: false,
  });
  expect(cont.history).toEqual([
    { role: "user", text: "what is 2 + 2?" },
    { role: "assistant", text: "2 + 2 = 4." },
  ]);
  const fresh = await t.query(internal.deviceInternal.utterContext, {
    deviceId: kitchenId,
    wantNew: true,
  });
  expect(fresh.history).toEqual([]);
});
