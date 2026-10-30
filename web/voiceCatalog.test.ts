import assert from "node:assert/strict";
import test from "node:test";
import { resolveVoiceChoice, xaiVoiceFor } from "./convex/voiceCatalog.ts";

test("unset provider keeps old rows on xAI grok-voice-latest", () => {
  assert.deepEqual(resolveVoiceChoice({ voiceId: "rex" }), {
    provider: "xai",
    model: "grok-voice-latest",
    voiceId: "rex",
  });
});

test("switching provider falls back to that provider's defaults", () => {
  assert.deepEqual(resolveVoiceChoice({ provider: "openai", voiceId: "eve" }), {
    provider: "openai",
    model: "gpt-realtime-2.1-mini",
    voiceId: "marin",
  });
  assert.deepEqual(
    resolveVoiceChoice({ provider: "xai", model: "gpt-realtime-2.1", voiceId: "marin" }),
    { provider: "xai", model: "grok-voice-latest", voiceId: "eve" },
  );
});

test("unknown provider is clamped to xAI", () => {
  assert.equal(resolveVoiceChoice({ provider: "nope" }).provider, "xai");
});

test("xAI fallback TTS never receives an OpenAI voice", () => {
  assert.equal(xaiVoiceFor("marin"), "eve");
  assert.equal(xaiVoiceFor("leo"), "leo");
  assert.equal(xaiVoiceFor(undefined), "eve");
});
