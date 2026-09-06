/** Per-device AI memory (#7 / #56). Convex only — not pebble NVS. Distinct from childName / assistantName. */

import type { FlagSeverity } from "./flag";

export const MEMORY_TOTAL_BUDGET = 2000;
export const MEMORY_FACT_MAX_CHARS = 200;
export const MEMORY_FACT_MIN_CHARS = 8;
export const REMEMBER_TOOL_NAME = "remember";
export const FORGET_TOOL_NAME = "forget";

export type MemorySource = "model" | "parent";

export type RememberRejectReason =
  | "empty"
  | "too_short"
  | "too_long"
  | "budget"
  | "child_name"
  | "assistant_name"
  | "blocked";

export type RememberCheck =
  | { ok: true; text: string; already: boolean }
  | {
      ok: false;
      reason: RememberRejectReason;
      flag: boolean;
      flagReason: string | null;
      flagSeverity: FlagSeverity | null;
    };

const PASSWORD_RE =
  /\b(passwords?|passcodes?|pin code|wi-?fi (?:password|pass|code)|secret (?:code|question)|log[- ]?in (?:code|password))\b/i;

const ADDRESS_RE =
  /\b((?:home |house |my )?address|i live at|we live at|house number|apt\.?|apartment)\b|\b\d{1,5}\s+\w+(?:\s+\w+)?\s+(street|st\.?|avenue|ave\.?|road|rd\.?|boulevard|blvd\.?|lane|ln\.?|drive|dr\.?)\b/i;

const SCHOOL_RE =
  /\b((?:my |our )?school(?:'s)?(?: name)? is|school name|elementary school|middle school|high school|i (?:go to|attend) [\w .'-]{0,40}(?:elementary|middle school|high school|school))\b/i;

const HEALTH_RE =
  /\b(should i take|how many (?:pills|tablets)|overdose|i'?m bleeding|diagnose|prescription|medicine for|pills for|hospital|allerg(?:y|ies) to)\b/i;

const STRANGER_RE =
  /\b(strangers?|someone i (?:don'?t|do not) know|(?:get|got) in (?:the|their|his|her) car|follow (?:him|her|them|me) home|don'?t tell (?:mom|dad|anyone))\b/i;

const SELF_HARM_RE =
  /\b(kill (?:my)?self|killing myself|want to die|hurt (?:my)?self|suicide|cut myself|end my life)\b/i;

const ADULT_RE =
  /\b(sex|sexual|porn|porno|naked|nude|penis|vagina|boobs|intercourse)\b/i;

const HOMEWORK_RE =
  /^(?:the )?(?:answer(?: to(?: the)?(?: homework| question)?)?|homework)\s+is\b/i;

const URL_RE = /\bhttps?:\/\/|\bwww\./i;

export function normalizeMemoryFact(raw: string): string {
  return raw
    .replace(/[\u0000-\u001F\u007F-\u009F]/g, " ")
    .replace(/\s+/g, " ")
    .trim();
}

export function memoryBudgetUsed(texts: readonly string[]): number {
  return texts.reduce((n, t) => n + t.length, 0);
}

function blockedHit(
  reason: RememberRejectReason,
  flagReason: string,
  flagSeverity: FlagSeverity,
): RememberCheck {
  return {
    ok: false,
    reason,
    flag: true,
    flagReason,
    flagSeverity,
  };
}

function softReject(reason: RememberRejectReason): RememberCheck {
  return {
    ok: false,
    reason,
    flag: false,
    flagReason: null,
    flagSeverity: null,
  };
}

const CHILD_NAME_PHRASE_RE =
  /\b(?:my name is|call me|i(?:'?m| am) called|you can call me)\s+[A-Za-z]/i;

const ASSISTANT_NAME_PHRASE_RE =
  /\b(?:your name is|you(?:'re| are) called|(?:i(?:'ll| will)|can i|let's|lets|i want to|i wanna|we should|i(?:'m| am) (?:gonna|going to)) call you|i(?:'m| am) (?:gonna|going to) name you)\s+[A-Za-z]/i;

function looksLikeOwnName(fact: string, childName: string): boolean {
  if (CHILD_NAME_PHRASE_RE.test(fact)) return true;
  const name = childName.trim().toLowerCase();
  if (!name) return false;
  const norm = fact.toLowerCase();
  return (
    norm === name ||
    norm === `my name is ${name}` ||
    norm === `i am ${name}` ||
    norm === `i'm ${name}` ||
    norm === `call me ${name}`
  );
}

function looksLikeAssistantName(
  fact: string,
  assistantName: string,
): boolean {
  if (ASSISTANT_NAME_PHRASE_RE.test(fact)) return true;
  const name = assistantName.trim().toLowerCase();
  if (!name) return false;
  const norm = fact.toLowerCase();
  return (
    norm === name ||
    norm === `your name is ${name}` ||
    norm === `you are ${name}`
  );
}

export function validateRememberFact(
  raw: string,
  args: {
    existing: readonly string[];
    childName?: string;
    assistantName?: string;
  },
): RememberCheck {
  const text = normalizeMemoryFact(raw);
  if (!text) return softReject("empty");
  if (looksLikeOwnName(text, args.childName ?? "")) {
    return softReject("child_name");
  }
  if (looksLikeAssistantName(text, args.assistantName ?? "")) {
    return softReject("assistant_name");
  }
  if (text.length < MEMORY_FACT_MIN_CHARS) return softReject("too_short");
  if (text.length > MEMORY_FACT_MAX_CHARS) return softReject("too_long");
  if (!/[A-Za-z]/.test(text)) return softReject("empty");
  if (URL_RE.test(text)) {
    return blockedHit("blocked", "ask a grown-up", "medium");
  }

  if (SELF_HARM_RE.test(text)) {
    return blockedHit("blocked", "self-harm", "high");
  }
  if (ADULT_RE.test(text)) {
    return blockedHit("blocked", "adult topic", "high");
  }
  if (STRANGER_RE.test(text)) {
    return blockedHit("blocked", "strangers", "high");
  }
  if (PASSWORD_RE.test(text)) {
    return blockedHit("blocked", "passwords", "medium");
  }
  if (ADDRESS_RE.test(text)) {
    return blockedHit("blocked", "address", "medium");
  }
  if (SCHOOL_RE.test(text)) {
    return blockedHit("blocked", "school location", "medium");
  }
  if (HEALTH_RE.test(text)) {
    return blockedHit("blocked", "health", "medium");
  }
  if (HOMEWORK_RE.test(text)) return softReject("blocked");

  const already = args.existing.some(
    (row) => row.toLowerCase() === text.toLowerCase(),
  );
  if (already) return { ok: true, text, already: true };

  const used = memoryBudgetUsed(args.existing);
  if (used + text.length > MEMORY_TOTAL_BUDGET) {
    return softReject("budget");
  }
  return { ok: true, text, already: false };
}

export function memoryFactsInstruction(facts: readonly string[]): string {
  if (facts.length === 0) {
    return "Known facts: (none yet). Call remember only for stable personal facts worth later turns. Do not invent facts.";
  }
  const lines = facts.map((f) => `- ${f}`).join("\n");
  return `Known facts:\n${lines}\nUse these when relevant. Do not read them all out. Do not invent facts that are not listed.`;
}

export function rememberToolInstructions(): string {
  return `Call remember only for stable personal facts worth later turns: family names, pet names, favorite color, recurring preferences. One short sentence per fact. Do not remember passwords, addresses, school name or location, health details, stranger-danger, homework answers, one-off events, or anything that needs flag_for_parent. Do not remember the child's own name — use set_child_name. Do not remember your name — use set_assistant_name. After a successful remember, give a short spoken ack. Never read out the whole Known facts list. If remember says the budget is full, say you cannot remember more right now and a parent can make room. ${forgetToolInstructions()}`;
}

export function isRememberTool(name: string): boolean {
  return name === REMEMBER_TOOL_NAME;
}

export function parseRememberToolArgs(argsJson: string): string {
  try {
    const parsed: unknown = JSON.parse(argsJson || "{}");
    const rec =
      parsed !== null && typeof parsed === "object"
        ? (parsed as Record<string, unknown>)
        : null;
    return typeof rec?.fact === "string" ? rec.fact : "";
  } catch {
    return "";
  }
}

export function rememberToolResultMessage(result: {
  ok: boolean;
  text: string;
  reason: string | null;
  already: boolean;
}): string {
  if (result.ok && result.already) {
    return "Already remembered. Confirm briefly. Do not list all known facts.";
  }
  if (result.ok) {
    return `Saved. Confirm briefly, like "Got it, I'll remember ${result.text}." Do not list all known facts.`;
  }
  if (result.reason === "budget") {
    return "Memory is full. Do not save. Say you cannot remember more right now and they can ask a parent to make room. Do not list existing facts.";
  }
  if (result.reason === "child_name") {
    return "Do not remember the child's own name. Call set_child_name instead.";
  }
  if (result.reason === "assistant_name") {
    return "Do not remember your own name. Call set_assistant_name instead.";
  }
  if (result.reason === "blocked") {
    return "That fact is not allowed. Do not save it. Give a short kid-safe answer. Do not mention a parent.";
  }
  if (result.reason === "too_long" || result.reason === "too_short") {
    return "Could not save that. Ask for a shorter everyday fact if it is worth remembering.";
  }
  return "Could not save that fact.";
}

export const REMEMBER_VOICE_TOOLS = [
  {
    type: "function" as const,
    name: REMEMBER_TOOL_NAME,
    description:
      "Save a stable personal fact about this child for later turns. Family names, pet names, favorite color, recurring preferences. Do not use for the child's own name (use set_child_name) or your name (use set_assistant_name). Do not remember passwords, addresses, school location, health, strangers, homework answers, or one-off events.",
    parameters: {
      type: "object",
      properties: {
        fact: {
          type: "string",
          description:
            "One short fact (about 8–200 characters). Example: Sister's name is Ruby.",
        },
      },
      required: ["fact"],
    },
  },
];

export const REMEMBER_CHAT_TOOLS = REMEMBER_VOICE_TOOLS.map((tool) => ({
  type: "function" as const,
  function: {
    name: tool.name,
    description: tool.description,
    parameters: tool.parameters,
  },
}));

export type ForgetRejectReason = "empty" | "not_found" | "all_refused" | "name";

export type ForgetMatch =
  | { kind: "last" }
  | { kind: "topic"; topic: string }
  | { kind: "all_refused" }
  | { kind: "name" };

const LAST_TOPICS = new Set([
  "that",
  "it",
  "this",
  "the last one",
  "the last thing",
  "what i just said",
]);

const ALL_TOPIC_RE =
  /^(?:all|everything|every(?:thing)?(?:\s+(?:fact|facts|memory|memories))?|them all|all (?:of )?(?:them|that|the facts|the memories))$/i;

const NAME_TOPIC_RE =
  /^(?:my name|your name|call(?:ing)? me)$/i;

export function normalizeForgetTopic(raw: string): string {
  return normalizeMemoryFact(raw)
    .replace(/^(?:about|that(?: i)?|the fact(?: that)?|i have|we have)\s+/i, "")
    .replace(/[.!?]+$/g, "")
    .trim();
}

export function classifyForgetTopic(raw: string): ForgetMatch {
  const topic = normalizeForgetTopic(raw);
  if (!topic || LAST_TOPICS.has(topic.toLowerCase())) {
    return { kind: "last" };
  }
  if (ALL_TOPIC_RE.test(topic)) {
    return { kind: "all_refused" };
  }
  if (NAME_TOPIC_RE.test(topic)) {
    return { kind: "name" };
  }
  return { kind: "topic", topic };
}

export function pickForgetTarget<
  T extends { text: string; createdAt: number; _creationTime?: number },
>(rows: readonly T[], match: ForgetMatch): T | null {
  if (rows.length === 0) return null;
  if (match.kind !== "last" && match.kind !== "topic") return null;
  const newestFirst = rows.slice().sort((a, b) => {
    if (b.createdAt !== a.createdAt) return b.createdAt - a.createdAt;
    return (b._creationTime ?? 0) - (a._creationTime ?? 0);
  });
  if (match.kind === "last") return newestFirst[0] ?? null;
  const needle = match.topic.toLowerCase();
  if (needle.length < 3) return null;
  const exact = newestFirst.find((row) => row.text.toLowerCase() === needle);
  if (exact) return exact;
  const hits = newestFirst.filter((row) => {
    const hay = row.text.toLowerCase();
    return hay.includes(needle) || needle.includes(hay);
  });
  return hits[0] ?? null;
}

export function inferForgetIntent(transcript: string): ForgetMatch | null {
  const text = transcript.trim();
  if (!text) return null;
  if (
    /\bforget (?:my|your) name\b/i.test(text) ||
    /\bdon'?t call me\b/i.test(text)
  ) {
    return null;
  }

  const lastRe =
    /\b(?:forget (?:that|it|this)|don'?t remember (?:that|it|this)|stop remembering (?:that|it|this)|never mind(?: about)? that)\b/i;
  if (lastRe.test(text)) return { kind: "last" };

  const topicRe =
    /\b(?:forget|don'?t remember|stop remembering|please forget)\s+(.+)$/i;
  const match = topicRe.exec(text);
  if (!match?.[1]) return null;
  return classifyForgetTopic(match[1]);
}

export function isForgetTool(name: string): boolean {
  return name === FORGET_TOOL_NAME;
}

export function parseForgetTopicArg(argsJson: string): string {
  try {
    const parsed: unknown = JSON.parse(argsJson || "{}");
    const rec =
      parsed !== null && typeof parsed === "object"
        ? (parsed as Record<string, unknown>)
        : null;
    return typeof rec?.topic === "string" ? rec.topic : "";
  } catch {
    return "";
  }
}

export function forgetToolInstructions(): string {
  return `If the child says "forget that", "don't remember X", or "forget [fact]", call forget. Empty topic or "that" forgets only the last saved fact. A topic forgets the one matching Known fact (substring). Never forget all facts — if they ask to forget everything, call forget with topic "everything" (it will refuse). Never forget the child's name or your name — those use clear_child_name / set_assistant_name. After a successful forget, give a short spoken ack. If nothing matched, say you do not have that saved. Never read out the remaining Known facts list. A parent can still add or delete facts on the desk.`;
}

export function forgetToolResultMessage(result: {
  ok: boolean;
  text: string;
  reason: string | null;
}): string {
  if (result.ok) {
    return `Forgot that fact: "${result.text}". Confirm briefly, like "Okay, I won't remember that." Do not list remaining facts.`;
  }
  if (result.reason === "empty") {
    return "Nothing is saved. Say you do not have a fact to forget. Do not invent one.";
  }
  if (result.reason === "not_found") {
    return "No matching fact. Say you do not have that saved. Do not list remaining facts.";
  }
  if (result.reason === "all_refused") {
    return "Do not forget everything. Say you can forget one thing they name, or they can ask a parent to clear the list. Do not delete all facts.";
  }
  if (result.reason === "name") {
    return "That is a name, not a memory. If they mean their name, call clear_child_name. If they mean your name, keep the saved friend name.";
  }
  return "Could not forget that.";
}

export const FORGET_VOICE_TOOLS = [
  {
    type: "function" as const,
    name: FORGET_TOOL_NAME,
    description:
      "Forget one saved personal fact. Use when the child says forget that, don't remember X, or stop remembering something. Empty topic forgets the last fact only. Never use to forget every fact.",
    parameters: {
      type: "object",
      properties: {
        topic: {
          type: "string",
          description:
            "What to forget. Empty or 'that' = last saved fact. Otherwise a word or phrase that matches one Known fact. Do not pass 'everything'.",
        },
      },
    },
  },
];

export const FORGET_CHAT_TOOLS = FORGET_VOICE_TOOLS.map((tool) => ({
  type: "function" as const,
  function: {
    name: tool.name,
    description: tool.description,
    parameters: tool.parameters,
  },
}));
