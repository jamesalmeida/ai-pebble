export const MAX_WIFI_REVISION = 0x7fffffff;

export function effectivePriority(saved: string[], priority?: string[]): string[] {
  const known = new Set(saved);
  const first = (priority ?? []).filter((name) => known.has(name));
  return [...first, ...saved.filter((name) => !first.includes(name))];
}

export function encodeWifiPriority(ssids: string[], revision: number): string {
  if (!Number.isInteger(revision) || revision < 1 || revision > MAX_WIFI_REVISION || ssids.length > 16) throw new Error("Invalid Wi-Fi priority");
  const names = ssids.map((s) => new TextEncoder().encode(s));
  if (new Set(ssids).size !== ssids.length || names.some((s) => !s.length || s.length > 32)) throw new Error("Invalid Wi-Fi names");
  const data = new Uint8Array(6 + names.reduce((n, s) => n + 1 + s.length, 0));
  data[0] = 1;
  new DataView(data.buffer).setUint32(1, revision);
  data[5] = names.length;
  let offset = 6;
  for (const name of names) { data[offset++] = name.length; data.set(name, offset); offset += name.length; }
  return btoa(String.fromCharCode(...data));
}

export function wifiPriorityHmacMessage(token: string, payload: string): string {
  return `wifi-order-v1\n${token}\n${payload}`;
}
