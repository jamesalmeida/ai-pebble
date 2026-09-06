/**
 * Settings brightness + volume (#58): clamp on write, owner-only.
 * Run with: npx vitest run settings.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test } from "vitest";
import { api } from "./convex/_generated/api";
import type { Id } from "./convex/_generated/dataModel";
import schema from "./convex/schema";
import { BRT_DEFAULT, BRT_MIN, VOL_DEFAULT, VOL_MAX } from "./convex/deviceLevels";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

async function seedOwnerDevice(t: ReturnType<typeof convexTest>) {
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
      tokenHash: "hash-kitchen",
      createdAt: Date.now(),
    });
    await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
    });
    return { ownerId, otherId, deviceId };
  });
}

function baseUpdate(deviceId: Id<"devices">) {
  return {
    deviceId,
    childName: "",
    systemPrompt: "be kind",
    voiceId: "eve",
    paused: false,
  };
}

test("create writes brightness 70 and volume 80", async () => {
  const t = convexTest(schema, modules);
  const ownerId = await t.run(async (ctx) =>
    ctx.db.insert("users", { email: "owner@example.test" }),
  );
  const asOwner = t.withIdentity(identity(String(ownerId)));
  const created = await asOwner.mutation(api.devices.create, {
    name: "Backpack",
  });
  const settings = await asOwner.query(api.settings.getForDevice, {
    deviceId: created.deviceId,
  });
  expect(settings?.brightness).toBe(BRT_DEFAULT);
  expect(settings?.volume).toBe(VOL_DEFAULT);
});

test("parent Save clamps brightness and volume; omit backfills defaults", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const omitted = await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
  });
  expect(omitted.brightness).toBe(BRT_DEFAULT);
  expect(omitted.volume).toBe(VOL_DEFAULT);

  const clamped = await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    brightness: 3,
    volume: 140,
  });
  expect(clamped.brightness).toBe(BRT_MIN);
  expect(clamped.volume).toBe(VOL_MAX);

  const saved = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(saved?.brightness).toBe(BRT_MIN);
  expect(saved?.volume).toBe(VOL_MAX);

  const keep = await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
  });
  expect(keep.brightness).toBe(BRT_MIN);
  expect(keep.volume).toBe(VOL_MAX);
});

test("other users cannot write brightness or volume", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId } = await seedOwnerDevice(t);
  await t.withIdentity(identity(String(ownerId))).mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    brightness: 40,
    volume: 50,
  });

  await expect(
    t.withIdentity(identity(String(otherId))).mutation(api.settings.update, {
      ...baseUpdate(deviceId),
      brightness: 90,
      volume: 20,
    }),
  ).rejects.toThrow(/Device not found/);

  const row = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.settings.getForDevice, { deviceId });
  expect(row?.brightness).toBe(40);
  expect(row?.volume).toBe(50);
});
