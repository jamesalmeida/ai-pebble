/* Browser design prototype only; does not change firmware or device timing. */
(function (root) {
  "use strict";
  const states = ["startup", "idle", "listening", "thinking", "talking"];
  const speeds = { startup: 0.9, idle: 0.65, listening: 0.42, thinking: 1.65, talking: 0.42 };
  const activeCenter = state => state === "listening" || state === "talking";
  class Motion {
    constructor() {
      this.current = this.target = "idle";
      this.scale = 1; this.velocity = 0; this.stage = "rest";
      this.phase = 0; this.speed = speeds.idle; this.age = 0;
      this.time = 0; this.duration = 560;
      this.activity = 0;
      this.labels = { startup: 0, idle: 1, listening: 0, thinking: 0, talking: 0 };
    }
    request(state, immediate = false) {
      if (!states.includes(state)) throw new Error("Unknown state");
      if (state === this.target && state !== "startup" && !immediate) return;
      this.target = state;
      if (immediate) {
        this.current = state; this.scale = 1; this.velocity = 0;
        this.stage = "rest"; this.age = state === "startup" ? 1.2 : 0;
        this.speed = speeds[state];
        this.activity = activeCenter(state) ? 1 : 0;
        for (const key of states) this.labels[key] = key === state ? 1 : 0;
      } else if (state === "startup") {
        // Explicit replay of the boot example. Ordinary state switches never
        // contract the orbit; only leaving the startup scene uses the core.
        this.current = state; this.age = 0;
        this.scale = 1; this.velocity = 0; this.stage = "rest";
        this.activity = 0;
        for (const key of states) this.labels[key] = key === state ? 1 : 0;
      } else if (this.current === "startup") {
        this.stage = "contract";
      } else {
        // Keep geometry, phase, angular speed and center activity continuous.
        // Interruptions retarget the blend from its current values.
        this.current = state; this.age = 0;
        if (this.stage !== "expand") this.stage = "blend";
      }
    }
    advance(seconds) {
      let remaining = Math.max(0, Math.min(seconds, 0.05));
      while (remaining > 0) {
        const dt = Math.min(remaining, 1 / 240);
        remaining -= dt; this.time += dt; this.age += dt;
        const blend = 1 - Math.exp(-6 * 560 / this.duration * dt);
        this.speed += (speeds[this.current] - this.speed) * blend;
        this.activity += ((activeCenter(this.current) ? 1 : 0) - this.activity) * blend;
        for (const key of states) this.labels[key] += ((key === this.current ? 1 : 0) - this.labels[key]) * blend;
        this.phase += this.speed * dt;
        if (this.stage === "contract" || this.stage === "expand") {
          const goal = this.stage === "contract" ? 0.06 : 1;
          const omega = 22 * 560 / this.duration;
          this.velocity += ((goal - this.scale) * omega * omega - 2 * omega * this.velocity) * dt;
          this.scale += this.velocity * dt;
          if (this.stage === "contract" && this.scale <= 0.12) {
            this.current = this.target; this.age = 0; this.stage = "expand";
            for (const key of states) this.labels[key] = key === this.current ? 1 : 0;
          } else if (this.stage === "expand" && Math.abs(1 - this.scale) < 0.002 && Math.abs(this.velocity) < 0.03) {
            this.scale = 1; this.velocity = 0; this.stage = "rest";
          }
        } else if (this.stage === "blend" && Math.abs(this.speed - speeds[this.current]) < 0.005 &&
                   Math.abs(this.activity - (activeCenter(this.current) ? 1 : 0)) < 0.005) {
          this.stage = "rest";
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
