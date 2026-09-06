/**
 * Parent History thread titles (#38). Convex only — firmware untouched.
 * Generated after History write; never on the /v1/utter audio hot path.
 */

export const TITLE_MIN_WORDS = 3;
export const TITLE_MAX_WORDS = 6;
export const TITLE_MAX_CHARS = 48;

const CATCH_ALL_RE = /didn'?t catch that/i;

const WORD_RE = /^[A-Za-z0-9]+(?:['-][A-Za-z0-9]+)*$/;

const URL_RE = /\bhttps?:\/\/|\bwww\./i;

const UNSAFE_RE =
  /\b(passwords?|passcodes?|suicide|kill(?:ing)? myself|want to die|porn|porno|naked|nude|penis|vagina|sex|sexual|strangers?|overdose|bleeding|prescription)\b/i;

export function isUsableTitleSource(text: string): boolean {
  const t = text.replace(/\s+/g, " ").trim();
  if (t.length < 4) return false;
  if (CATCH_ALL_RE.test(t)) return false;
  return true;
}

function titleCaseWord(word: string): string {
  if (word.length === 0) return word;
  const lower = word.toLowerCase();
  return lower[0]!.toUpperCase() + lower.slice(1);
}

export function sanitizeThreadTitle(raw: string): string | null {
  if (URL_RE.test(raw) || UNSAFE_RE.test(raw)) return null;
  const text = raw
    .replace(/["'`“”‘’]/g, "")
    .replace(/[\u0000-\u001F\u007F-\u009F]/g, " ")
    .replace(/^(title|thread)\s*:\s*/i, "")
    .replace(/[.!?]+$/g, "")
    .replace(/[^\w\s'-]/g, " ")
    .replace(/\s+/g, " ")
    .trim();
  if (!text) return null;

  const words = text.split(" ").filter(Boolean).slice(0, TITLE_MAX_WORDS);
  if (words.length < TITLE_MIN_WORDS) return null;
  if (!words.every((w) => WORD_RE.test(w))) return null;

  const titled = words.map(titleCaseWord).join(" ");
  if (titled.length > TITLE_MAX_CHARS) return null;
  if (URL_RE.test(titled) || UNSAFE_RE.test(titled)) return null;
  return titled;
}

export function threadHasTitle(title: string | undefined): boolean {
  return title !== undefined && title.trim() !== "";
}
