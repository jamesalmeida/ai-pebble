/** Parent flag email helpers (#55). No Convex wrappers — safe for node:test. */

export const FLAG_NOTIFY_DEBOUNCE_MS = 15 * 60 * 1000;
export const DEFAULT_PARENT_DESK_URL = "https://grok-pebble.vercel.app";
export const RESEND_EMAILS_URL = "https://api.resend.com/emails";

export function parentDeskUrl(base: string, deviceId: string): string {
  const trimmed = (base.trim() || DEFAULT_PARENT_DESK_URL).replace(/\/+$/, "");
  return `${trimmed}/?device=${encodeURIComponent(deviceId)}`;
}

export function flagNotifySubject(deviceName: string): string {
  const name = deviceName.trim() || "Pebble";
  return `Pebble flagged a turn on ${name}`;
}

export function flagNotifyText(args: {
  deviceName: string;
  reason: string;
  severity: string;
  deskUrl: string;
}): string {
  const name = args.deviceName.trim() || "Pebble";
  const reason = args.reason.trim() || "ask a grown-up";
  const severity = args.severity.trim() || "medium";
  return [
    `Pebble flagged a turn on ${name} (${severity}: ${reason}).`,
    "",
    "Open the parent desk to review History:",
    args.deskUrl,
    "",
    "The pebble did not tell your child that you were notified.",
  ].join("\n");
}

export function shouldSkipFlagNotify(args: {
  threadNotifiedAt: number | null;
  deviceLastNotifiedAt: number | null;
  now: number;
  debounceMs?: number;
}): boolean {
  if (args.threadNotifiedAt != null) return true;
  const windowMs = args.debounceMs ?? FLAG_NOTIFY_DEBOUNCE_MS;
  if (
    args.deviceLastNotifiedAt != null &&
    args.now - args.deviceLastNotifiedAt < windowMs
  ) {
    return true;
  }
  return false;
}

export function ownerAccountEmail(user: { email?: string } | null): string | null {
  if (!user) return null;
  const email = typeof user.email === "string" ? user.email.trim() : "";
  if (!email.includes("@")) return null;
  return email;
}

export async function deliverFlagEmail(
  input: {
    apiKey: string;
    from: string;
    to: string;
    subject: string;
    text: string;
  },
  fetchFn: typeof fetch = fetch,
): Promise<{ sent: boolean; reason: string }> {
  const res = await fetchFn(RESEND_EMAILS_URL, {
    method: "POST",
    headers: {
      Authorization: `Bearer ${input.apiKey}`,
      "Content-Type": "application/json",
    },
    body: JSON.stringify({
      from: input.from,
      to: [input.to],
      subject: input.subject,
      text: input.text,
    }),
  });
  if (!res.ok) {
    console.error("flag notify resend failed", res.status);
    return { sent: false, reason: "send_failed" };
  }
  return { sent: true, reason: "sent" };
}
