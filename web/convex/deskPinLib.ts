/** Optional parent-desk PIN (#66). Hashing only — never persist the PIN. */

export const PIN_MIN_LEN = 4;
export const PIN_MAX_LEN = 6;
/** Parent desk locks after this much idle while a PIN is on. */
export const DESK_PIN_IDLE_MS = 2 * 60 * 1000;
export const PIN_PBKDF2_ITERATIONS = 100_000;
export const PIN_MAX_FAILED_ATTEMPTS = 5;
export const PIN_LOCK_MS = 30_000;

export function parseDeskPin(raw: string): string | null {
  const pin = raw.trim();
  if (pin.length < PIN_MIN_LEN || pin.length > PIN_MAX_LEN) return null;
  if (!/^\d+$/.test(pin)) return null;
  return pin;
}

export function bytesToHex(bytes: Uint8Array): string {
  return [...bytes].map((b) => b.toString(16).padStart(2, "0")).join("");
}

export function hexToBytes(hex: string): Uint8Array {
  if (hex.length % 2 !== 0 || !/^[0-9a-f]*$/i.test(hex)) {
    throw new Error("Invalid hex");
  }
  const out = new Uint8Array(hex.length / 2);
  for (let i = 0; i < out.length; i++) {
    out[i] = parseInt(hex.slice(i * 2, i * 2 + 2), 16);
  }
  return out;
}

export function randomSaltHex(): string {
  const bytes = new Uint8Array(16);
  crypto.getRandomValues(bytes);
  return bytesToHex(bytes);
}

export async function hashDeskPin(
  pin: string,
  saltHex: string,
  iterations: number,
): Promise<string> {
  const salt = new Uint8Array(hexToBytes(saltHex)).buffer;
  const key = await crypto.subtle.importKey(
    "raw",
    new TextEncoder().encode(pin),
    "PBKDF2",
    false,
    ["deriveBits"],
  );
  const bits = await crypto.subtle.deriveBits(
    {
      name: "PBKDF2",
      hash: "SHA-256",
      salt: salt as ArrayBuffer,
      iterations,
    },
    key,
    256,
  );
  return bytesToHex(new Uint8Array(bits));
}

export function hashesEqual(a: string, b: string): boolean {
  const left = a.toLowerCase();
  const right = b.toLowerCase();
  if (left.length !== right.length) return false;
  let diff = 0;
  for (let i = 0; i < left.length; i++) {
    diff |= left.charCodeAt(i) ^ right.charCodeAt(i);
  }
  return diff === 0;
}

export function pinLockRemainingMs(
  lockedUntil: number | undefined,
  now: number,
): number {
  if (lockedUntil === undefined) return 0;
  return Math.max(0, lockedUntil - now);
}
