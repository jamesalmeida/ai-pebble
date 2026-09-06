/**
 * Optional parent-desk PIN (#66): hashed per user, never plaintext.
 * Run with: npx vitest run deskPin.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test } from "vitest";
import { api } from "./convex/_generated/api";
import schema from "./convex/schema";
import { PIN_MAX_FAILED_ATTEMPTS } from "./convex/deskPinLib";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

async function seedUsers(t: ReturnType<typeof convexTest>) {
  return await t.run(async (ctx) => {
    const ownerId = await ctx.db.insert("users", {
      email: "owner@example.test",
    });
    const otherId = await ctx.db.insert("users", {
      email: "other@example.test",
    });
    return { ownerId, otherId };
  });
}

test("status is off until a PIN is set; hash is never returned", async () => {
  const t = convexTest(schema, modules);
  const { ownerId } = await seedUsers(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  expect(await asOwner.query(api.deskPin.status, {})).toEqual({
    enabled: false,
  });

  const set = await asOwner.mutation(api.deskPin.set, { pin: "24680" });
  expect(set).toEqual({ ok: true });
  expect(await asOwner.query(api.deskPin.status, {})).toEqual({
    enabled: true,
  });

  const row = await t.run(async (ctx) => {
    return await ctx.db
      .query("deskPins")
      .withIndex("by_user", (q) => q.eq("userId", ownerId))
      .unique();
  });
  expect(row).toBeTruthy();
  expect(row?.hash).not.toBe("24680");
  expect(row?.hash.includes("24680")).toBe(false);
  expect(row?.salt).toMatch(/^[0-9a-f]+$/);
  expect(row?.iterations).toBeGreaterThan(1000);
});

test("set rejects short or non-digit PINs", async () => {
  const t = convexTest(schema, modules);
  const { ownerId } = await seedUsers(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  expect(await asOwner.mutation(api.deskPin.set, { pin: "123" })).toEqual({
    ok: false,
    reason: "invalid",
  });
  expect(await asOwner.mutation(api.deskPin.set, { pin: "12ab" })).toEqual({
    ok: false,
    reason: "invalid",
  });
  expect(await asOwner.query(api.deskPin.status, {})).toEqual({
    enabled: false,
  });
});

test("verify accepts the PIN and rejects a wrong one", async () => {
  const t = convexTest(schema, modules);
  const { ownerId } = await seedUsers(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.deskPin.set, { pin: "1357" });
  expect(await asOwner.mutation(api.deskPin.verify, { pin: "1357" })).toEqual({
    ok: true,
  });
  expect(await asOwner.mutation(api.deskPin.verify, { pin: "0000" })).toEqual({
    ok: false,
    reason: "wrong",
  });
});

test("changing or clearing requires the current PIN", async () => {
  const t = convexTest(schema, modules);
  const { ownerId } = await seedUsers(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.deskPin.set, { pin: "1111" });
  expect(await asOwner.mutation(api.deskPin.set, { pin: "2222" })).toEqual({
    ok: false,
    reason: "need_current",
  });
  expect(
    await asOwner.mutation(api.deskPin.set, {
      pin: "2222",
      currentPin: "0000",
    }),
  ).toEqual({ ok: false, reason: "wrong" });
  expect(
    await asOwner.mutation(api.deskPin.set, {
      pin: "2222",
      currentPin: "1111",
    }),
  ).toEqual({ ok: true });
  expect(await asOwner.mutation(api.deskPin.verify, { pin: "2222" })).toEqual({
    ok: true,
  });

  expect(await asOwner.mutation(api.deskPin.clear, { currentPin: "1111" })).toEqual({
    ok: false,
    reason: "wrong",
  });
  expect(await asOwner.mutation(api.deskPin.clear, { currentPin: "2222" })).toEqual({
    ok: true,
  });
  expect(await asOwner.query(api.deskPin.status, {})).toEqual({
    enabled: false,
  });
});

test("other users and anonymous cannot see or set this PIN", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, otherId } = await seedUsers(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));
  const asOther = t.withIdentity(identity(String(otherId)));

  await asOwner.mutation(api.deskPin.set, { pin: "9999" });
  expect(await asOther.query(api.deskPin.status, {})).toEqual({
    enabled: false,
  });
  expect(await asOther.mutation(api.deskPin.verify, { pin: "9999" })).toEqual({
    ok: false,
    reason: "not_set",
  });
  expect(await t.query(api.deskPin.status, {})).toEqual({ enabled: false });
  await expect(t.mutation(api.deskPin.set, { pin: "1234" })).rejects.toThrow(
    /Not signed in/,
  );
});

test("too many wrong verifies lock briefly", async () => {
  const t = convexTest(schema, modules);
  const { ownerId } = await seedUsers(t);
  const asOwner = t.withIdentity(identity(String(ownerId)));

  await asOwner.mutation(api.deskPin.set, { pin: "4242" });
  for (let i = 0; i < PIN_MAX_FAILED_ATTEMPTS - 1; i++) {
    expect(await asOwner.mutation(api.deskPin.verify, { pin: "0000" })).toEqual({
      ok: false,
      reason: "wrong",
    });
  }
  expect(await asOwner.mutation(api.deskPin.verify, { pin: "0000" })).toEqual({
    ok: false,
    reason: "locked",
  });
  expect(await asOwner.mutation(api.deskPin.verify, { pin: "4242" })).toEqual({
    ok: false,
    reason: "locked",
  });
});
