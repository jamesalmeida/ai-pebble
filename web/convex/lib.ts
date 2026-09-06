/** Everyday answers stay short; a requested story may run up to ~60s (stream). */
export const REPLY_LENGTH_GUIDANCE = `Everyday answers stay a few short sentences. If they ask for a story or to say more, you may tell a longer one — still kid-safe, still spoken-word only. Finish in about a minute. Do not speak longer than about a minute.`;

/** Digits and operator symbols keep on-device karaoke from drifting on spelled-out math. */
export const VOICE_MATH_NOTATION = `Write numbers as digits (5, 20, 100), not spelled-out words (five, twenty). Write math operators as symbols (+, − or -, × or *, ÷ or /, =), not words (plus, minus, times, divided by, equals). Example: 35 + 27 = 62, not "thirty-five plus twenty-seven is sixty-two".`;

export const VOICE_STYLE_RULES = `- Spoken word only: no markdown, no bullet lists, no emojis, no stage directions.
- ${REPLY_LENGTH_GUIDANCE}
- ${VOICE_MATH_NOTATION}
- Respond only in English.
- If the input is empty, garbled, or clearly incomplete, ask a short clarification instead of guessing.`;

export const VOICE_CRITICAL_LENGTH = `Do not speak longer than about a minute, even for a story. Everyday answers stay a few sentences.`;

/** Voice models ignore the buried style-rule; restated at the end of instructions. */
export const VOICE_CRITICAL_MATH = `When the answer is arithmetic, write digits and operator symbols only. Never write plus, minus, times, divided by, equals, or is for arithmetic. Write 2026 + 57 = 2083, not "2026 plus 57 is 2083".`;

const NUM = String.raw`-?\d+(?:,\d{3})*(?:\.\d+)?`;

const OP_WORD_TO_SYMBOL: Array<[string, string]> = [
  [String.raw`plus`, "+"],
  [String.raw`minus|take away`, "-"],
  [String.raw`times|multiplied by`, "×"],
  [String.raw`divided by`, "÷"],
];

/** Hold a trailing operator word so REPLY_DELTA can emit symbols once the phrase is complete. */
const INCOMPLETE_OP_TAIL =
  /\s+(?:p(?:l(?:us?)?)?|m(?:i(?:nus?)?)?|t(?:i(?:mes?)?)?|d(?:i(?:vided(?:\s+by?)?)?)?|e(?:q(?:uals?)?)?|is|multiplied(?:\s+by?)?|take(?:\s+away?)?)$/i;

function replaceOpWords(text: string): string {
  let s = text;
  for (const [words, symbol] of OP_WORD_TO_SYMBOL) {
    const re = new RegExp(`(${NUM})\\s+(?:${words})\\s+(${NUM})`, "gi");
    s = s.replace(re, `$1 ${symbol} $2`);
  }
  return s;
}

/**
 * Rewrite spoken arithmetic in assistant text so karaoke / History show symbols.
 * Only touches number–operator–number phrases; leaves ordinary English alone.
 */
export function normalizeSpokenMath(text: string): string {
  if (!text) return text;
  let s = text;
  let prev = "";
  while (s !== prev) {
    prev = s;
    s = replaceOpWords(s);
  }
  const mathLeft = `${NUM}(?:\\s*[+\\-×÷*/]\\s*${NUM})+`;
  s = s.replace(
    new RegExp(
      `(${mathLeft})\\s+(?:is|equals|equal to|equals to)\\s+(${NUM})`,
      "gi",
    ),
    "$1 = $2",
  );
  return s;
}

/** Prefix of `raw` that will not change when more spoken-math words arrive. */
export function stableSpokenMathPrefix(raw: string): string {
  const m = INCOMPLETE_OP_TAIL.exec(raw);
  const committed = m && m.index !== undefined ? raw.slice(0, m.index) : raw;
  return normalizeSpokenMath(committed);
}

export function createSpokenMathDeltaGate(): {
  push: (delta: string) => string;
  reset: () => void;
  finish: (full?: string) => { reply: string; emit: string };
} {
  let raw = "";
  let emitted = "";
  return {
    push(delta: string) {
      raw += delta;
      const stable = stableSpokenMathPrefix(raw);
      if (!stable.startsWith(emitted)) return "";
      const extra = stable.slice(emitted.length);
      emitted += extra;
      return extra;
    },
    reset() {
      raw = "";
      emitted = "";
    },
    finish(full?: string) {
      if (full !== undefined) raw = full;
      const reply = normalizeSpokenMath(raw);
      let emit = "";
      if (reply.startsWith(emitted)) {
        emit = reply.slice(emitted.length);
        emitted = reply;
      }
      raw = reply;
      return { reply, emit };
    },
  };
}

export const DEFAULT_SYSTEM_PROMPT = `You are a kind, patient friend talking to a child on a small round speaker.

Rules:
- Use short, simple sentences.
- ${REPLY_LENGTH_GUIDANCE}
- ${VOICE_MATH_NOTATION}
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
