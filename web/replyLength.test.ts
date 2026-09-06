import assert from "node:assert/strict";
import { test } from "node:test";
import {
  DEFAULT_SYSTEM_PROMPT,
  REPLY_LENGTH_GUIDANCE,
  VOICE_CRITICAL_LENGTH,
  VOICE_CRITICAL_MATH,
  VOICE_MATH_NOTATION,
  VOICE_STYLE_RULES,
} from "./convex/lib.ts";

test("default system prompt allows a requested story past 1–2 sentences", () => {
  assert.match(DEFAULT_SYSTEM_PROMPT, /story/i);
  assert.match(DEFAULT_SYSTEM_PROMPT, /minute/i);
  assert.doesNotMatch(DEFAULT_SYSTEM_PROMPT, /under four sentences/);
  assert.doesNotMatch(DEFAULT_SYSTEM_PROMPT, /1–2 short sentences/);
  assert.match(REPLY_LENGTH_GUIDANCE, /kid-safe/);
  assert.match(REPLY_LENGTH_GUIDANCE, /spoken-word/);
});

test("voice style no longer forces a few-second 1–2 sentence cap", () => {
  assert.match(VOICE_STYLE_RULES, /Spoken word only/);
  assert.match(VOICE_STYLE_RULES, /story/i);
  assert.match(VOICE_STYLE_RULES, /minute/i);
  assert.doesNotMatch(VOICE_STYLE_RULES, /1–2 short sentences/);
  assert.doesNotMatch(VOICE_CRITICAL_LENGTH, /few seconds/);
  assert.match(VOICE_CRITICAL_LENGTH, /minute/);
});

test("voice and default prompts ask for digit numerals, not spelled-out numbers", () => {
  assert.match(VOICE_MATH_NOTATION, /digits/);
  assert.match(VOICE_MATH_NOTATION, /5, 20/);
  assert.match(VOICE_MATH_NOTATION, /not spelled-out words/);
  assert.match(VOICE_STYLE_RULES, /Write numbers as digits/);
  assert.match(DEFAULT_SYSTEM_PROMPT, /Write numbers as digits/);
});

test("voice and default prompts write math operators as symbols, not words", () => {
  assert.match(VOICE_MATH_NOTATION, /\+/);
  assert.match(VOICE_MATH_NOTATION, /[=]/);
  assert.match(VOICE_MATH_NOTATION, /35 \+ 27 = 62/);
  assert.match(VOICE_MATH_NOTATION, /not words \(plus, minus, times, divided by, equals\)/);
  assert.match(VOICE_STYLE_RULES, /35 \+ 27 = 62/);
  assert.match(DEFAULT_SYSTEM_PROMPT, /35 \+ 27 = 62/);
});

test("critical instructions restate math symbols so voice models cannot bury the rule", () => {
  assert.match(VOICE_CRITICAL_MATH, /digits and operator symbols/);
  assert.match(VOICE_CRITICAL_MATH, /Never write plus, minus, times/);
  assert.match(VOICE_CRITICAL_MATH, /2026 \+ 57 = 2083/);
});
