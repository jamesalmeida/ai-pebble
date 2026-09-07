(function () {
  "use strict";
  const canvas = document.getElementById("transition-puck");
  const ctx = canvas.getContext("2d");
  const model = new PebbleMotion.Motion();
  const controls = [...document.querySelectorAll("[data-puck-state]")];
  const status = document.getElementById("puck-status");
  const sequenceButton = document.getElementById("puck-sequence");
  const duration = document.getElementById("puck-duration");
  const durationValue = document.getElementById("puck-duration-value");
  let paused = document.body.classList.contains("paused"), visible = true;
  let last = 0, raf = 0, sequence = null, lastStatus = "";
  const clamp = n => Math.max(0, Math.min(1, n));
  const smooth = n => { n = clamp(n); return n * n * (3 - 2 * n); };
  const ink = "#e8efef", accent = "#77d7d7", muted = "#92a3a8";

  function disc(x, y, r, color) {
    ctx.fillStyle = color; ctx.beginPath(); ctx.arc(x, y, r, 0, Math.PI * 2); ctx.fill();
  }
  function glow(x, y, radius, alpha) {
    const gradient = ctx.createRadialGradient(x, y, 2, x, y, radius);
    gradient.addColorStop(0, `rgba(90,205,231,${alpha})`);
    gradient.addColorStop(0.45, `rgba(36,108,145,${alpha * 0.23})`);
    gradient.addColorStop(1, "rgba(3,9,15,0)");
    disc(x, y, radius, gradient);
  }
  function ribbons() {
    // Every normal state shares the SAME outer orbit. Speed blends continuously.
    const phase = model.phase;
    const breathe = Math.sin(model.time * 0.9) * 5;
    const paths = [];
    for (let band = 0; band < 3; band++) {
      const rotation = phase + band * Math.PI * 2 / 3;
      const co = Math.cos(rotation), si = Math.sin(rotation);
      const path = new Path2D();
      for (let i = 0; i < 192; i++) {
        const angle = i * Math.PI * 2 / 192;
        const radius = 98 + band * 8 + breathe + Math.sin(angle * 3 + phase * 2 + band) * 5;
        const x = Math.cos(angle) * radius;
        const y = Math.sin(angle) * radius * (0.635 + band * 0.069);
        const px = x * co - y * si, py = x * si + y * co;
        if (i === 0) path.moveTo(px, py); else path.lineTo(px, py);
      }
      path.closePath(); paths.push(path);
    }
    ctx.lineJoin = ctx.lineCap = "round";
    for (const path of paths) {
      ctx.strokeStyle = "rgba(26,77,112,.28)"; ctx.lineWidth = 8; ctx.stroke(path);
    }
    paths.forEach((path, i) => {
      const gradient = ctx.createLinearGradient(-120, -100, 120, 100);
      gradient.addColorStop(0, i === 1 ? "#7fcfe8" : "#779cf5");
      gradient.addColorStop(0.55, "#6395ed"); gradient.addColorStop(1, "#82dfdf");
      ctx.strokeStyle = gradient; ctx.lineWidth = 3; ctx.stroke(path);
    });
  }
  function ignition() {
    const arrival = smooth(model.age / 1.2), phase = model.phase;
    for (let i = 0; i < 16; i++) {
      const angle = i * Math.PI / 8 + phase / 3;
      const r = 30 + (1 - arrival) * (62 + i % 3 * 10);
      disc(Math.cos(angle) * r, Math.sin(angle) * r, 2 + (1 - arrival) * 2,
        i % 2 ? "#77d7d7" : "#779cf5");
    }
    ctx.save(); ctx.rotate(phase);
    ctx.strokeStyle = "#234a65"; ctx.lineWidth = 2;
    ctx.beginPath(); ctx.ellipse(0, 0, 58 + arrival * 42, 33 + arrival * 24, 0, 0, Math.PI * 2); ctx.stroke();
    ctx.restore();
  }
  function render() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const size = Math.round(466 * dpr);
    if (canvas.width !== size) canvas.width = canvas.height = size;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0); ctx.clearRect(0, 0, 466, 466);
    ctx.save(); ctx.beginPath(); ctx.arc(233, 233, 233, 0, Math.PI * 2); ctx.clip();
    ctx.fillStyle = "#000"; ctx.fillRect(0, 0, 466, 466);
    const reveal = smooth((model.scale - 0.15) / 0.7);
    // One luminous core survives every state handoff. Geometry and captions
    // are invisible when the current state swaps, so there is no hard cut.
    glow(233, 233, 44 + 30 * reveal, 0.24 + 0.22 * (1 - reveal));
    ctx.save(); ctx.translate(233, 233); ctx.scale(model.scale, model.scale);
    ctx.globalAlpha = reveal;
    if (model.current === "startup") ignition(); else ribbons();
    ctx.restore();
    const arrival = smooth(model.age / 1.2);
    const coreRadius = 6 + (model.current === "startup" ? 22 * arrival : 1) * reveal;
    glow(233, 233, coreRadius + 20, 0.42 * (1 - model.activity * 0.65));
    ctx.save(); ctx.globalAlpha = 1 - model.activity;
    disc(233, 233, coreRadius, accent); disc(232, 232, Math.max(3, coreRadius * 0.42), ink);
    ctx.restore();
    if (model.activity > 0.001) {
      ctx.save(); ctx.globalAlpha = reveal * model.activity;
      ctx.translate(233, 233); ctx.scale(model.scale, model.scale);
      // A compact voice-like waveform field, decorative rather than a meter.
      // The outer orbit is untouched; only these traces fade between states.
      for (let trace = 0; trace < 3; trace++) {
        const phase = model.time * 5 + trace * 1.4;
        ctx.beginPath();
        for (let i = 0; i <= 112; i++) {
          const u = i / 112, x = (u - 0.5) * 112;
          const envelope = Math.pow(Math.sin(u * Math.PI), 1.4);
          const energy = 0.7 + 0.3 * Math.sin(model.time * 2.3 + trace);
          const y = Math.sin(u * Math.PI * 6 - phase) * envelope * (trace === 1 ? 25 : 19) * energy;
          if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
        }
        ctx.strokeStyle = trace === 1 ? ink : trace === 0 ? accent : "#779cf5";
        ctx.lineWidth = trace === 1 ? 2.5 : 1.8;
        ctx.lineCap = "round"; ctx.stroke();
      }
      ctx.restore();
    }
    ctx.save(); ctx.globalAlpha = reveal; ctx.textAlign = "center";
    ctx.fillStyle = muted; ctx.font = '22px "Atkinson Preview", sans-serif';
    const label = { startup: "Starting up", idle: "Hold to talk", listening: "Listening", thinking: "Let's find out", talking: "Speaking" };
    for (const state of PebbleMotion.states) {
      ctx.globalAlpha = reveal * model.labels[state];
      ctx.fillText(label[state], 233, 392);
    }
    ctx.globalAlpha = reveal * model.labels.listening;
    ctx.font = '18px "Atkinson Preview", sans-serif'; ctx.fillText("Release to send", 233, 426);
    ctx.restore(); ctx.restore();
    controls.forEach(button => button.setAttribute("aria-pressed", String(button.dataset.puckState === model.target)));
    const descriptions = { startup: "Startup → Idle automatically", idle: "Idle · slow, complete orbit", listening: "Listening · slower orbit, active center waveforms", thinking: "Thinking · faster orbit, quiet center", talking: "Talking · slower orbit, center waveforms return" };
    const text = model.stage === "rest" ? descriptions[model.current] : `Transitioning to ${model.target}`;
    if (text !== lastStatus) { status.textContent = text; lastStatus = text; }
  }
  function stopSequence() { sequence = null; sequenceButton.textContent = "Play full sequence"; }
  function tick(now) {
    raf = 0;
    if (paused || document.hidden || !visible) { last = 0; return; }
    const dt = last ? Math.min((now - last) / 1000, 0.05) : 0;
    last = now; model.advance(dt);
    if (sequence) {
      sequence.elapsed += dt;
      const step = sequence.steps[0];
      if (step && sequence.elapsed >= step.at) {
        model.request(step.state); sequence.steps.shift();
      } else if (!step && model.stage === "rest") stopSequence();
    }
    render(); raf = requestAnimationFrame(tick);
  }
  function wake() {
    render();
    if (!raf && !paused && !document.hidden && visible) raf = requestAnimationFrame(tick);
  }
  controls.forEach(button => button.addEventListener("click", () => {
    stopSequence(); model.request(button.dataset.puckState, paused); wake();
  }));
  duration.addEventListener("input", () => {
    model.duration = Number(duration.value); durationValue.textContent = `${duration.value} ms`;
  });
  sequenceButton.addEventListener("click", () => {
    if (sequence) { stopSequence(); return; }
    if (paused) window.setGalleryPaused(false);
    model.request("startup");
    sequence = { elapsed: 0, steps: [{ at: 4, state: "listening" }, { at: 6.5, state: "thinking" }, { at: 9, state: "talking" }, { at: 12.5, state: "idle" }] };
    sequenceButton.textContent = "Stop sequence"; wake();
  });
  window.addEventListener("gallery-motion", event => {
    paused = event.detail.paused;
    if (raf) cancelAnimationFrame(raf); raf = 0; last = 0; wake();
  });
  document.addEventListener("visibilitychange", () => {
    if (raf) cancelAnimationFrame(raf); raf = 0; last = 0; wake();
  });
  new IntersectionObserver(entries => {
    visible = entries[0].isIntersecting;
    if (!visible && raf) { cancelAnimationFrame(raf); raf = 0; last = 0; }
    wake();
  }).observe(canvas);
  document.fonts.ready.then(wake); wake();
})();
