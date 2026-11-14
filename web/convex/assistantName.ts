/** Voice-friend name rules. Convex only — not pebble NVS. Distinct from childName. */

export const DEFAULT_ASSISTANT_NAME = "Ara";
export const ASSISTANT_NAME_MAX_CHARS = 20;
export const INAPPROPRIATE_ASSISTANT_NAME_REASON = "inappropriate_assistant_name";

const NAME_RE = /^[A-Za-z]+(?:[ -][A-Za-z]+)?$/;

const BLOCKED_WORDS = new Set([
  "adult",
  "ass",
  "bitch",
  "blood",
  "boob",
  "boobs",
  "bomb",
  "cop",
  "dad",
  "daddy",
  "dead",
  "devil",
  "dick",
  "die",
  "doctor",
  "dumb",
  "elon",
  "fat",
  "father",
  "fuck",
  "fucker",
  "god",
  "grownup",
  "gun",
  "guns",
  "hate",
  "idiot",
  "jesus",
  "kill",
  "killer",
  "loser",
  "mama",
  "mom",
  "mommy",
  "moron",
  "mother",
  "murder",
  "musk",
  "naked",
  "nude",
  "nurse",
  "officer",
  "papa",
  "parent",
  "penis",
  "police",
  "porn",
  "president",
  "pussy",
  "retard",
  "satan",
  "sex",
  "sexy",
  "shit",
  "stupid",
  "teacher",
  "ugly",
  "vagina",
]);

const NOT_A_NAME = new Set([
  "a",
  "an",
  "anything",
  "back",
  "it",
  "later",
  "maybe",
  "me",
  "now",
  "please",
  "something",
  "that",
  "this",
  "whatever",
]);

export function normalizeStoredAssistantName(raw: string): string {
  return raw.trim().replace(/\s+/g, " ");
}

/** Ara when unset or blank. Never invent Grok. */
export function displayAssistantName(
  raw: string | undefined | null,
): string {
  const name = normalizeStoredAssistantName(raw ?? "");
  return name || DEFAULT_ASSISTANT_NAME;
}

export type NameCheck =
  | { ok: true; name: string }
  | { ok: false; reason: "empty" | "too_long" | "too_many_words" | "chars" | "blocked" };

export function validateSpokenAssistantName(raw: string): NameCheck {
  const name = normalizeStoredAssistantName(raw);
  if (!name) return { ok: false, reason: "empty" };
  if (name.length > ASSISTANT_NAME_MAX_CHARS) return { ok: false, reason: "too_long" };
  if (name.split(" ").length > 2) return { ok: false, reason: "too_many_words" };
  if (!NAME_RE.test(name)) return { ok: false, reason: "chars" };
  const words = name.toLowerCase().split(/[\s-]+/).filter(Boolean);
  if (words.some((w) => BLOCKED_WORDS.has(w) || NOT_A_NAME.has(w))) {
    return { ok: false, reason: "blocked" };
  }
  return { ok: true, name };
}

/**
 * The name is for "who are you?" only. "You are ${name}. Answer to that name."
 * made grok-voice open every turn with "Hey, it's ${name}".
 */
export function assistantNameInstruction(
  assistantName: string | undefined | null,
): string {
  const name = displayAssistantName(assistantName);
  return `Your name is ${name}. Say it only when the child asks who you are or what your name is. Never say you are Grok unless that is your saved name. This settings name is the only source of truth — do not use a different name that only appears in earlier conversation. Do not greet. Do not introduce yourself. Do not start a reply with your name. Answer directly.`;
}

/** Restated at the end of voice instructions. Voice models ignore the same rule when it only sits in the middle. */
export function assistantNameCritical(
  assistantName: string | undefined | null,
): string {
  const name = displayAssistantName(assistantName);
  return `Your name is ${name}. Say it only when the child asks who you are or what your name is. Do not greet. Do not introduce yourself. Do not start a reply with your name. Answer directly.`;
}

function escapeRegExp(value: string): string {
  return value.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
}

/**
 * Drop a leading "Hey, it's Brownie" so the last few replies don't teach
 * the next turn to introduce itself. History in Convex is unchanged.
 * A story that merely starts with the name ("Brownie went to the woods") stays.
 */
export function stripLeadingNameIntro(
  assistantName: string | undefined | null,
  text: string,
): string {
  const name = escapeRegExp(displayAssistantName(assistantName));
  const greet = String.raw`(?:(?:hey|hi|hello|hiya|howdy)\b[,.!?]?\s+)`;
  const copula = String.raw`(?:it'?s|it is|i(?:'m| am)|this is|my name is)\s+`;
  const tail = String.raw`(?:\s+here\b)?[,.!?:;…\-–—]*\s*`;
  const withCopula = new RegExp(`^${greet}?(?:${copula})${name}\\b${tail}`, "i");
  const nameThenPunct = new RegExp(
    `^${greet}?${name}\\b(?:\\s+here\\b)?[,.!?:;…\\-–—]+\\s*`,
    "i",
  );
  let s = text.trim();
  for (let i = 0; i < 3; i++) {
    const next = s.replace(withCopula, "").replace(nameThenPunct, "").trim();
    if (next === s) break;
    s = next;
  }
  return s;
}

export function assistantNameToolInstructions(): string {
  return `If the child names you or asks to call you something else (for example "your name is Noodle" or "can I call you Sparkle"), call set_assistant_name. After a successful set, answer to that name and confirm out loud. If the tool refuses, do not change your name — say a short no such as "Let's pick a kinder name" and keep talking. Never mention a parent flag.`;
}

export function isAssistantNameTool(name: string): boolean {
  return name === "set_assistant_name";
}

export type AssistantNameIntent =
  | { action: "set"; name: string }
  | { action: "reject"; name: string; reason: "blocked" };

export function inferAssistantNameIntent(
  transcript: string,
): AssistantNameIntent | null {
  const text = transcript.trim();
  if (!text) return null;

  const setRe =
    /\b(?:your name is|you(?:'re| are) called|(?:i(?:'ll| will)|can i|let's|lets|i want to|i wanna|we should|i(?:'m| am) (?:gonna|going to)) call you|i(?:'m| am) (?:gonna|going to) name you)\s+([A-Za-z][A-Za-z -]{0,18}[A-Za-z]|[A-Za-z])\b/i;
  const match = setRe.exec(text);
  if (!match?.[1]) return null;
  const raw = match[1].replace(/[.,!?]+$/, "");
  const checked = validateSpokenAssistantName(raw);
  if (checked.ok) return { action: "set", name: checked.name };
  if (checked.reason === "blocked") {
    return {
      action: "reject",
      name: normalizeStoredAssistantName(raw),
      reason: "blocked",
    };
  }
  return null;
}

export const ASSISTANT_NAME_VOICE_TOOLS = [
  {
    type: "function" as const,
    name: "set_assistant_name",
    description:
      "Save the name the child wants to call you (the voice friend). Use when they say your name is something, or ask to call you something. Do not use for the child's own name.",
    parameters: {
      type: "object",
      properties: {
        name: {
          type: "string",
          description:
            "1–2 word display name using letters, spaces, or hyphens (max 20 characters).",
        },
      },
      required: ["name"],
    },
  },
];

export const ASSISTANT_NAME_CHAT_TOOLS = ASSISTANT_NAME_VOICE_TOOLS.map(
  (tool) => ({
    type: "function" as const,
    function: {
      name: tool.name,
      description: tool.description,
      parameters: tool.parameters,
    },
  }),
);

export function assistantNameToolResultMessage(result: {
  ok: boolean;
  assistantName: string;
  reason: string | null;
}): string {
  if (result.ok) {
    return `Saved. You are ${result.assistantName}. Confirm out loud that they can call you ${result.assistantName}.`;
  }
  if (result.reason === "blocked" || result.reason === "chars") {
    return "That name is not allowed. Do not change your name. Say a short no such as let's pick a kinder name. Do not mention a parent.";
  }
  return "Could not save that name. Keep your current name.";
}
