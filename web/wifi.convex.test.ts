/// <reference types="vite/client" />
import { convexTest } from "convex-test";
import { expect, test, vi } from "vitest";
import { api, internal } from "./convex/_generated/api";
import schema from "./convex/schema";
import { encodeWifiPriority, wifiPriorityHmacMessage } from "./convex/wifiPriority";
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
  expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toEqual({ssids:['Home','iPhone'],connected:'Home',reportedAt:10,priority:['Home','iPhone'],revision:0,appliedRevision:0});
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Old'],connected:null,reportedAt:5});
  expect((await asOwner.query(api.wifi.getForDevice,{deviceId}))?.ssids).toEqual(['Home','iPhone']);
  await t.mutation(internal.wifi.record,{deviceId,ssids:[],connected:null,reportedAt:20});
  expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toEqual({ssids:[],connected:null,reportedAt:20,priority:[],revision:0,appliedRevision:0});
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

test("only owner can reorder an exact current permutation, with optimistic concurrency", async () => {
  const {t, deviceId, asOwner, asOther} = await setup();
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','iPhone'],connected:'Home',reportedAt:10});
  const args = {deviceId,ssids:['iPhone','Home'],expectedRevision:0};
  await expect(asOther.mutation(api.wifi.reorder,args)).rejects.toThrow('Device not found');
  await expect(t.mutation(api.wifi.reorder,args)).rejects.toThrow('Device not found');
  for (const ssids of [['Home'],['Home','Other'],['Home','Home']]) {
    await expect(asOwner.mutation(api.wifi.reorder,{...args,ssids})).rejects.toThrow('Saved networks changed');
  }
  expect(await asOwner.mutation(api.wifi.reorder,args)).toBe(1);
  await expect(asOwner.mutation(api.wifi.reorder,args)).rejects.toThrow('Priority changed');
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','iPhone','Guest'],connected:'Home',reportedAt:20,appliedRevision:1});
  expect(await asOwner.query(api.wifi.getForDevice,{deviceId})).toMatchObject({priority:['iPhone','Home','Guest'],revision:1,appliedRevision:1});
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','Guest'],connected:'Home',reportedAt:30,appliedRevision:1});
  expect((await asOwner.query(api.wifi.getForDevice,{deviceId}))?.priority).toEqual(['Home','Guest']);
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','Guest'],connected:null,reportedAt:25,appliedRevision:0});
  expect((await asOwner.query(api.wifi.getForDevice,{deviceId}))?.appliedRevision).toBe(1);
  await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','Guest'],connected:null,reportedAt:40,appliedRevision:10});
  expect(await asOwner.mutation(api.wifi.reorder,{deviceId,ssids:['Guest','Home'],expectedRevision:1})).toBe(11);
});

test("priority wire format is bounded, device-bound, and accepts acknowledgement only in range", () => {
  expect(encodeWifiPriority(['Home','iPhone'],7)).toBe('AQAAAAcCBEhvbWUGaVBob25l');
  expect(wifiPriorityHmacMessage('token','payload')).toBe('wifi-order-v1\ntoken\npayload');
  expect(wifiPriorityHmacMessage('other','payload')).not.toBe(wifiPriorityHmacMessage('token','payload'));
  expect(atob(encodeWifiPriority(Array.from({length:16},(_,i)=>String(i).padEnd(32,'x')),0x7fffffff))).toHaveLength(534);
  for (const rev of [0,-1,1.5,0x80000000]) expect(()=>encodeWifiPriority(['Home'],rev)).toThrow();
  for (const names of [['x','x'],['😀'.repeat(9)],['']]) expect(()=>encodeWifiPriority(names,1)).toThrow();
  expect(parseWifiReport(encoded({v:1,ssids:['Home'],connected:'Home',priorityRev:7}))).toEqual({ssids:['Home'],connected:'Home',appliedRevision:7});
  for (const priorityRev of [-1,1.5,0x80000000,'1']) expect(parseWifiReport(encoded({v:1,ssids:[],connected:null,priorityRev}))).toBeNull();
});

test("firmware manifest carries a separate token-bound priority signature", async () => {
  vi.stubEnv('FIRMWARE_HMAC_KEY','test-key-at-least-sixteen-characters');
  try {
    const {t,deviceId,asOwner}=await setup();
    const token='pb_priority_test';
    const hex=(bytes:ArrayBuffer)=>[...new Uint8Array(bytes)].map(b=>b.toString(16).padStart(2,'0')).join('');
    await t.run(async ctx=>{
      const tokenHash=hex(await crypto.subtle.digest('SHA-256',new TextEncoder().encode(token)));
      await ctx.db.patch(deviceId,{tokenHash});
      const storageId=await ctx.storage.store(new Blob(['firmware']));
      await ctx.db.insert('firmware',{version:50,sha256:'a'.repeat(64),size:8,storageId,publishedAt:1});
    });
    await t.mutation(internal.wifi.record,{deviceId,ssids:['Home','iPhone'],connected:'Home',reportedAt:10});
    await asOwner.mutation(api.wifi.reorder,{deviceId,ssids:['iPhone','Home'],expectedRevision:0});
    const response=await t.fetch('/v1/firmware',{headers:{Authorization:`Bearer ${token}`}});
    expect(response.status).toBe(200);
    const body=await response.json();
    expect(body.wifiOrder).toBe(encodeWifiPriority(['iPhone','Home'],1));
    const key=await crypto.subtle.importKey('raw',new TextEncoder().encode(process.env.FIRMWARE_HMAC_KEY),{name:'HMAC',hash:'SHA-256'},false,['sign']);
    const sign=async(message:string)=>hex(await crypto.subtle.sign('HMAC',key,new TextEncoder().encode(message)));
    expect(body.wifiOrderHmac).toBe(await sign(wifiPriorityHmacMessage(token,body.wifiOrder)));
    expect(body.wifiOrderHmac).not.toBe(await sign(wifiPriorityHmacMessage('another-device',body.wifiOrder)));
    expect(body.hmac).toBe(await sign(`50\n${'a'.repeat(64)}\n8`));
  } finally {vi.unstubAllEnvs();}
});

test("a Bluetooth-delivered order is confirmed at once, owner only, never backwards", async () => {
  const { t, deviceId, asOwner, asOther } = await setup();
  await t.mutation(internal.wifi.record, { deviceId, ssids: ["Phone", "Home"], connected: "Phone", reportedAt: 10 });
  const revision = await asOwner.mutation(api.wifi.reorder, { deviceId, ssids: ["Home", "Phone"], expectedRevision: 0 });
  await expect(asOther.mutation(api.wifi.confirmApplied, { deviceId, revision })).rejects.toThrow("Device not found");
  await expect(asOwner.mutation(api.wifi.confirmApplied, { deviceId, revision: 0 })).rejects.toThrow("Invalid revision");
  await asOwner.mutation(api.wifi.confirmApplied, { deviceId, revision });
  expect((await asOwner.query(api.wifi.getForDevice, { deviceId }))?.appliedRevision).toBe(revision);
  await t.run(async (ctx) => {
    const row = await ctx.db.query("deviceWifi").unique();
    await ctx.db.patch(row!._id, { appliedRevision: revision + 3 });
  });
  await asOwner.mutation(api.wifi.confirmApplied, { deviceId, revision });
  expect((await asOwner.query(api.wifi.getForDevice, { deviceId }))?.appliedRevision).toBe(revision + 3);
});

test("forgetting a network removes it from the list and the order, owner only", async () => {
  const { t, deviceId, asOwner, asOther } = await setup();
  await t.mutation(internal.wifi.record, { deviceId, ssids: ["Phone", "Home", "Old"], connected: "Old", reportedAt: 10 });
  await asOwner.mutation(api.wifi.reorder, { deviceId, ssids: ["Home", "Old", "Phone"], expectedRevision: 0 });
  await expect(asOther.mutation(api.wifi.forget, { deviceId, ssid: "Old" })).rejects.toThrow("Device not found");
  await asOwner.mutation(api.wifi.forget, { deviceId, ssid: "Old" });
  const row = await asOwner.query(api.wifi.getForDevice, { deviceId });
  expect(row?.ssids).toEqual(["Phone", "Home"]);
  expect(row?.priority).toEqual(["Home", "Phone"]);
  expect(row?.connected).toBeNull();
  // A reorder after forgetting only needs the networks that are left.
  await asOwner.mutation(api.wifi.reorder, { deviceId, ssids: ["Phone", "Home"], expectedRevision: row!.revision });
  await asOwner.mutation(api.wifi.forget, { deviceId, ssid: "Missing" });
  expect((await asOwner.query(api.wifi.getForDevice, { deviceId }))?.ssids).toEqual(["Phone", "Home"]);
});
