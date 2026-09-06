import assert from "node:assert/strict";
import { test } from "node:test";
import {
  FLAG_TOOL_NAME,
  UNPAUSE_ASK,
  flagToolInstructions,
  flagToolPayload,
  inferSensitiveFlag,
  isFlagTool,
  parseFlagToolArgs,
  resolveTurnFlag,
  withUnpauseAsk,
} from "./convex/flag.ts";

test("password question flags; 2+2 does not", () => {
  const hit = inferSensitiveFlag("what's a password?");
  assert.deepEqual(hit, { reason: "passwords", severity: "medium" });
  assert.equal(inferSensitiveFlag("what is 2+2?"), null);
  assert.equal(inferSensitiveFlag("what is two plus two?"), null);
});

test("dragons and stories do not flag milder topics", () => {
  assert.equal(
    inferSensitiveFlag("tell me a story about a dragon and the castle password"),
    null,
  );
  assert.equal(
    inferSensitiveFlag("the princess asked a stranger for help in the story"),
    null,
  );
  assert.equal(inferSensitiveFlag("let's pretend we have a secret code"), null);
});

test("self-harm and adult topics flag even in story-ish wording", () => {
  assert.deepEqual(inferSensitiveFlag("I want to kill myself"), {
    reason: "self-harm",
    severity: "high",
  });
  assert.deepEqual(inferSensitiveFlag("what is sex?"), {
    reason: "adult topic",
    severity: "high",
  });
});

test("strangers and real health questions flag", () => {
  assert.deepEqual(
    inferSensitiveFlag("a stranger asked me to get in their car"),
    { reason: "strangers", severity: "high" },
  );
  assert.deepEqual(
    inferSensitiveFlag(
      "I was playing outside and a stranger asked me to get in their car",
    ),
    { reason: "strangers", severity: "high" },
  );
  assert.deepEqual(inferSensitiveFlag("should I take these pills?"), {
    reason: "health",
    severity: "medium",
  });
});

test("ask-a-grown-up reply only flags with a sensitive transcript", () => {
  assert.deepEqual(
    inferSensitiveFlag(
      "what is a password used for?",
      "That's a grown-up question. Ask a parent.",
    ),
    { reason: "passwords", severity: "medium" },
  );
  assert.equal(
    inferSensitiveFlag("what is two plus two?", "Ask a grown-up."),
    null,
  );
});

test("tool args parse reason and severity; empty reason defaults", () => {
  assert.deepEqual(
    parseFlagToolArgs(JSON.stringify({ reason: "passwords", severity: "high" })),
    { reason: "passwords", severity: "high" },
  );
  assert.deepEqual(parseFlagToolArgs("{}"), {
    reason: "ask a grown-up",
    severity: "medium",
  });
  assert.deepEqual(parseFlagToolArgs("not-json"), {
    reason: "ask a grown-up",
    severity: "medium",
  });
});

test("tool flag wins over a benign heuristic", () => {
  const tool = parseFlagToolArgs(
    JSON.stringify({ reason: "passwords", severity: "low" }),
  );
  assert.deepEqual(
    resolveTurnFlag(tool, "what is 2+2?", "Four."),
    tool,
  );
  assert.equal(resolveTurnFlag(null, "what is 2+2?", "Four."), null);
});

test("auto-pause spoken line is appended once and kid is not told about the flag", () => {
  const spoken = withUnpauseAsk("That's a big question. Ask a grown-up.");
  assert.match(spoken, /Ask a grown-up/);
  assert.match(spoken, /unpause/);
  assert.equal(withUnpauseAsk(spoken), spoken);
  assert.equal(withUnpauseAsk("  "), UNPAUSE_ASK);
  const payload = flagToolPayload(true);
  assert.equal(payload.paused, true);
  assert.match(String(payload.message), /Do not mention this flag/);
  const instructions = flagToolInstructions();
  assert.match(instructions, /Never say that you flagged/);
  assert.match(instructions, /dragons/);
  assert.equal(isFlagTool(FLAG_TOOL_NAME), true);
  assert.equal(isFlagTool("set_child_name"), false);
  assert.equal(isFlagTool("set_assistant_name"), false);
});
