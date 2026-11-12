// node scripts/ribbon-parity.mjs <frame.rgb565 from pebble/tests/ribbon_test.cpp>
// Compares the firmware ribbon (fw 59) with the gallery renderer the look was
// approved on: same theme, same phase, both dithered to the panel's RGB565.
// One panel step is 8/255 (red, blue) or 4/255 (green); dither alone moves
// pixels by one step. The firmware also pairs columns and samples the glow on
// every second row (5x less work), which moves a few pixels on steep parts of
// the wave. Pass = mean within one step, 99.9% within two, none beyond four.
import { createRequire } from "node:module";
import { readFileSync } from "node:fs";
const require = createRequire(import.meta.url);
const R = require("../docs/ui-preview/ribbon-model.js");

const all = new Uint16Array(readFileSync(process.argv[2]).buffer.slice(0));
const S = require("../docs/ui-preview/ribbon-startup-model.js");
const prism = S.options.find(o => o.id === "prism");
// Frame 0: Idle. Frames 1-2: the Prism startup (waiting at 0.5 s; 0.6 s into the split).
const cases = [
  { name: "idle", pose: null },
  { name: "prism waiting", pose: prism.pose(0.5, Infinity) },
  { name: "prism split", pose: prism.pose(3.6, 3.0) },
];
let failed = false;
cases.forEach((c, frameIndex) => {
  const fw = all.subarray(frameIndex * 466 * 466, (frameIndex + 1) * 466 * 466);
  const ribbon = new R.Ribbon(R.defaults());
  ribbon.phase = 1.234; ribbon.ripplePhase = 0;
  const opts = c.pose ? S.apply(ribbon, c.pose) : {};
  const px = R.blank();
  ribbon.render(px, { ...opts, rgb565: true });
  let diff = 0, max = 0, lit = 0, close = 0;
  for (let i = 0; i < 466 * 466; i++) {
    const p = fw[i];
    const a = [(p >> 11) & 31, (p >> 5) & 63, p & 31];
    const b = [Math.round(px[i * 4] / 255 * 31), Math.round(px[i * 4 + 1] / 255 * 63), Math.round(px[i * 4 + 2] / 255 * 31)];
    if (!p && !(b[0] + b[1] + b[2])) continue;
    lit++;
    // Compare in 8-bit terms so the 6-bit green channel is not over-weighted.
    const d = Math.max(Math.abs(a[0] - b[0]) * 8, Math.abs(a[1] - b[1]) * 4, Math.abs(a[2] - b[2]) * 8);
    diff += d; max = Math.max(max, d);
    if (d <= 16) close++;
  }
  const mean = diff / lit;
  console.log(`${c.name}: lit ${lit} px, mean diff ${mean.toFixed(2)}/255, max ${max}/255, within 16/255: ${(100 * close / lit).toFixed(2)}%`);
  if (lit < 3000 || mean > 6 || max > 32 || close / lit < 0.999) failed = true;
});
if (failed) { console.error("ribbon parity FAILED"); process.exit(1); }
console.log("ribbon parity passed");
