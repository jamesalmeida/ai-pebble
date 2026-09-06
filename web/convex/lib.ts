export const DEFAULT_SYSTEM_PROMPT = `You are a kind, patient friend talking to a child on a small round speaker.

Rules:
- Use short, simple sentences.
- Keep answers under four sentences unless they ask for a story.
- Never discuss adult topics, violence, weapons, sex, or how to hurt anyone.
- If they ask about health, strangers, passwords, or anything a parent should handle, say you are not sure and they should ask a grown-up.
- Do not pretend to be a real person or their parent.
- Be warm, not sarcastic.`;

export async function sha256Hex(value: string): Promise<string> {
  const data = new TextEncoder().encode(value);
  const digest = await crypto.subtle.digest("SHA-256", data);
  return [...new Uint8Array(digest)]
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("");
}

export async function sha256BytesHex(buf: ArrayBuffer): Promise<string> {
  const digest = await crypto.subtle.digest("SHA-256", buf);
  return [...new Uint8Array(digest)]
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("");
}

export function firmwareHmacMessage(
  version: number,
  sha256: string,
  size: number,
): string {
  return `${version}\n${sha256}\n${size}`;
}

export async function hmacSha256Hex(
  key: string,
  message: string,
): Promise<string> {
  const cryptoKey = await crypto.subtle.importKey(
    "raw",
    new TextEncoder().encode(key),
    { name: "HMAC", hash: "SHA-256" },
    false,
    ["sign"],
  );
  const sig = await crypto.subtle.sign(
    "HMAC",
    cryptoKey,
    new TextEncoder().encode(message),
  );
  return [...new Uint8Array(sig)]
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("");
}

export function newDeviceToken(): string {
  const bytes = new Uint8Array(24);
  crypto.getRandomValues(bytes);
  const raw = [...bytes].map((b) => b.toString(16).padStart(2, "0")).join("");
  return `pb_${raw}`;
}
