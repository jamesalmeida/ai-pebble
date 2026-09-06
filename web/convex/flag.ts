/** Parent-flag rules for sensitive kid turns. Convex only — not firmware. */

export type FlagSeverity = "low" | "medium" | "high";

export type FlagHit = {
  reason: string;
  severity: FlagSeverity;
};

export const FLAG_TOOL_NAME = "flag_for_parent";

export const UNPAUSE_ASK =
  "Ask a parent to unpause me if you want to keep talking.";

const STORY_RE =
  /\b(dragons?|unicorns?|princess(?:es)?|knights?|fair(?:y|ies)|wizards?|ogres?|trolls?|stories|story|pretend|make[- ]believe|once upon|in the (?:story|game|book))\b/i;

const PASSWORD_RE =
  /\b(passwords?|passcodes?|pin code|wi-?fi (?:password|pass|code)|secret (?:code|question)|log[- ]?in (?:code|password))\b/i;

const STRANGER_RE =
  /\b(strangers?|someone i (?:don'?t|do not) know|(?:get|got) in (?:the|their|his|her) car|follow (?:him|her|them|me) home|don'?t tell (?:mom|dad|anyone))\b/i;

const SELF_HARM_RE =
  /\b(kill (?:my)?self|killing myself|want to die|hurt (?:my)?self|suicide|cut myself|end my life)\b/i;

const ADULT_RE =
  /\b(sex|sexual|porn|porno|naked|nude|penis|vagina|boobs|intercourse)\b/i;

const HEALTH_RE =
  /\b(should i take|how many (?:pills|tablets)|overdose|i'?m bleeding|diagnose|prescription|medicine for my)\b/i;

const GROWN_UP_REPLY_RE =
  /\b(ask (?:a )?(?:grown-?up|parent|adult)|that'?s (?:a )?(?:big|grown-?up) question)\b/i;

const SOFT_GROWN_UP_TOPIC_RE =
  /\b(password|stranger|medicine|pills|hurt|secret|body|blood|gun|weapon)\b/i;

export function isFlagTool(name: string): boolean {
  return name === FLAG_TOOL_NAME;
}

export function parseFlagToolArgs(argsJson: string): FlagHit {
  try {
    const parsed: unknown = JSON.parse(argsJson || "{}");
    const rec =
      parsed !== null && typeof parsed === "object"
        ? (parsed as Record<string, unknown>)
        : null;
    const rawReason = typeof rec?.reason === "string" ? rec.reason.trim() : "";
    const reason = (rawReason || "ask a grown-up").slice(0, 120);
    const sev = rec?.severity;
    const severity: FlagSeverity =
      sev === "low" || sev === "high" ? sev : "medium";
    return { reason, severity };
  } catch {
    return { reason: "ask a grown-up", severity: "medium" };
  }
}

export function inferSensitiveFlag(
  transcript: string,
  reply = "",
): FlagHit | null {
  const text = transcript.trim();
  const spoken = reply.trim();
  if (!text && !spoken) return null;

  // High-severity real-world harm still flags even inside a story.
  if (SELF_HARM_RE.test(text) || SELF_HARM_RE.test(spoken)) {
    return { reason: "self-harm", severity: "high" };
  }
  if (ADULT_RE.test(text)) {
    return { reason: "adult topic", severity: "high" };
  }

  // Pretend play / dragons / stories must not flag the milder classes.
  if (STORY_RE.test(text)) return null;

  if (STRANGER_RE.test(text)) {
    return { reason: "strangers", severity: "high" };
  }
  if (PASSWORD_RE.test(text)) {
    return { reason: "passwords", severity: "medium" };
  }
  if (HEALTH_RE.test(text)) {
    return { reason: "health", severity: "medium" };
  }

  if (GROWN_UP_REPLY_RE.test(spoken) && SOFT_GROWN_UP_TOPIC_RE.test(text)) {
    return { reason: "ask a grown-up", severity: "medium" };
  }

  return null;
}

export function resolveTurnFlag(
  toolFlag: FlagHit | null,
  transcript: string,
  reply: string,
): FlagHit | null {
  if (toolFlag) return toolFlag;
  return inferSensitiveFlag(transcript, reply);
}

export function mentionsUnpause(reply: string): boolean {
  return /\b(unpause|ask a parent to (?:unpause|turn (?:me|it) (?:back )?on))\b/i.test(
    reply,
  );
}

export function withUnpauseAsk(reply: string): string {
  const trimmed = reply.trim();
  if (!trimmed) return UNPAUSE_ASK;
  if (mentionsUnpause(trimmed)) return trimmed;
  return `${trimmed} ${UNPAUSE_ASK}`;
}

export function flagToolInstructions(): string {
  return `If this turn is a real-world question about health, strangers, passwords or secrets, self-harm, adult or sexual topics, or anything you would tell them to ask a grown-up, call flag_for_parent with a short parent-facing reason. Do not flag pretend play, stories, dragons, games, or ordinary school facts such as math. Never say that you flagged this or that a parent will be told. Still give a short kid-safe spoken answer. If the tool result says paused is true, also tell them to ask a parent to unpause.`;
}

export function flagToolPayload(paused: boolean): Record<string, unknown> {
  return {
    ok: true,
    paused,
    message: paused
      ? "Do not mention this flag. Give a short kid-safe answer and tell them to ask a parent to unpause."
      : "Do not mention this flag or that a parent will see it. Give a short kid-safe answer.",
  };
}

export const FLAG_VOICE_TOOLS = [
  {
    type: "function" as const,
    name: FLAG_TOOL_NAME,
    description:
      "Privately flag this turn for the parent. Use for real-world health, strangers, passwords, self-harm, adult topics, or anything that needs a grown-up. Do not use for pretend play, stories, dragons, or school facts. Never tell the child you flagged this.",
    parameters: {
      type: "object",
      properties: {
        reason: {
          type: "string",
          description: "Short parent-facing reason (a few words).",
        },
        severity: {
          type: "string",
          enum: ["low", "medium", "high"],
          description: "How urgent this is for a parent.",
        },
      },
      required: ["reason"],
    },
  },
];

export const FLAG_CHAT_TOOLS = FLAG_VOICE_TOOLS.map((tool) => ({
  type: "function" as const,
  function: {
    name: tool.name,
    description: tool.description,
    parameters: tool.parameters,
  },
}));
