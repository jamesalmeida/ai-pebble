/**
 * #89 admin response timer: store only when toggle on; owner-only list.
 * POST /v1/latency is the streaming device report path.
 * Run with: npx vitest run latency.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test } from "vitest";
import { api, internal } from "./convex/_generated/api";
import { sha256Hex } from "./convex/lib";
import schema from "./convex/schema";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

const DEVICE_TOKEN = "pb_test_latency_report";

async function seedOwnerDevice(t: ReturnType<typeof convexTest>) {
  const tokenHash = await sha256Hex(DEVICE_TOKEN);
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
      tokenHash,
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

function latencyPost(
  t: ReturnType<typeof convexTest>,
  init: {
    token?: string | null;
    headerMs?: string;
    turnId?: string;
    body?: unknown;
    firmware?: string;
  },
) {
  const headers = new Headers();
  if (init.token !== null) {
    headers.set("Authorization", `Bearer ${init.token ?? DEVICE_TOKEN}`);
  }
  if (init.headerMs !== undefined) {
    headers.set("X-Pebble-T-First-Audio", init.headerMs);
  }
  if (init.turnId !== undefined) {
    headers.set("X-Pebble-Turn-Id", init.turnId);
  }
  if (init.firmware !== undefined) {
    headers.set("X-Pebble-Firmware", init.firmware);
  }
  const hasBody = init.body !== undefined;
  if (hasBody) headers.set("Content-Type", "application/json");
  return t.fetch("/v1/latency", {
    method: "POST",
    headers,
    body: hasBody ? JSON.stringify(init.body) : undefined,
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

test("POST /v1/latency is 401 without a valid device token", async () => {
  const t = convexTest(schema, modules);
  await seedOwnerDevice(t);

  const missing = await latencyPost(t, { token: null, headerMs: "900" });
  expect(missing.status).toBe(401);
  expect(await missing.text()).toBe("missing device token");

  const unknown = await latencyPost(t, {
    token: "pb_not_this_device",
    headerMs: "900",
  });
  expect(unknown.status).toBe(401);
  expect(await unknown.text()).toBe("unknown device");

  const listed = await t.run(async (ctx) =>
    ctx.db.query("latencySamples").collect(),
  );
  expect(listed).toEqual([]);
});

test("POST /v1/latency stores a device sample when the toggle is on", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, settingsId } = await seedOwnerDevice(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: true });
  });

  const viaHeader = await latencyPost(t, {
    headerMs: "910",
    firmware: "30",
  });
  expect(viaHeader.status).toBe(204);
  expect(await viaHeader.text()).toBe("");

  const viaBody = await latencyPost(t, {
    body: { tFirstAudioMs: 842, firmwareVersion: 30 },
  });
  expect(viaBody.status).toBe(204);

  const headerPlusJunkJson = await t.fetch("/v1/latency", {
    method: "POST",
    headers: {
      Authorization: `Bearer ${DEVICE_TOKEN}`,
      "X-Pebble-T-First-Audio": "777",
      "Content-Type": "application/json",
    },
    body: "{not json",
  });
  expect(headerPlusJunkJson.status).toBe(204);

  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toHaveLength(3);
  expect(listed[0]?.source).toBe("device");
  expect(listed[0]?.tFirstAudioMs).toBe(777);
  expect(listed[1]?.tFirstAudioMs).toBe(842);
  expect(listed[1]?.firmwareVersion).toBe(30);
  expect(listed[2]?.tFirstAudioMs).toBe(910);
  expect(listed[2]?.firmwareVersion).toBe(30);
});

test("POST /v1/latency is 204 no-op when the toggle is off or marks are missing", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);

  const off = await latencyPost(t, { headerMs: "910" });
  expect(off.status).toBe(204);

  const noMarks = await latencyPost(t, { body: {} });
  expect(noMarks.status).toBe(204);

  const junk = await latencyPost(t, { headerMs: "nope" });
  expect(junk.status).toBe(204);

  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toEqual([]);
});

test("recordSample stores optional turnId", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, settingsId } = await seedOwnerDevice(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: true });
  });

  await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "server",
    tFirstAudioMs: 2100,
    turnId: "abcd1234ef567890",
  });
  await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "device",
    tFirstAudioMs: 40_000,
    turnId: "abcd1234ef567890",
    firmwareVersion: 32,
  });
  await t.mutation(internal.latency.recordSample, {
    deviceId,
    source: "server",
    tFirstAudioMs: 100,
    turnId: "bad tid!",
  });

  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toHaveLength(3);
  expect(listed[0]?.turnId).toBeUndefined();
  expect(listed[1]?.turnId).toBe("abcd1234ef567890");
  expect(listed[1]?.source).toBe("device");
  expect(listed[2]?.turnId).toBe("abcd1234ef567890");
  expect(listed[2]?.source).toBe("server");
});

test("POST /v1/latency stores turnId from header or JSON", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId, settingsId } = await seedOwnerDevice(t);
  await t.run(async (ctx) => {
    await ctx.db.patch(settingsId, { responseTimer: true });
  });

  const viaHeader = await latencyPost(t, {
    headerMs: "910",
    turnId: "headerTurnId12",
  });
  expect(viaHeader.status).toBe(204);

  const viaBody = await latencyPost(t, {
    body: { tFirstAudioMs: 842, turnId: "bodyTurnId1234" },
  });
  expect(viaBody.status).toBe(204);

  const headerWins = await latencyPost(t, {
    headerMs: "777",
    turnId: "headerWinsTurn1",
    body: { tFirstAudioMs: 1, turnId: "bodyLosesTurn12" },
  });
  expect(headerWins.status).toBe(204);

  const listed = await t
    .withIdentity(identity(String(ownerId)))
    .query(api.latency.listRecent, { deviceId });
  expect(listed).toHaveLength(3);
  expect(listed[0]?.turnId).toBe("headerWinsTurn1");
  expect(listed[1]?.turnId).toBe("bodyTurnId1234");
  expect(listed[2]?.turnId).toBe("headerTurnId12");
});
