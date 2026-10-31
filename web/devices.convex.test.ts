/**
 * Device rename (#26): owner-only, trim, empty → "Pebble".
 * Run with: npx vitest run devices.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test, vi } from "vitest";
import { api, internal } from "./convex/_generated/api";
import schema from "./convex/schema";
import { normalizeDeviceName } from "./convex/devices";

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
    return { ownerId, otherId, deviceId };
  });
}

test("normalizeDeviceName trims and falls back to Pebble", () => {
  expect(normalizeDeviceName("  Porch pebble  ")).toBe("Porch pebble");
  expect(normalizeDeviceName("")).toBe("Pebble");
  expect(normalizeDeviceName("   ")).toBe("Pebble");
});

test("owner can rename; list shows the new name", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerAndOther(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const result = await asOwner.mutation(api.devices.rename, {
    deviceId,
    name: "  Backpack pebble  ",
  });
  expect(result.name).toBe("Backpack pebble");

  const listed = await asOwner.query(api.devices.list, {});
  expect(listed).toHaveLength(1);
  expect(listed[0]?.name).toBe("Backpack pebble");
});

test("empty rename falls back to Pebble", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerAndOther(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  const result = await asOwner.mutation(api.devices.rename, {
    deviceId,
    name: "   ",
  });
  expect(result.name).toBe("Pebble");

  const row = await t.run(async (ctx) => ctx.db.get(deviceId));
  expect(row?.name).toBe("Pebble");
});

test("firmware version is stored on utter/check and listed for the owner", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId } = await seedOwnerAndOther(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await t.mutation(internal.deviceInternal.recordFirmwareVersion, {
    deviceId,
    version: 27,
  });
  const listed = await asOwner.query(api.devices.list, {});
  expect(listed[0]?.firmwareVersion).toBe(27);
  expect(listed[0]?.firmwareSeenAt).toBeGreaterThan(0);

  await t.mutation(internal.deviceInternal.recordFirmwareVersion, {
    deviceId,
    version: 27,
  });
  const again = await asOwner.query(api.devices.list, {});
  expect(again[0]?.firmwareSeenAt).toBe(listed[0]?.firmwareSeenAt);

  vi.useFakeTimers();
  await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId,
    wantNew: true,
    userText: "hi",
    reply: "hello",
    nameNote: null,
    firmwareVersion: 28,
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();
  const afterUtter = await asOwner.query(api.devices.list, {});
  expect(afterUtter[0]?.firmwareVersion).toBe(28);

  await t.run(async (ctx) => {
    const storageId = await ctx.storage.store(new Blob(["firmware-bin"]));
    await ctx.db.insert("firmware", {
      version: 29,
      sha256: "a".repeat(64),
      size: 200_000,
      storageId,
      publishedAt: Date.now(),
    });
  });
  const published = await asOwner.query(api.firmware.publishedVersion, {});
  expect(published?.version).toBe(29);
  const asOther = t.withIdentity(identity(String(otherId)));
  expect((await asOther.query(api.firmware.publishedVersion, {}))?.version).toBe(
    29,
  );
  expect(await t.query(api.firmware.publishedVersion, {})).toBeNull();
});

test("other users and anonymous cannot rename", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId } = await seedOwnerAndOther(t);

  await expect(
    t.withIdentity(identity(String(otherId))).mutation(api.devices.rename, {
      deviceId,
      name: "Nope",
    }),
  ).rejects.toThrow(/Device not found/);

  await expect(
    t.mutation(api.devices.rename, { deviceId, name: "Nope" }),
  ).rejects.toThrow(/Not signed in/);

  const still = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.devices.list, {});
  expect(still[0]?.name).toBe("Kitchen");
});

test("owner can delete a pebble; its data is purged and others cannot delete", async () => {
  vi.useFakeTimers();
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId } = await seedOwnerAndOther(t);
  await t.run(async (ctx) => {
    await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      systemPrompt: "x",
      voiceId: "eve",
      paused: false,
    });
    const threadId = await ctx.db.insert("threads", { deviceId, startedAt: 1 });
    await ctx.db.insert("messages", {
      deviceId,
      threadId,
      role: "user",
      text: "hi",
      createdAt: 1,
    });
    await ctx.db.insert("memories", {
      deviceId,
      text: "likes owls",
      source: "parent",
      createdAt: 1,
    });
  });

  await expect(
    t.withIdentity(identity(String(otherId))).mutation(api.devices.remove, { deviceId }),
  ).rejects.toThrow("Device not found");
  await expect(t.mutation(api.devices.remove, { deviceId })).rejects.toThrow("Not signed in");

  const asOwner = t.withIdentity(identity(String(ownerId)));
  await asOwner.mutation(api.devices.remove, { deviceId });
  expect(await asOwner.query(api.devices.list, {})).toEqual([]);

  await t.finishAllScheduledFunctions(vi.runAllTimers);
  const left = await t.run(async (ctx) => ({
    settings: await ctx.db.query("settings").collect(),
    threads: await ctx.db.query("threads").collect(),
    messages: await ctx.db.query("messages").collect(),
    memories: await ctx.db.query("memories").collect(),
  }));
  expect(left).toEqual({ settings: [], threads: [], messages: [], memories: [] });
  vi.useRealTimers();
});
