import assert from "node:assert/strict";
import { test } from "node:test";
import {
  DEFAULT_PARENT_DESK_URL,
  FLAG_NOTIFY_DEBOUNCE_MS,
  RESEND_EMAILS_URL,
  deliverFlagEmail,
  flagNotifySubject,
  flagNotifyText,
  ownerAccountEmail,
  parentDeskUrl,
  shouldSkipFlagNotify,
} from "./convex/flagNotifyLib.ts";

test("desk URL keeps the device query and strips a trailing slash", () => {
  assert.equal(
    parentDeskUrl("https://grok-pebble.vercel.app/", "jd7device"),
    "https://grok-pebble.vercel.app/?device=jd7device",
  );
  assert.equal(
    parentDeskUrl("  ", "abc"),
    `${DEFAULT_PARENT_DESK_URL}/?device=abc`,
  );
});

test("email subject and body stay parent-facing and omit the kid transcript", () => {
  const subject = flagNotifySubject("Kitchen");
  assert.equal(subject, "Pebble flagged a turn on Kitchen");
  const text = flagNotifyText({
    deviceName: "Kitchen",
    reason: "passwords",
    severity: "medium",
    deskUrl: "https://grok-pebble.vercel.app/?device=x",
  });
  assert.match(text, /Kitchen/);
  assert.match(text, /medium: passwords/);
  assert.match(text, /https:\/\/grok-pebble\.vercel\.app\/\?device=x/);
  assert.match(text, /did not tell your child/);
  assert.doesNotMatch(text, /what's a password/i);
});

test("debounce skips the same thread and a burst on the device", () => {
  const now = 1_000_000;
  assert.equal(
    shouldSkipFlagNotify({
      threadNotifiedAt: null,
      deviceLastNotifiedAt: null,
      now,
    }),
    false,
  );
  assert.equal(
    shouldSkipFlagNotify({
      threadNotifiedAt: now - 1,
      deviceLastNotifiedAt: null,
      now,
    }),
    true,
  );
  assert.equal(
    shouldSkipFlagNotify({
      threadNotifiedAt: null,
      deviceLastNotifiedAt: now - FLAG_NOTIFY_DEBOUNCE_MS + 1,
      now,
    }),
    true,
  );
  assert.equal(
    shouldSkipFlagNotify({
      threadNotifiedAt: null,
      deviceLastNotifiedAt: now - FLAG_NOTIFY_DEBOUNCE_MS,
      now,
    }),
    false,
  );
});

test("owner email requires a non-empty address", () => {
  assert.equal(ownerAccountEmail(null), null);
  assert.equal(
    ownerAccountEmail({ email: "  parent@example.test  " } as never),
    "parent@example.test",
  );
  assert.equal(ownerAccountEmail({ email: "not-an-email" } as never), null);
});

test("deliverFlagEmail posts to Resend and treats a non-OK as send_failed", async () => {
  const calls: Array<{ url: string; init: RequestInit }> = [];
  const ok = await deliverFlagEmail(
    {
      apiKey: "re_test",
      from: "Pebble <notify@example.test>",
      to: "parent@example.test",
      subject: "Pebble flagged a turn on Kitchen",
      text: "body",
    },
    async (url, init) => {
      calls.push({ url: String(url), init: init ?? {} });
      return new Response("{}", { status: 200 });
    },
  );
  assert.deepEqual(ok, { sent: true, reason: "sent" });
  assert.equal(calls[0]?.url, RESEND_EMAILS_URL);
  const headers = calls[0]?.init.headers as Record<string, string>;
  assert.equal(headers.Authorization, "Bearer re_test");
  const body = JSON.parse(String(calls[0]?.init.body)) as {
    to: string[];
    from: string;
  };
  assert.deepEqual(body.to, ["parent@example.test"]);
  assert.equal(body.from, "Pebble <notify@example.test>");

  const failed = await deliverFlagEmail(
    {
      apiKey: "re_test",
      from: "Pebble <notify@example.test>",
      to: "parent@example.test",
      subject: "x",
      text: "y",
    },
    async () => new Response("nope", { status: 401 }),
  );
  assert.deepEqual(failed, { sent: false, reason: "send_failed" });
});
