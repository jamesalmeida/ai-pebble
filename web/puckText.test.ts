import assert from "node:assert/strict";
import { test } from "node:test";
import { puckText } from "./convex/utterStream.ts";

test("puckText turns typographic punctuation into ASCII for the puck font", () => {
  assert.equal(puckText("Yep, I’m here."), "Yep, I'm here.");
  assert.equal(puckText("“Hi” — ok…"), '"Hi" - ok...');
  assert.equal(puckText("café naïve"), "cafe naive");
  assert.equal(puckText("cœur Æther Straße Łódź"), "coeur AEther Strasse Lodz");
  assert.equal(puckText("5 × 3 = 15"), "5 x 3 = 15");
  assert.equal(puckText("fun \u{1F98A}!"), "fun !");
  assert.equal(puckText("plain ascii 35 + 27 = 62\n"), "plain ascii 35 + 27 = 62\n");
});
