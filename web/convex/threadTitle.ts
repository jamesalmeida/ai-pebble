/**
 * Parent History thread titles (#38). Convex only — firmware untouched.
 * Generated after History write; never on the /v1/utter audio hot path.
 */

import { v } from "convex/values";
import { internalMutation, internalQuery } from "./_generated/server";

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
  let text = raw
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

const titleSeedResult = v.union(
  v.object({ titled: v.literal(true) }),
  v.object({
    titled: v.literal(false),
    userText: v.string(),
    assistantText: v.string(),
  }),
  v.null(),
);

export const titleSeed = internalQuery({
  args: { threadId: v.id("threads") },
  returns: titleSeedResult,
  handler: async (ctx, args) => {
    const thread = await ctx.db.get(args.threadId);
    if (!thread) return null;
    if (threadHasTitle(thread.title)) {
      return { titled: true as const };
    }
    const rows = await ctx.db
      .query("messages")
      .withIndex("by_thread", (q) => q.eq("threadId", args.threadId))
      .order("asc")
      .take(20);
    let userText: string | undefined;
    let assistantText: string | undefined;
    for (const m of rows) {
      if (!userText && m.role === "user" && isUsableTitleSource(m.text)) {
        userText = m.text;
        continue;
      }
      if (
        userText &&
        !assistantText &&
        m.role === "assistant" &&
        isUsableTitleSource(m.text)
      ) {
        assistantText = m.text;
        break;
      }
    }
    if (!userText || !assistantText) return null;
    return {
      titled: false as const,
      userText: userText.slice(0, 400),
      assistantText: assistantText.slice(0, 400),
    };
  },
});

export const setTitleIfEmpty = internalMutation({
  args: {
    threadId: v.id("threads"),
    title: v.string(),
  },
  returns: v.boolean(),
  handler: async (ctx, args) => {
    const thread = await ctx.db.get(args.threadId);
    if (!thread) return false;
    if (threadHasTitle(thread.title)) return false;
    const title = sanitizeThreadTitle(args.title);
    if (!title) return false;
    await ctx.db.patch(args.threadId, { title });
    return true;
  },
});
