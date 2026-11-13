/**
 * iOS app conversations: POST /v1/app/utter speaks as one of the signed-in
 * parent's pebbles. These cover every refusal before the voice model runs.
 * Run with: npx vitest run appUtter.convex.test.ts
 */
import { convexTest } from "convex-test";
import { expect, test, vi } from "vitest";
import { internal } from "./convex/_generated/api";
import schema from "./convex/schema";

const modules = import.meta.glob("./convex/**/*.ts");

function identity(userId: string) {
  return {
    subject: `${userId}|testsession`,
    issuer: "https://example.test",
    tokenIdentifier: `https://example.test|${userId}|testsession`,
  };
}

async function seed(t: ReturnType<typeof convexTest>, paused = false) {
  return await t.run(async (ctx) => {
    const ownerId = await ctx.db.insert("users", { email: "owner@example.test" });
    const otherId = await ctx.db.insert("users", { email: "other@example.test" });
    const deviceId = await ctx.db.insert("devices", {
      ownerUserId: ownerId,
      name: "Kitchen",
      tokenHash: "unused",
      createdAt: Date.now(),
    });
    await ctx.db.insert("settings", {
      deviceId,
      childName: "",
      systemPrompt: "be kind",
      voiceId: "eve",
      paused,
      autoPauseOnFlag: false,
    });
    return { ownerId, otherId, deviceId };
  });
}

function post(
  t: { fetch: (path: string, init?: RequestInit) => Promise<Response> },
  deviceId: string | null,
  body: Uint8Array = new Uint8Array(0),
) {
  const headers = new Headers({ "Content-Type": "audio/wav", "X-Pebble-Stream": "1" });
  if (deviceId !== null) headers.set("X-Pebble-Device", deviceId);
  return t.fetch("/v1/app/utter", { method: "POST", headers, body });
}

test("refuses without a signed-in parent", async () => {
  const t = convexTest(schema, modules);
  const { deviceId } = await seed(t);
  const res = await post(t, deviceId);
  expect(res.status).toBe(401);
});

test("refuses another parent's pebble and malformed ids alike", async () => {
  const t = convexTest(schema, modules);
  const { otherId, ownerId, deviceId } = await seed(t);
  const other = t.withIdentity(identity(otherId));
  expect((await post(other, deviceId)).status).toBe(404);
  const owner = t.withIdentity(identity(ownerId));
  expect((await post(owner, "not-an-id")).status).toBe(404);
  expect((await post(owner, null)).status).toBe(400);
});

test("paused pebble refuses in the app too, before reading audio", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seed(t, true);
  const res = await post(t.withIdentity(identity(ownerId)), deviceId);
  expect(res.status).toBe(423);
  expect(res.headers.get("X-Pebble-Refused")).toBe("paused");
});

test("owner with an empty recording gets 400, not a voice turn", async () => {
  const t = convexTest(schema, modules);
  const { ownerId, deviceId } = await seed(t);
  const res = await post(t.withIdentity(identity(ownerId)), deviceId, new Uint8Array(20));
  expect(res.status).toBe(400);
});

test("History rows from the app are marked, puck rows are not", async () => {
  const t = convexTest(schema, modules);
  const { deviceId } = await seed(t);
  // persistUtterTurn schedules the thread title; run it inside the test.
  vi.useFakeTimers();
  await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId, wantNew: false, userText: "hi from puck", reply: "hello", nameNote: null,
  });
  await t.mutation(internal.deviceInternal.persistUtterTurn, {
    deviceId, wantNew: false, userText: "hi from app", reply: "hello again", nameNote: null, via: "app",
  });
  await t.finishAllScheduledFunctions(vi.runAllTimers);
  vi.useRealTimers();
  const rows = await t.run((ctx) => ctx.db.query("messages").collect());
  expect(rows.filter((r) => r.via === "app").map((r) => r.text)).toEqual(["hi from app", "hello again"]);
  expect(new Set(rows.map((r) => r.threadId)).size).toBe(1);
});

test("a token that isn't a valid JWT is a 401, so the app refreshes", async () => {
  const t = convexTest(schema, modules);
  const { deviceId } = await seed(t);
  const res = await t.fetch("/v1/app/utter", {
    method: "POST",
    headers: { Authorization: "Bearer abc.def.ghi", "X-Pebble-Device": deviceId },
  });
  expect([401]).toContain(res.status);
});
