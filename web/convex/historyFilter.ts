/** Desk History search / date-range filters (#65). Not on the utter path. */

export type FilterableMessage = {
  text: string;
  createdAt: number;
};

export type FilterableThread<M extends FilterableMessage> = {
  title?: string;
  startedAt: number;
  messages: M[];
};

export function normalizeHistorySearch(q: string | undefined): string {
  return (q ?? "").trim().toLowerCase().slice(0, 80);
}

export function textMatchesNeedle(text: string, needle: string): boolean {
  if (needle.length === 0) return false;
  return text.toLowerCase().includes(needle.toLowerCase());
}

export function timestampInRange(
  ts: number,
  fromMs?: number,
  toMs?: number,
): boolean {
  if (fromMs !== undefined && Number.isFinite(fromMs) && ts < fromMs) {
    return false;
  }
  if (toMs !== undefined && Number.isFinite(toMs) && ts > toMs) {
    return false;
  }
  return true;
}

function rangeIsEmpty(fromMs?: number, toMs?: number): boolean {
  return (
    fromMs !== undefined &&
    toMs !== undefined &&
    Number.isFinite(fromMs) &&
    Number.isFinite(toMs) &&
    fromMs > toMs
  );
}

export function filterHistoryThreads<
  M extends FilterableMessage,
  T extends FilterableThread<M>,
>(
  threads: T[],
  opts: { q?: string; fromMs?: number; toMs?: number },
): T[] {
  const needle = normalizeHistorySearch(opts.q);
  if (rangeIsEmpty(opts.fromMs, opts.toMs)) return [];

  return threads.filter((thread) => {
    const titleHit = textMatchesNeedle(thread.title ?? "", needle);
    const anyMsgHit = thread.messages.some((m) =>
      textMatchesNeedle(m.text, needle),
    );
    const searchOk = needle.length === 0 || titleHit || anyMsgHit;
    const startedIn = timestampInRange(
      thread.startedAt,
      opts.fromMs,
      opts.toMs,
    );
    const anyMsgIn = thread.messages.some((m) =>
      timestampInRange(m.createdAt, opts.fromMs, opts.toMs),
    );
    return searchOk && (startedIn || anyMsgIn);
  });
}

export function filterEarlierMessages<M extends FilterableMessage>(
  earlier: M[],
  opts: { q?: string; fromMs?: number; toMs?: number },
): M[] {
  const needle = normalizeHistorySearch(opts.q);
  if (rangeIsEmpty(opts.fromMs, opts.toMs)) return [];

  return earlier.filter((m) => {
    const searchOk =
      needle.length === 0 || textMatchesNeedle(m.text, needle);
    return searchOk && timestampInRange(m.createdAt, opts.fromMs, opts.toMs);
  });
}
