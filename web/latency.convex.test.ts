/**
 * #89 admin response timer: store only when toggle on; owner-only list.
 * Run with: npx vitest run latency.convex.test.ts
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
    const settingsId = await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused: false,
      autoPauseOnFlag: false,
      responseTimer: false,
    });
    return { ownerId, otherId, deviceId, settingsId };
  });
}

test("create writes responseTimer false", async () => {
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
  expect(settings?.responseTimer).toBe(false);
});

test("parent Save persists the admin response timer toggle", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.settings.update, {
    deviceId,
    childName: "",
    systemPrompt: "be kind",
    voiceId: "eve",
    paused: false,
    responseTimer: true,
  });
  const on = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(on?.responseTimer).toBe(true);

  await asOwner.mutation(api.settings.update, {
    deviceId,
    childName: "",
    systemPrompt: "be kind",
    voiceId: "eve",
    paused: false,
    responseTimer: false,
  });
  const off = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(off?.responseTimer).toBe(false);
});

test("recordSample no-ops when the toggle is off", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);

  const id = await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "device",
    tFirstAudioMs: 900,
    firmwareVersion: 29,
  });
  expect(id).toBeNull();

  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toEqual([]);
});

test("recordSample stores device and server rows when toggle is on", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, settingsId } = await seedOwnerDevice(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: true });
  });

  const deviceRow = await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "device",
    tFirstAudioMs: 910,
    tMetaMs: 180,
    tFirstDeltaMs: 400,
    tRecordMs: 1500,
    firmwareVersion: 30,
  });
  const serverRow = await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "server",
    tFirstAudioMs: 842,
    tMetaMs: 12,
    firmwareVersion: 29,
  });
  expect(deviceRow).toBeTruthy();
  expect(serverRow).toBeTruthy();

  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toHaveLength(2);
  expect(listed[0]?.source).toBe("server");
  expect(listed[0]?.tFirstAudioMs).toBe(842);
  expect(listed[1]?.source).toBe("device");
  expect(listed[1]?.tFirstAudioMs).toBe(910);
  expect(listed[1]?.tMetaMs).toBeUndefined();
  expect(listed[1]?.tFirstDeltaMs).toBeUndefined();
  expect(listed[1]?.tRecordMs).toBeUndefined();
  expect(listed[1]?.firmwareVersion).toBe(30);
});

test("other users cannot read latency samples", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId, settingsId } = await seedOwnerDevice(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: true });
  });
  await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "server",
    tFirstAudioMs: 500,
  });

  const asOther = await t
    .withIdentity(identity(String(otherId)))
    .query(api.latency.listRecent, { deviceId });
  expect(asOther).toEqual([]);

  const asOwner = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(asOwner).toHaveLength(1);
});

test("recordSample refuses after the toggle is turned off", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, settingsId } = await seedOwnerDevice(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: true });
  });
  await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "server",
    tFirstAudioMs: 100,
  });
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: false });
  });
  const refused = await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "server",
    tFirstAudioMs: 200,
  });
  expect(refused).toBeNull();
  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toHaveLength(1);
  expect(listed[0]?.tFirstAudioMs).toBe(100);
});
