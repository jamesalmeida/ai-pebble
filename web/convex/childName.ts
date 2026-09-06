/** Child-name rules shared by parent Save, voice tools, and /v1/utter prompts. */

export const CHILD_NAME_MAX_CHARS = 20;

const NAME_RE = /^[A-Za-z]+(?:[ -][A-Za-z]+)?$/;

const BLOCKED_WORDS = new Set([
  "ass",
  "bitch",
  "blood",
  "boob",
  "boobs",
  "bomb",
  "dad",
  "daddy",
  "dead",
  "devil",
  "dick",
  "die",
  "dumb",
  "elon",
  "fat",
  "father",
  "fuck",
  "fucker",
  "god",
  "grok",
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
  "papa",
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

export function normalizeStoredChildName(raw: string): string {
  return raw.trim().replace(/\s+/g, " ");
}

export type NameCheck =
  | { ok: true; name: string }
  | { ok: false; reason: "empty" | "too_long" | "too_many_words" | "chars" | "blocked" };

export function validateSpokenChildName(raw: string): NameCheck {
  const name = normalizeStoredChildName(raw);
  if (!name) return { ok: false, reason: "empty" };
  if (name.length > CHILD_NAME_MAX_CHARS) return { ok: false, reason: "too_long" };
  if (name.split(" ").length > 2) return { ok: false, reason: "too_many_words" };
  if (!NAME_RE.test(name)) return { ok: false, reason: "chars" };
  const words = name.toLowerCase().split(/[\s-]+/).filter(Boolean);
  if (words.some((w) => BLOCKED_WORDS.has(w) || NOT_A_NAME.has(w))) {
    return { ok: false, reason: "blocked" };
  }
  return { ok: true, name };
}

export function childNameInstruction(childName: string): string {
  const child = normalizeStoredChildName(childName);
  if (child) {
    return `The child's name is ${child}. Address them by that name when it feels natural. This settings name is the only source of truth — do not use a different name that only appears in earlier conversation.`;
  }
  return `No personal name is set for this child. Do not address them by a personal name, even if an older transcript mentioned one. Prefer "you".`;
}

export function isChildNameTool(name: string): boolean {
  return name === "set_child_name" || name === "clear_child_name";
}

export function childNameToolInstructions(): string {
  return `If the child tells you their name (for example "my name is Sam" or "call me Sam"), call set_child_name. If they ask you not to use a name ("don't call me that", "I don't want a name", "forget my name"), call clear_child_name. After a successful set, use that name. If the tool refuses, do not use that name — say you cannot call them that and keep talking.`;
}

export type ChildNameIntent =
  | { action: "set"; name: string }
  | { action: "clear" };

export function inferChildNameIntent(transcript: string): ChildNameIntent | null {
  const text = transcript.trim();
  if (!text) return null;

  const clearRe =
    /\b(?:don'?t call me(?:\s+(?:that|by(?:\s+(?:a|my)\s+)?name)?(?:\s+\w+)?)?|stop (?:using|saying|calling) (?:my name|me that)|i don'?t (?:want|have) a name|forget my name|my name (?:isn'?t|is not))\b/i;
  if (clearRe.test(text)) return { action: "clear" };

  const setRe =
    /\b(?:my name is|call me|i(?:'?m| am) called|you can call me)\s+([A-Za-z][A-Za-z -]{0,18}[A-Za-z]|[A-Za-z])\b/i;
  const match = setRe.exec(text);
  if (!match?.[1]) return null;
  const raw = match[1].replace(/[.,!?]+$/, "");
  const checked = validateSpokenChildName(raw);
  if (!checked.ok) return null;
  return { action: "set", name: checked.name };
}

export const CHILD_NAME_VOICE_TOOLS = [
  {
    type: "function" as const,
    name: "set_child_name",
    description:
      "Save what the child asked to be called. Use when they say their name or ask you to call them something. Pass an empty name if they want no name.",
    parameters: {
      type: "object",
      properties: {
        name: {
          type: "string",
          description:
            "1–2 word name using letters, spaces, or hyphens (max 20 characters). Empty means clear.",
        },
      },
      required: ["name"],
    },
  },
  {
    type: "function" as const,
    name: "clear_child_name",
    description:
      "Forget the child's personal name. Use when they say not to call them that, they do not want a name, or they want you to stop using a name.",
    parameters: {
      type: "object",
      properties: {},
    },
  },
];

export const CHILD_NAME_CHAT_TOOLS = CHILD_NAME_VOICE_TOOLS.map((tool) => ({
  type: "function" as const,
  function: {
    name: tool.name,
    description: tool.description,
    parameters: tool.parameters,
  },
}));

export function toolResultMessage(result: {
  ok: boolean;
  childName: string;
  reason: string | null;
}): string {
  if (result.ok && result.childName) {
    return `Saved. Call them ${result.childName}.`;
  }
  if (result.ok) {
    return "No personal name is set. Do not use a name.";
  }
  if (result.reason === "blocked" || result.reason === "chars") {
    return "That name is not allowed. Do not use it. Say you cannot call them that.";
  }
  return "Could not save that name. Do not use it.";
}
