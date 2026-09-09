/// <reference types="vite/client" />
import { convexTest } from "convex-test";
import { expect, test, vi } from "vitest";
import { api, internal } from "./convex/_generated/api";
import schema from "./convex/schema";
import { parseWifiReport } from "./convex/wifiReport";
const modules = import.meta.glob("./convex/**/*.ts");
const encoded = (v: unknown) => btoa(String.fromCharCode(...new TextEncoder().encode(JSON.stringify(v))));

async function setup() {
  const t = convexTest(schema, modules);
  const { owner, other, deviceId } = await t.run(async (ctx) => {
    const owner = await ctx.db.insert("users", { email: "owner@example.test" });
    const other = await ctx.db.insert("users", { email: "other@example.test" });
    const deviceId = await ctx.db.insert("devices", { ownerUserId: owner, name: "Puck", tokenHash: "test", createdAt: 1 });
    return { owner, other, deviceId };
  });
  const identity = (id: string) => ({ subject: `${id}|session`, issuer: "test", tokenIdentifier: `test|${id}|session` });
  return { t, deviceId, asOwner: t.withIdentity(identity(owner)), asOther: t.withIdentity(identity(other)) };
}

test("names snapshot preserves spaces, Unicode, quotes, and 16 SSIDs", () => {
  const names = [' Home ', 'James’s iPhone', 'a"b\\c', ...Array.from({length:13}, (_,i)=>`Network ${i}`)];
  expect(parseWifiReport(encoded({v:1,ssids:names,connected:names[1]}))).toEqual({ssids:names,connected:names[1]});
  expect(parseWifiReport(encoded({v:1,ssids:[],connected:null}))).toEqual({ssids:[],connected:null});
});

test("malformed, oversize, duplicate, password, and foreign connection reports are ignored", () => {
  for (const value of [
    {v:2,ssids:[],connected:null}, {v:1,ssids:['x','x'],connected:null},
    {v:1,ssids:['😀'.repeat(9)],connected:null}, {v:1,ssids:[''],connected:null},
    {v:1,ssids:['Home'],connected:'Other'}, {v:1,ssids:['Home'],connected:'Home',password:'never store'},
    {v:1,ssids:Array.from({length:17},(_,i)=>String(i)),connected:null},
    {v:1,ssids:[12],connected:null}, null,
  ]) expect(parseWifiReport(encoded(value))).toBeNull();
  for (const h of [null, '', '!!!', 'a'.repeat(6145), btoa('\xff')]) expect(parseWifiReport(h)).toBeNull();
});

test("only owner can read; unreported differs from empty; newer reports replace, stale jobs cannot", async () => {
  const { t, deviceId, asOwner, asOther } = await setup();
  expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toBeNull();
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','iPhone'],connected:'Home',reportedAt:10});
  await expect(asOther.query(api.wifi.getForDevice,{deviceId})).rejects.toThrow('Device not found');
  await expect(t.query(api.wifi.getForDevice,{deviceId})).rejects.toThrow('Device not found');
  expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toEqual({ssids:['Home','iPhone'],connected:'Home',reportedAt:10});
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Old'],connected:null,reportedAt:5});
  expect((await asOwner.query(api.wifi.getForDevice,{deviceId}))?.ssids).toEqual(['Home','iPhone']);
  await t.mutation(internal.wifi.record,{deviceId,ssids:[],connected:null,reportedAt:20});
  expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toEqual({ssids:[],connected:null,reportedAt:20});
  const rows = await t.run(ctx=>ctx.db.query('deviceWifi').collect());
  expect(rows).toHaveLength(1);
  await expect(t.mutation(internal.wifi.record,{deviceId,ssids:['x','x'],connected:null,reportedAt:30})).rejects.toThrow('Invalid Wi-Fi report');
});


test("firmware route authenticates before scheduling names and ignores malformed metadata", async () => {
  vi.useFakeTimers();
  try {
    const { t, deviceId, asOwner } = await setup();
    const token = "pb_test_wifi_token";
    const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(token));
    const tokenHash = [...new Uint8Array(digest)].map(b=>b.toString(16).padStart(2,"0")).join("");
    await t.run(ctx=>ctx.db.patch(deviceId,{tokenHash}));
    const header = encoded({v:1,ssids:["Home","iPhone"],connected:"Home"});
    const denied = await t.fetch("/v1/firmware",{headers:{"X-Pebble-Wifi":header}});
    expect(denied.status).toBe(401);
    expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toBeNull();
    // No manifest/HMAC configured in this test; reporting is independently
    // accepted on an authenticated check without changing its response status.
    const response = await t.fetch("/v1/firmware",{headers:{Authorization:`Bearer ${token}`,"X-Pebble-Wifi":header}});
    expect(response.status).toBe(503);
    await t.finishAllScheduledFunctions(vi.runAllTimers);
    expect((await asOwner.query(api.wifi.getForDevice,{deviceId}))?.ssids).toEqual(["Home","iPhone"]);
    const malformed = await t.fetch("/v1/firmware",{headers:{Authorization:`Bearer ${token}`,"X-Pebble-Wifi":"invalid"}});
    expect(malformed.status).toBe(503);
    await t.finishAllScheduledFunctions(vi.runAllTimers);
    expect((await asOwner.query(api.wifi.getForDevice,{deviceId}))?.ssids).toEqual(["Home","iPhone"]);
  } finally { vi.useRealTimers(); }
});
