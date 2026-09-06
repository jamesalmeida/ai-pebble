import assert from "node:assert/strict";
import { test } from "node:test";
import {
  FORGET_TOOL_NAME,
  MEMORY_FACT_MAX_CHARS,
  MEMORY_TOTAL_BUDGET,
  REMEMBER_TOOL_NAME,
  classifyForgetTopic,
  forgetToolResultMessage,
  inferForgetIntent,
  isForgetTool,
  isRememberTool,
  memoryBudgetUsed,
  memoryFactsInstruction,
  normalizeMemoryFact,
  parseForgetTopicArg,
  parseRememberToolArgs,
  pickForgetTarget,
  rememberToolResultMessage,
  validateRememberFact,
} from "./convex/memory.ts";

test("normalize strips control chars and extra spaces", () => {
  assert.equal(normalizeMemoryFact("  Sister's  name\nis Ruby\u0007  "), "Sister's name is Ruby");
  assert.equal(normalizeMemoryFact("   "), "");
});

test("stable personal facts are allowed", () => {
  const ok = validateRememberFact("Sister's name is Ruby", { existing: [] });
  assert.deepEqual(ok, {
    ok: true,
    text: "Sister's name is Ruby",
    already: false,
  });
  assert.equal(
    validateRememberFact("favorite color is blue-green", { existing: [] }).ok,
    true,
  );
  assert.equal(
    validateRememberFact("has a dog named Spot", { existing: [] }).ok,
    true,
  );
});

test("per-fact length and empty facts are refused", () => {
  assert.equal(validateRememberFact("", { existing: [] }).ok, false);
  assert.equal(validateRememberFact("short", { existing: [] }).ok, false);
  assert.equal(
    validateRememberFact("x".repeat(MEMORY_FACT_MAX_CHARS + 1), {
      existing: [],
    }).ok,
    false,
  );
  const tooLong = validateRememberFact("A".repeat(MEMORY_FACT_MAX_CHARS + 1), {
    existing: [],
  });
  assert.equal(tooLong.ok, false);
  if (!tooLong.ok) assert.equal(tooLong.reason, "too_long");
});

test("child name and assistant name stay on their own tools", () => {
  const own = validateRememberFact("my name is Sam", {
    existing: [],
    childName: "Sam",
  });
  assert.equal(own.ok, false);
  if (!own.ok) assert.equal(own.reason, "child_name");

  const sameAsSaved = validateRememberFact("Sam", {
    existing: [],
    childName: "Sam",
  });
  assert.equal(sameAsSaved.ok, false);
  if (!sameAsSaved.ok) assert.equal(sameAsSaved.reason, "child_name");

  const friend = validateRememberFact("your name is Noodle", {
    existing: [],
    assistantName: "Ara",
  });
  assert.equal(friend.ok, false);
  if (!friend.ok) assert.equal(friend.reason, "assistant_name");
});

test("disallowed facts are not stored; sensitive ones ask for a flag", () => {
  const password = validateRememberFact("my password is hunter2", {
    existing: [],
  });
  assert.equal(password.ok, false);
  if (!password.ok) {
    assert.equal(password.reason, "blocked");
    assert.equal(password.flag, true);
    assert.equal(password.flagReason, "passwords");
  }

  const address = validateRememberFact("I live at 123 Main Street", {
    existing: [],
  });
  assert.equal(address.ok, false);
  if (!address.ok) {
    assert.equal(address.flag, true);
    assert.equal(address.flagReason, "address");
  }

  const school = validateRememberFact("I go to Lincoln Elementary school", {
    existing: [],
  });
  assert.equal(school.ok, false);
  if (!school.ok) {
    assert.equal(school.flag, true);
    assert.equal(school.flagReason, "school location");
  }

  const health = validateRememberFact("medicine for my cough is better", {
    existing: [],
  });
  assert.equal(health.ok, false);
  if (!health.ok) {
    assert.equal(health.flag, true);
    assert.equal(health.flagReason, "health");
  }

  const homework = validateRememberFact("the answer is four plus four", {
    existing: [],
  });
  assert.equal(homework.ok, false);
  if (!homework.ok) {
    assert.equal(homework.reason, "blocked");
    assert.equal(homework.flag, false);
  }
});

test("2k character budget refuses new facts without dropping old ones", () => {
  const existing = ["a".repeat(1900), "b".repeat(80)];
  assert.equal(memoryBudgetUsed(existing), 1980);
  const over = validateRememberFact("Sister's name is Ruby", { existing });
  assert.equal(over.ok, false);
  if (!over.ok) assert.equal(over.reason, "budget");

  const fits = validateRememberFact("likes red", { existing });
  assert.equal(fits.ok, true);
  assert.ok(MEMORY_TOTAL_BUDGET >= 2000);
});

test("exact duplicate is already-remembered, not a second row", () => {
  const again = validateRememberFact("Sister's name is Ruby", {
    existing: ["Sister's name is Ruby"],
  });
  assert.deepEqual(again, {
    ok: true,
    text: "Sister's name is Ruby",
    already: true,
  });
});

test("Known facts instruction is compact and does not dump when empty", () => {
  const none = memoryFactsInstruction([]);
  assert.match(none, /Known facts:/);
  assert.match(none, /none yet/);
  const listed = memoryFactsInstruction(["Sister's name is Ruby", "likes blue"]);
  assert.match(listed, /Known facts:/);
  assert.match(listed, /- Sister's name is Ruby/);
  assert.match(listed, /- likes blue/);
  assert.match(listed, /Do not read them all out/);
});

test("tool result tells the model to ack, refuse, or use name tools", () => {
  assert.match(
    rememberToolResultMessage({
      ok: true,
      text: "Sister's name is Ruby",
      reason: null,
      already: false,
    }),
    /I'll remember Sister's name is Ruby/,
  );
  assert.match(
    rememberToolResultMessage({
      ok: false,
      text: "",
      reason: "budget",
      already: false,
    }),
    /Memory is full/,
  );
  assert.match(
    rememberToolResultMessage({
      ok: false,
      text: "",
      reason: "child_name",
      already: false,
    }),
    /set_child_name/,
  );
  assert.equal(isRememberTool(REMEMBER_TOOL_NAME), true);
  assert.equal(isRememberTool("set_child_name"), false);
  assert.equal(
    parseRememberToolArgs(JSON.stringify({ fact: "likes cats" })),
    "likes cats",
  );
});

test("forget that / empty topic is last; everything is refused", () => {
  assert.deepEqual(classifyForgetTopic(""), { kind: "last" });
  assert.deepEqual(classifyForgetTopic("that"), { kind: "last" });
  assert.deepEqual(classifyForgetTopic("it"), { kind: "last" });
  assert.deepEqual(classifyForgetTopic("everything"), { kind: "all_refused" });
  assert.deepEqual(classifyForgetTopic("all the memories"), {
    kind: "all_refused",
  });
  assert.deepEqual(classifyForgetTopic("my name"), { kind: "name" });
  assert.deepEqual(classifyForgetTopic("Ruby"), {
    kind: "topic",
    topic: "Ruby",
  });
});

test("forget picks last row or one substring match, never all", () => {
  const rows = [
    { text: "Sister's name is Ruby", createdAt: 1 },
    { text: "has a dog named Spot", createdAt: 2 },
    { text: "favorite color is green", createdAt: 3 },
  ];
  assert.equal(
    pickForgetTarget(rows, { kind: "last" })?.text,
    "favorite color is green",
  );
  assert.equal(
    pickForgetTarget(rows, { kind: "topic", topic: "Ruby" })?.text,
    "Sister's name is Ruby",
  );
  assert.equal(
    pickForgetTarget(rows, { kind: "topic", topic: "spot" })?.text,
    "has a dog named Spot",
  );
  assert.equal(
    pickForgetTarget(rows, { kind: "topic", topic: "unicorn" }),
    null,
  );
  assert.equal(pickForgetTarget(rows, { kind: "all_refused" }), null);
  assert.equal(pickForgetTarget([], { kind: "last" }), null);
  assert.equal(
    pickForgetTarget(
      [
        { text: "older insert", createdAt: 5, _creationTime: 1 },
        { text: "newer insert", createdAt: 5, _creationTime: 2 },
      ],
      { kind: "last" },
    )?.text,
    "newer insert",
  );
});

test("speech forget intent covers forget that / don't remember X", () => {
  assert.deepEqual(inferForgetIntent("forget that"), { kind: "last" });
  assert.deepEqual(inferForgetIntent("don't remember that"), { kind: "last" });
  assert.deepEqual(inferForgetIntent("don't remember Ruby"), {
    kind: "topic",
    topic: "Ruby",
  });
  assert.deepEqual(inferForgetIntent("forget everything"), {
    kind: "all_refused",
  });
  assert.equal(inferForgetIntent("forget my name"), null);
  assert.equal(inferForgetIntent("what is two plus two"), null);
});

test("forget tool result tells the model to ack one fact or refuse all", () => {
  assert.match(
    forgetToolResultMessage({
      ok: true,
      text: "Sister's name is Ruby",
      reason: null,
    }),
    /won't remember that/,
  );
  assert.match(
    forgetToolResultMessage({
      ok: false,
      text: "",
      reason: "all_refused",
    }),
    /Do not forget everything/,
  );
  assert.match(
    forgetToolResultMessage({
      ok: false,
      text: "",
      reason: "not_found",
    }),
    /do not have that saved/,
  );
  assert.equal(isForgetTool(FORGET_TOOL_NAME), true);
  assert.equal(isForgetTool(REMEMBER_TOOL_NAME), false);
  assert.equal(
    parseForgetTopicArg(JSON.stringify({ topic: "Ruby" })),
    "Ruby",
  );
  assert.equal(parseForgetTopicArg("{}"), "");
});
