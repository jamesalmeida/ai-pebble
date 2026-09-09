// Firmware-check metadata only. Never accept or store Wi-Fi passwords.
export type WifiReport = { ssids: string[]; connected: string | null; appliedRevision?: number };

export function validWifiReport(value: unknown): value is WifiReport {
  if (!value || typeof value !== "object") return false;
  const row = value as Record<string, unknown>;
  if (!Array.isArray(row.ssids) || row.ssids.length > 16) return false;
  if (!row.ssids.every((s) => typeof s === "string" && s.length > 0 && new TextEncoder().encode(s).length <= 32)) return false;
  if (new Set(row.ssids).size !== row.ssids.length) return false;
  return row.connected === null || (typeof row.connected === "string" && row.ssids.includes(row.connected));
}

export function parseWifiReport(header: string | null): WifiReport | null {
  if (!header || header.length > 6144 || !/^[A-Za-z0-9+/]*={0,2}$/.test(header)) return null;
  try {
    const raw = Uint8Array.from(atob(header), (c) => c.charCodeAt(0));
    const value: unknown = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(raw));
    if (!value || typeof value !== "object") return null;
    const row = value as Record<string, unknown>;
    if (row.v !== 1 || Object.keys(row).some((k) => !["v", "ssids", "connected", "priorityRev"].includes(k))) return null;
    const priorityRev = row.priorityRev;
    if (!validWifiReport(row)) return null;
    if (priorityRev !== undefined && (typeof priorityRev !== "number" || !Number.isInteger(priorityRev) || priorityRev < 0 || priorityRev > 0x7fffffff)) return null;
    return { ssids: row.ssids, connected: row.connected, ...(typeof priorityRev === "number" ? {appliedRevision: priorityRev} : {}) };
  } catch { return null; }
}
