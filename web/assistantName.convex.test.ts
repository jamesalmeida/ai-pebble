/**
 * Assistant name (#5): per-device settings + speech set/reject.
 * Run with: npx vitest run assistantName.convex.test.ts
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
    const kitchenSettings = await ctx.db.insert("settings", {
      deviceId: kitchenId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    const porchSettings = await ctx.db.insert("settings", {
      deviceId: porchId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    return {
      ownerId,
      otherId,
      kitchenId,
      porchId,
      kitchenSettings,
      porchSettings,
    };
  });
}

test("kid rename patches this device only and does not flag", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId, porchId, kitchenSettings, porchSettings } =
    await seedTwoDevices(t);

  const result = await t.mutation(
    internal.deviceInternal.applyAssistantNameFromSpeech,
    { deviceId: kitchenId, name: "Noodle" },
  );
  expect(result.ok).toBe(true);
  expect(result.assistantName).toBe("Noodle");
  expect(result.flag).toBe(false);
  expect(result.note).toMatch(/Noodle/);

  const kitchen = await t.run(async (ctx) => ctx.db.get(kitchenSettings));
  const porch = await t.run(async (ctx) => ctx.db.get(porchSettings));
  expect(kitchen?.assistantName).toBe("Noodle");
  expect(porch?.assistantName).toBeUndefined();
  expect(await t.run(async (ctx) => ctx.db.get(porchId))).toBeTruthy();
});

test("blocked kid name does not write and asks for a parent flag", async () => {
  const t = convexTest(schema, modules);
  const { kitchenId, kitchenSettings } = await seedTwoDevices(t);

  await t.run(async (ctx) => {
    await ctx.db.patch(kitchenSettings, { assistantName: "Sparkle" });
  });

  const result = await t.mutation(
    internal.deviceInternal.applyAssistantNameFromSpeech,
    { deviceId: kitchenId, name: "stupid" },
  );
  expect(result.ok).toBe(false);
  expect(result.flag).toBe(true);
  expect(result.reason).toBe("blocked");
  expect(result.assistantName).toBe("Sparkle");

  const row = await t.run(async (ctx) => ctx.db.get(kitchenSettings));
  expect(row?.assistantName).toBe("Sparkle");
});

test("parent Save sets and clears assistantName; other user cannot", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, kitchenId } = await seedTwoDevices(t);

  const asOwner = t.withIdentity(identity(String(ownerId)));
  const saved = await asOwner.mutation(api.settings.update, {
    deviceId: kitchenId,
    childName: "",
    assistantName: "  Noodle  ",
    systemPrompt: "be kind",
    voiceId: "eve",
    paused: false,
  });
  expect(saved.assistantName).toBe("Noodle");

  const afterSet = await asOwner.query(api.settings.getForDevice, {
    deviceId: kitchenId,
  });
  expect(afterSet?.assistantName).toBe("Noodle");

  const cleared = await asOwner.mutation(api.settings.update, {
    deviceId: kitchenId,
    childName: "",
    assistantName: "   ",
    systemPrompt: "be kind",
    voiceId: "eve",
    paused: false,
  });
  expect(cleared.assistantName).toBe("");
  const afterClear = await asOwner.query(api.settings.getForDevice, {
    deviceId: kitchenId,
  });
  expect(afterClear?.assistantName).toBe("");

  await expect(
    t.withIdentity(identity(String(otherId))).mutation(api.settings.update, {
      deviceId: kitchenId,
      childName: "",
      assistantName: "Nope",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
    }),
  ).rejects.toThrow(/Device not found/);
});
