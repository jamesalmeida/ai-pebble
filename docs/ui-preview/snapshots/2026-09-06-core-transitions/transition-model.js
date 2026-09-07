/* Browser design prototype only; does not change firmware or device timing. */
(function (root) {
  "use strict";
  const states = ["startup", "idle", "listening", "thinking"];
  const speeds = { startup: 0.9, idle: 0.65, listening: 1.35, thinking: 1.65 };
  class Motion {
    constructor() {
      this.current = this.target = "idle";
      this.scale = 1; this.velocity = 0; this.stage = "rest";
      this.phase = 0; this.speed = speeds.idle; this.age = 0;
      this.time = 0; this.duration = 560;
    }
    request(state, immediate = false) {
      if (!states.includes(state)) throw new Error("Unknown state");
      if (state === this.target && state !== "startup" && !immediate) return;
      this.target = state;
      if (immediate) {
        this.current = state; this.scale = 1; this.velocity = 0;
        this.stage = "rest"; this.age = state === "startup" ? 1.2 : 0;
        this.speed = speeds[state];
      } else {
        // Keep position AND velocity on interruption. Latest intent wins;
        // no queued old states and no timeline restart/phase jump.
        this.stage = "contract";
      }
    }
    advance(seconds) {
      let remaining = Math.max(0, Math.min(seconds, 0.05));
      while (remaining > 0) {
        const dt = Math.min(remaining, 1 / 240);
        remaining -= dt; this.time += dt; this.age += dt;
        this.speed += (speeds[this.current] - this.speed) * (1 - Math.exp(-6 * dt));
        this.phase += this.speed * dt;
        if (this.stage !== "rest") {
          const goal = this.stage === "contract" ? 0.06 : 1;
          const omega = 22 * 560 / this.duration;
          this.velocity += ((goal - this.scale) * omega * omega - 2 * omega * this.velocity) * dt;
          this.scale += this.velocity * dt;
          if (this.stage === "contract" && this.scale <= 0.12) {
            this.current = this.target; this.age = 0; this.stage = "expand";
          } else if (this.stage === "expand" && Math.abs(1 - this.scale) < 0.002 && Math.abs(this.velocity) < 0.03) {
            this.scale = 1; this.velocity = 0; this.stage = "rest";
          }
        }
        // Illustration of real readiness, not a proposed device boot deadline.
        if (this.current === "startup" && this.target === "startup" && this.age >= 2) this.request("idle");
      }
    }
  }
  const api = { Motion, states, speeds };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.PebbleMotion = api;
})(globalThis);
