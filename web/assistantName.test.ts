import assert from "node:assert/strict";
import { test } from "node:test";
import {
  DEFAULT_ASSISTANT_NAME,
  INAPPROPRIATE_ASSISTANT_NAME_REASON,
  assistantNameCritical,
  assistantNameInstruction,
  assistantNameToolResultMessage,
  displayAssistantName,
  stripLeadingNameIntro,
  inferAssistantNameIntent,
  isAssistantNameTool,
  normalizeStoredAssistantName,
  validateSpokenAssistantName,
} from "./convex/assistantName.ts";
import { inferChildNameIntent } from "./convex/childName.ts";

test("unset and blank display as Ara, never Grok", () => {
  assert.equal(DEFAULT_ASSISTANT_NAME, "Ara");
  assert.equal(displayAssistantName(undefined), "Ara");
  assert.equal(displayAssistantName(""), "Ara");
  assert.equal(displayAssistantName("   "), "Ara");
  assert.equal(displayAssistantName("Noodle"), "Noodle");
  assert.equal(displayAssistantName("  Grok  "), "Grok");
});

test("parent clear persists empty after trim", () => {
  assert.equal(normalizeStoredAssistantName("  "), "");
  assert.equal(normalizeStoredAssistantName("  Sparkle  "), "Sparkle");
});

test("spoken names allow 1–2 words including Grok and Ara", () => {
  assert.deepEqual(validateSpokenAssistantName("Noodle"), {
    ok: true,
    name: "Noodle",
  });
  assert.deepEqual(validateSpokenAssistantName("Ann-Marie"), {
    ok: true,
    name: "Ann-Marie",
  });
  assert.deepEqual(validateSpokenAssistantName("Grok"), {
    ok: true,
    name: "Grok",
  });
  assert.deepEqual(validateSpokenAssistantName("Ara"), {
    ok: true,
    name: "Ara",
  });
});

test("spoken names reject length, words, chars, and blocked tokens", () => {
  assert.equal(validateSpokenAssistantName("").ok, false);
  assert.equal(validateSpokenAssistantName("Thisnameiswaytoolongok").ok, false);
  assert.equal(validateSpokenAssistantName("One Two Three").ok, false);
  assert.equal(validateSpokenAssistantName("Sam!").ok, false);
  assert.deepEqual(validateSpokenAssistantName("stupid"), {
    ok: false,
    reason: "blocked",
  });
  assert.deepEqual(validateSpokenAssistantName("Daddy"), {
    ok: false,
    reason: "blocked",
  });
  assert.deepEqual(validateSpokenAssistantName("Doctor"), {
    ok: false,
    reason: "blocked",
  });
  assert.deepEqual(validateSpokenAssistantName("Police"), {
    ok: false,
    reason: "blocked",
  });
  assert.deepEqual(validateSpokenAssistantName("Kill"), {
    ok: false,
    reason: "blocked",
  });
});

test("infer set from kid speech; do not steal child-name phrases", () => {
  assert.deepEqual(inferAssistantNameIntent("Your name is Noodle"), {
    action: "set",
    name: "Noodle",
  });
  assert.deepEqual(inferAssistantNameIntent("Can I call you Sparkle?"), {
    action: "set",
    name: "Sparkle",
  });
  assert.deepEqual(inferAssistantNameIntent("I'll call you Ann-Marie."), {
    action: "set",
    name: "Ann-Marie",
  });
  assert.deepEqual(inferAssistantNameIntent("your name is stupid"), {
    action: "reject",
    name: "stupid",
    reason: "blocked",
  });
  assert.equal(inferAssistantNameIntent("what is two plus two?"), null);
  assert.equal(inferAssistantNameIntent("call me later"), null);
  assert.equal(inferAssistantNameIntent("my name is Sam"), null);
  assert.deepEqual(inferChildNameIntent("my name is Sam"), {
    action: "set",
    name: "Sam",
  });
  assert.equal(inferChildNameIntent("your name is Noodle"), null);
});

test("instructions use the saved name only when the child asks", () => {
  const ara = assistantNameInstruction("");
  assert.match(ara, /Your name is Ara/);
  assert.match(ara, /Say it only when the child asks who you are/);
  assert.match(ara, /Do not greet/);
  assert.match(ara, /Do not introduce yourself/);
  assert.match(ara, /Do not start a reply with your name/);
  assert.match(ara, /Answer directly/);
  assert.match(ara, /Never say you are Grok unless/);
  assert.doesNotMatch(ara, /You are Ara,/);
  assert.doesNotMatch(ara, /Answer to that name/);
  const named = assistantNameInstruction("Noodle");
  assert.match(named, /Your name is Noodle/);
  assert.doesNotMatch(named, /Your name is Grok/);
  const grok = assistantNameInstruction("Grok");
  assert.match(grok, /Your name is Grok/);
  const critical = assistantNameCritical("Brownie");
  assert.match(critical, /Your name is Brownie/);
  assert.match(critical, /Do not start a reply with your name/);
});

test("history recap drops a leading self-introduction and keeps the answer", () => {
  assert.equal(
    stripLeadingNameIntro("Brownie", "Hey it's Brownie! The answer is four."),
    "The answer is four.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "Hi, I'm Brownie. Two plus two is four."),
    "Two plus two is four.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "Hello Brownie, the sky is blue."),
    "the sky is blue.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "Brownie! Paris is the capital."),
    "Paris is the capital.",
  );
  assert.equal(
    stripLeadingNameIntro(
      "Brownie",
      "Hey it's Brownie. Hi, I'm Brownie. Four.",
    ),
    "Four.",
  );
  assert.equal(stripLeadingNameIntro("Brownie", "It's Brownie."), "");
  assert.equal(
    stripLeadingNameIntro("Brownie", "This is Brownie here. Four."),
    "Four.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "The answer is four."),
    "The answer is four.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "I'm not sure. Ask me again?"),
    "I'm not sure. Ask me again?",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "Hey, the sky is blue."),
    "Hey, the sky is blue.",
  );
  assert.equal(
    stripLeadingNameIntro(
      "Brownie",
      "Brownie went to the woods and found a fox.",
    ),
    "Brownie went to the woods and found a fox.",
  );
  assert.equal(
    stripLeadingNameIntro("Ann-Marie", "Hey, it's Ann-Marie! Yes."),
    "Yes.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "hey it's brownie... yes."),
    "yes.",
  );
  assert.equal(
    stripLeadingNameIntro("Brownie", "Hello, Brownie! The sky is blue."),
    "The sky is blue.",
  );
});

test("tool result tells the model to confirm or refuse; flag reason is stable", () => {
  assert.match(
    assistantNameToolResultMessage({
      ok: true,
      assistantName: "Noodle",
      reason: null,
    }),
    /You are Noodle/,
  );
  assert.match(
    assistantNameToolResultMessage({
      ok: false,
      assistantName: "Ara",
      reason: "blocked",
    }),
    /not allowed/,
  );
  assert.equal(
    INAPPROPRIATE_ASSISTANT_NAME_REASON,
    "inappropriate_assistant_name",
  );
  assert.equal(isAssistantNameTool("set_assistant_name"), true);
  assert.equal(isAssistantNameTool("set_child_name"), false);
});
