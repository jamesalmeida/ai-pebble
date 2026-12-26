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

test("parent Save stores quiet hours HH:MM + IANA; disable keeps times", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    quietHoursEnabled: true,
    quietHoursStart: "8:00",
    quietHoursEnd: "7:00",
    quietHoursTimeZone: "America/Los_Angeles",
  });
  const on = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(on?.quietHoursEnabled).toBe(true);
  expect(on?.quietHoursStart).toBe("08:00");
  expect(on?.quietHoursEnd).toBe("07:00");
  expect(on?.quietHoursTimeZone).toBe("America/Los_Angeles");
  expect(on?.paused).toBe(false);

  await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    quietHoursEnabled: false,
    quietHoursStart: "08:00",
    quietHoursEnd: "07:00",
    quietHoursTimeZone: "America/Los_Angeles",
  });
  const off = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(off?.quietHoursEnabled).toBe(false);
  expect(off?.quietHoursStart).toBe("08:00");
  expect(off?.quietHoursEnd).toBe("07:00");
  expect(off?.quietHoursTimeZone).toBe("America/Los_Angeles");
  expect(off?.paused).toBe(false);
});

test("timezone saves with quiet hours off and is reused for the clock", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    quietHoursEnabled: false,
    quietHoursTimeZone: "America/New_York",
  });
  const row = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(row?.quietHoursEnabled).toBe(false);
  expect(row?.quietHoursTimeZone).toBe("America/New_York");
});

test("parent Save persists admin responseTimer; omit keeps existing", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    responseTimer: true,
    idlePreconnect: true,
  });
  const on = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(on?.responseTimer).toBe(true);
  expect(on?.idlePreconnect).toBe(true);

  await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
  });
  const kept = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(kept?.responseTimer).toBe(true);
  expect(kept?.idlePreconnect).toBe(true);

  await asOwner.mutation(api.settings.update, {
    ...baseUpdate(deviceId),
    idlePreconnect: false,
  });
  const off = await asOwner.query(api.settings.getForDevice, { deviceId });
  expect(off?.idlePreconnect).toBe(false);
});

test("quiet hours enable without a time zone is rejected", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seedOwnerDevice(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await expect(
    asOwner.mutation(api.settings.update, {
      ...baseUpdate(deviceId),
      quietHoursEnabled: true,
      quietHoursStart: "20:00",
      quietHoursEnd: "07:00",
    }),
  ).rejects.toThrow(/time zone/);
});

test("setRibbonTheme stores valid bytes for the owner only (fw 59)", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId, deviceId } = await seedOwnerDevice(t);
  const ocean = btoa(String.fromCharCode(
    1, 4, 0x1f, 0x3c, 0xff, 0x00, 0xa8, 0xff, 0x3f, 0xf2, 0xd0, 0xb9, 0xff, 0xf4, 45, 25, 45, 40, 30, 65, 65,
  ));
  const owner = t.withIdentity(identity(ownerId));
  await owner.mutation(api.settings.setRibbonTheme, { deviceId, theme: ocean });
  const row = await owner.query(api.settings.getForDevice, { deviceId });
  expect(row?.ribbonTheme).toBe(ocean);

  await expect(
    owner.mutation(api.settings.setRibbonTheme, { deviceId, theme: btoa("\x01\x01abc") }),
  ).rejects.toThrow("Invalid theme");
  await expect(
    t.withIdentity(identity(otherId)).mutation(api.settings.setRibbonTheme, { deviceId, theme: ocean }),
  ).rejects.toThrow("Device not found");
  await expect(t.mutation(api.settings.setRibbonTheme, { deviceId, theme: ocean })).rejects.toThrow(
    "Not signed in",
  );
  // A full settings save from the desk keeps the theme.
  await owner.mutation(api.settings.update, baseUpdate(deviceId));
  expect((await owner.query(api.settings.getForDevice, { deviceId }))?.ribbonTheme).toBe(ocean);
});
