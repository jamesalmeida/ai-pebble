/* Startup options for the ribbon orb: four looping previews. Browser prototype only. */
(function () {
  "use strict";
  const M = PebbleRibbon, S = PebbleRibbonStartup;
  const grid = document.getElementById("rs-grid");
  if (!grid) return;
  const muted = "#92a3a8";
  const durations = { quick: 1, typical: 3, slow: 8 };
  let setupSeconds = durations.typical, theme = M.normalize(M.PRESETS.clip);
  let paused = document.body.classList.contains("paused"), visible = true, raf = 0, last = 0, clock = 0;
  const AFTER = 4.5, GAP = 0.6; // seconds of Idle after ready, then black before replaying

  const cards = S.options.map(option => {
    const fig = document.createElement("figure");
    fig.className = "rs-card";
    fig.innerHTML = `<div class="puck-frame rs-frame"><canvas width="466" height="466" role="img"
      aria-label="${option.name} startup preview"></canvas></div>
      <figcaption><strong>${option.name}</strong><span>${option.summary}</span></figcaption>`;
    grid.appendChild(fig);
    const canvas = fig.querySelector("canvas"), ctx = canvas.getContext("2d");
    const image = ctx.createImageData(466, 466);
    image.data.set(M.blank());
    return { option, ctx, image, ribbon: new M.Ribbon(theme) };
  });

  function restart() {
    clock = 0;
    for (const c of cards) { c.ribbon = new M.Ribbon(theme); c.image.data.set(M.blank()); }
    wake();
  }

  function caption(ctx, text, alpha, y, size) {
    if (alpha <= 0.01) return;
    ctx.globalAlpha = alpha;
    ctx.fillStyle = muted;
    ctx.font = `${size}px "Atkinson Preview", sans-serif`;
    ctx.textAlign = "center";
    ctx.fillText(text, 233, y);
    ctx.globalAlpha = 1;
  }

  function drawCard(c, t, dt) {
    const cycle = setupSeconds + c.option.settle + AFTER;
    if (t > cycle) { // short black gap, like powering on again
      c.ctx.fillStyle = "#000"; c.ctx.fillRect(0, 0, 466, 466);
      return;
    }
    c.ribbon.advance(dt);
    const pose = c.option.pose(t, setupSeconds);
    const opts = S.apply(c.ribbon, pose);
    for (let p = 0; p < c.image.data.length; p += 4) { c.image.data[p] = c.image.data[p + 1] = c.image.data[p + 2] = 0; }
    c.ribbon.top = 0; c.ribbon.bottom = 0;
    c.ribbon.render(c.image.data, opts);
    c.ctx.putImageData(c.image, 0, 0);
    caption(c.ctx, "Starting up", pose.captions.starting, 372, 24);
    caption(c.ctx, "Hold to talk", pose.captions.hold, 372, 24);
  }

  function frame(now) {
    raf = 0;
    const dt = last ? Math.min(0.1, (now - last) / 1000) : 1 / 60;
    last = now;
    if (!paused) clock += dt;
    const total = setupSeconds + Math.max(...cards.map(c => c.option.settle)) + AFTER + GAP;
    if (clock > total) restart();
    for (const c of cards) drawCard(c, clock, paused ? 0 : dt);
    const ready = clock >= setupSeconds;
    status.textContent = ready ? "Ready · handing over to Idle" : `Starting up · setup finishes at ${setupSeconds} s`;
    if (!paused && visible && !document.hidden) raf = requestAnimationFrame(frame);
    else last = 0;
  }
  function wake() { if (!raf && visible && !document.hidden) raf = requestAnimationFrame(frame); }

  const status = document.getElementById("rs-status");
  for (const b of document.querySelectorAll("[data-rs-duration]")) {
    b.addEventListener("click", () => {
      setupSeconds = durations[b.dataset.rsDuration];
      for (const o of document.querySelectorAll("[data-rs-duration]")) o.setAttribute("aria-pressed", String(o === b));
      restart();
    });
  }
  const themeSelect = document.getElementById("rs-theme");
  for (const [key, p] of Object.entries(M.PRESETS)) themeSelect.add(new Option(p.name, key));
  themeSelect.addEventListener("change", () => { theme = M.normalize(M.PRESETS[themeSelect.value]); restart(); });
  document.getElementById("rs-replay").addEventListener("click", restart);

  window.addEventListener("gallery-motion", e => { paused = e.detail.paused; last = 0; wake(); });
  document.addEventListener("visibilitychange", () => { last = 0; wake(); });
  new IntersectionObserver(entries => { visible = entries.some(e => e.isIntersecting); last = 0; wake(); }).observe(grid);
  restart();
})();
