/** Parent-desk History download formatters (#65). Client-only; no Convex I/O. */

export type HistoryExportMessage = {
  role: "user" | "assistant" | "system";
  text: string;
  createdAt: number;
  flagged?: boolean;
  flagReason?: string;
};

export type HistoryExportThread = {
  startedAt: number;
  title?: string;
  flagged: boolean;
  messages: HistoryExportMessage[];
};

export type HistoryExportPayload = {
  deviceName: string;
  friendName: string;
  exportedAt: number;
  fromMs?: number;
  toMs?: number;
  threads: HistoryExportThread[];
  earlier: HistoryExportMessage[];
};

function roleLabel(
  role: HistoryExportMessage["role"],
  friendName: string,
): string {
  if (role === "user") return "Kid";
  if (role === "system") return "Note";
  return friendName.trim() || "Ara";
}

function isoOrNull(ms: number | undefined): string | null {
  if (ms === undefined || !Number.isFinite(ms)) return null;
  return new Date(ms).toISOString();
}

export function slugDeviceName(name: string): string {
  const slug = name
    .trim()
    .replace(/[^a-zA-Z0-9]+/g, "-")
    .replace(/^-+|-+$/g, "");
  return slug || "pebble";
}

export function historyExportFilename(
  deviceName: string,
  exportedAt: number,
  ext: "json" | "txt",
): string {
  const day = new Date(exportedAt).toISOString().slice(0, 10);
  return `pebble-history-${slugDeviceName(deviceName)}-${day}.${ext}`;
}

export function formatHistoryJson(payload: HistoryExportPayload): string {
  return `${JSON.stringify(
    {
      deviceName: payload.deviceName,
      friendName: payload.friendName,
      exportedAt: new Date(payload.exportedAt).toISOString(),
      from: isoOrNull(payload.fromMs),
      to: isoOrNull(payload.toMs),
      threads: payload.threads.map((thread) => ({
        title: thread.title ?? null,
        startedAt: new Date(thread.startedAt).toISOString(),
        flagged: thread.flagged,
        messages: thread.messages.map((m) => ({
          role: m.role,
          text: m.text,
          createdAt: new Date(m.createdAt).toISOString(),
          flagged: m.flagged === true,
          flagReason: m.flagReason ?? null,
        })),
      })),
      earlier: payload.earlier.map((m) => ({
        role: m.role,
        text: m.text,
        createdAt: new Date(m.createdAt).toISOString(),
        flagged: m.flagged === true,
        flagReason: m.flagReason ?? null,
      })),
    },
    null,
    2,
  )}\n`;
}

function formatMessageLine(
  m: HistoryExportMessage,
  friendName: string,
): string {
  const when = new Date(m.createdAt).toISOString();
  const flag = m.flagged
    ? ` [flagged${m.flagReason ? `: ${m.flagReason}` : ""}]`
    : "";
  return `${roleLabel(m.role, friendName)} · ${when}${flag}\n${m.text}`;
}

export function formatHistoryText(payload: HistoryExportPayload): string {
  const lines: string[] = [
    `Pebble History — ${payload.deviceName}`,
    `Friend: ${payload.friendName.trim() || "Ara"}`,
    `Exported: ${new Date(payload.exportedAt).toISOString()}`,
  ];
  const from = isoOrNull(payload.fromMs);
  const to = isoOrNull(payload.toMs);
  if (from || to) {
    lines.push(`Range: ${from ?? "…"} – ${to ?? "…"}`);
  } else {
    lines.push("Range: recent History (same as the parent desk list)");
  }
  lines.push("");

  if (payload.threads.length === 0 && payload.earlier.length === 0) {
    lines.push("No conversations in this export.");
    lines.push("");
    return lines.join("\n");
  }

  for (const thread of payload.threads) {
    const title = thread.title?.trim() || "Untitled";
    const flag = thread.flagged ? " (flagged)" : "";
    lines.push(`=== ${title}${flag} ===`);
    lines.push(new Date(thread.startedAt).toISOString());
    lines.push("");
    for (const m of thread.messages) {
      lines.push(formatMessageLine(m, payload.friendName));
      lines.push("");
    }
  }

  if (payload.earlier.length > 0) {
    lines.push("=== Earlier ===");
    lines.push("");
    for (const m of payload.earlier) {
      lines.push(formatMessageLine(m, payload.friendName));
      lines.push("");
    }
  }

  return lines.join("\n");
}
