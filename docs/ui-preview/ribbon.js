/* Ribbon orb concept: browser prototype. Draws with ribbon-model.js and wires the controls,
 * hold-to-talk flow and optional microphone. Nothing here is sent anywhere. */
(function () {
  "use strict";
  const M = PebbleRibbon;
  const $ = id => document.getElementById(id);
  const canvas = $("ribbon-puck"), ctx = canvas.getContext("2d");
  const image = ctx.createImageData(M.SIZE, M.SIZE);
  image.data.set(M.blank());
  const STORE = "pebble-ribbon-v1";
  const load = () => { try { return M.normalize(JSON.parse(localStorage.getItem(STORE))); } catch { return M.defaults(); } };
  const save = () => { try { localStorage.setItem(STORE, JSON.stringify(config)); } catch { /* private window */ } };

  let config = load();
  const ribbon = new M.Ribbon(config);
  let paused = document.body.classList.contains("paused"), visible = true, raf = 0, last = 0, dirty = true;
  let flow = null; // hold-to-talk sequence timers
  let mic = null; // { stream, audio, analyser, time, freq }
  const env = new Float32Array(M.MAX_STRANDS);

  /* ---------- states and hold to talk ---------- */
  const stateButtons = [...document.querySelectorAll("[data-ribbon-state]")];
  const status = $("ribbon-status");
  const labels = {
    idle: "Idle · slow drift",
    listening: () => mic ? "Listening · following your microphone" : "Listening · simulated voice (turn on the microphone to use yours)",
    thinking: "Thinking · strands gather and speed up",
    talking: "Talking · following a simulated reply voice",
  };
  function setState(state, fromFlow) {
    if (!fromFlow) clearFlow();
    ribbon.request(state);
    for (const b of stateButtons) b.setAttribute("aria-pressed", String(b.dataset.ribbonState === state));
    const label = labels[state];
    status.textContent = typeof label === "function" ? label() : label;
    wake();
  }
  function clearFlow() { if (flow) { flow.forEach(clearTimeout); flow = null; } }
  for (const b of stateButtons) b.addEventListener("click", () => setState(b.dataset.ribbonState));

  const hold = $("ribbon-hold");
  let holding = false;
  function press(e) {
    if (e) e.preventDefault();
    if (holding) return;
    holding = true; hold.classList.add("held"); hold.textContent = "Release to send";
    setState("listening");
  }
  function release() {
    if (!holding) return;
    holding = false; hold.classList.remove("held"); hold.textContent = "Hold to talk";
    setState("thinking", true);
    flow = [
      setTimeout(() => setState("talking", true), 1400),
      setTimeout(() => setState("idle", true), 1400 + 5200),
    ];
  }
  hold.addEventListener("pointerdown", e => { hold.setPointerCapture(e.pointerId); press(e); });
  hold.addEventListener("pointerup", release);
  hold.addEventListener("pointercancel", release);
  hold.addEventListener("keydown", e => { if ((e.key === " " || e.key === "Enter") && !e.repeat) press(e); });
  hold.addEventListener("keyup", e => { if (e.key === " " || e.key === "Enter") release(); });
  hold.addEventListener("blur", release);

  /* ---------- microphone ---------- */
  const micButton = $("ribbon-mic"), micStatus = $("ribbon-mic-status"), meterBar = $("ribbon-meter");
  const meter = { set value(v) { meterBar.style.width = Math.round(v * 100) + "%"; } };
  const bandsBox = $("ribbon-bands");
  async function toggleMic() {
    if (mic) { stopMic(); return; }
    if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
      micStatus.textContent = "This browser can't share a microphone here. Open the page in Chrome.";
      return;
    }
    micStatus.textContent = "Asking for the microphone…";
    try {
      const stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } });
      const audio = new (window.AudioContext || window.webkitAudioContext)();
      const analyser = audio.createAnalyser();
      analyser.fftSize = 1024; analyser.smoothingTimeConstant = 0;
      audio.createMediaStreamSource(stream).connect(analyser);
      mic = { stream, audio, analyser, time: new Float32Array(analyser.fftSize), freq: new Uint8Array(analyser.frequencyBinCount) };
      micButton.textContent = "Turn microphone off"; micButton.setAttribute("aria-pressed", "true");
      micStatus.textContent = "Microphone on. Hold to talk and speak. Audio stays in this browser.";
      if (ribbon.state === "listening") setState("listening", true);
    } catch (err) {
      micStatus.textContent = err && err.name === "NotAllowedError"
        ? "Microphone blocked. Allow it in the browser's site settings, then try again."
        : "Couldn't open a microphone (" + (err && err.name || "error") + ").";
    }
  }
  function stopMic() {
    if (!mic) return;
    mic.stream.getTracks().forEach(t => t.stop());
    mic.audio.close();
    mic = null;
    micButton.textContent = "Use my microphone"; micButton.setAttribute("aria-pressed", "false");
    micStatus.textContent = "Microphone off. Listening uses a simulated voice.";
    meter.value = 0;
  }
  micButton.addEventListener("click", toggleMic);

  // One level per strand. "Bands" splits 120 Hz–4 kHz into log-spaced slices, top strand = lowest.
  function readLevels(dt) {
    const n = config.colors.length, perBand = bandsBox.checked;
    const targets = new Float32Array(n);
    if (ribbon.state === "listening" && mic) {
      mic.analyser.getFloatTimeDomainData(mic.time);
      let sum = 0; for (const s of mic.time) sum += s * s;
      const overall = M.levelFromRms(Math.sqrt(sum / mic.time.length));
      meter.value = overall;
      if (perBand) {
        mic.analyser.getByteFrequencyData(mic.freq);
        const hz = mic.audio.sampleRate / mic.analyser.fftSize;
        for (let i = 0; i < n; i++) {
          const lo = 120 * Math.pow(4000 / 120, i / n), hi = 120 * Math.pow(4000 / 120, (i + 1) / n);
          let peak = 0;
          for (let k = Math.floor(lo / hz); k <= Math.ceil(hi / hz) && k < mic.freq.length; k++) peak = Math.max(peak, mic.freq[k]);
          targets[i] = Math.min(1, overall * 0.5 + Math.max(0, (peak - 90) / 120));
        }
      } else targets.fill(overall);
    } else if (ribbon.state === "listening" || ribbon.state === "talking") {
      const t = performance.now() / 1000 + (ribbon.state === "talking" ? 7.3 : 0);
      for (let i = 0; i < n; i++) targets[i] = M.simulatedVoice(t, perBand ? i * 0.6 : 0);
      if (mic) meter.value = 0;
    } else if (mic) meter.value = 0;
    for (let i = 0; i < n; i++) env[i] = M.follow(env[i], targets[i], dt);
    for (let i = n; i < M.MAX_STRANDS; i++) env[i] = 0;
    ribbon.setLevels(env);
  }

  /* ---------- strands list ---------- */
  const list = $("ribbon-strands"), addButton = $("ribbon-add");
  const position = (i, n) => i === 0 ? "Top" : i === n - 1 ? "Bottom" : "Strand " + (i + 1);
  function renderList(focusIndex, focusRole) {
    list.textContent = "";
    const n = config.colors.length;
    config.colors.forEach((color, i) => {
      const li = document.createElement("li");
      li.className = "strand"; li.dataset.index = i;
      li.innerHTML = `
        <button type="button" class="handle" aria-label="Drag ${position(i, n)} strand to reorder" title="Drag to reorder">⠿</button>
        <input type="color" value="${color}" aria-label="${position(i, n)} strand colour">
        <span class="strand-name">${position(i, n)}</span>
        <button type="button" class="mini" data-role="up" aria-label="Move ${position(i, n)} strand up" ${i === 0 ? "disabled" : ""}>↑</button>
        <button type="button" class="mini" data-role="down" aria-label="Move ${position(i, n)} strand down" ${i === n - 1 ? "disabled" : ""}>↓</button>
        <button type="button" class="mini" data-role="remove" aria-label="Remove ${position(i, n)} strand" ${n <= M.MIN_STRANDS ? "disabled" : ""}>✕</button>`;
      li.querySelector("input").addEventListener("input", e => { config.colors[i] = e.target.value; apply(); });
      li.querySelector("[data-role=up]").addEventListener("click", () => reorder(i, i - 1, "up"));
      li.querySelector("[data-role=down]").addEventListener("click", () => reorder(i, i + 1, "down"));
      li.querySelector("[data-role=remove]").addEventListener("click", () => {
        config.colors.splice(i, 1); apply(); renderList(Math.min(i, config.colors.length - 1), "input");
      });
      dragHandle(li.querySelector(".handle"), i);
      list.appendChild(li);
    });
    addButton.disabled = n >= M.MAX_STRANDS;
    if (focusIndex != null) {
      const target = list.children[focusIndex];
      const el = target && (target.querySelector(`[data-role=${focusRole}]:not([disabled])`) || target.querySelector("input"));
      if (el) el.focus();
    }
  }
  function reorder(from, to, role) {
    if (to < 0 || to >= config.colors.length) return;
    config.colors = M.move(config.colors, from, to); apply(); renderList(to, role);
  }
  function dragHandle(handle, index) {
    handle.addEventListener("pointerdown", e => {
      e.preventDefault();
      handle.setPointerCapture(e.pointerId);
      let current = index;
      const item = () => list.children[current];
      item().classList.add("dragging");
      const moveTo = ev => {
        const rows = [...list.children];
        let to = rows.length - 1;
        for (let i = 0; i < rows.length; i++) {
          const r = rows[i].getBoundingClientRect();
          if (ev.clientY < r.top + r.height / 2) { to = i; break; }
        }
        if (to !== current) {
          const moving = item();
          list.insertBefore(moving, to > current ? rows[to].nextSibling : rows[to]);
          config.colors = M.move(config.colors, current, to); current = to; apply();
        }
      };
      const done = () => {
        handle.removeEventListener("pointermove", moveTo);
        handle.removeEventListener("pointerup", done);
        handle.removeEventListener("pointercancel", done);
        renderList(current, "handle");
        const h = list.children[current] && list.children[current].querySelector(".handle");
        if (h) h.focus();
      };
      handle.addEventListener("pointermove", moveTo);
      handle.addEventListener("pointerup", done);
      handle.addEventListener("pointercancel", done);
    });
    handle.addEventListener("keydown", e => {
      if (e.key === "ArrowUp") { e.preventDefault(); reorder(index, index - 1, "handle"); list.children[index - 1]?.querySelector(".handle").focus(); }
      if (e.key === "ArrowDown") { e.preventDefault(); reorder(index, index + 1, "handle"); list.children[index + 1]?.querySelector(".handle").focus(); }
    });
  }
  addButton.addEventListener("click", () => {
    if (config.colors.length >= M.MAX_STRANDS) return;
    const spare = ["#ffffff", "#5bff9d", "#ff5cd6", "#ffd25a", "#38d6ff", "#8a5cff"].find(c => !config.colors.includes(c)) || "#ffffff";
    config.colors.push(spare); apply(); renderList(config.colors.length - 1, "input");
  });

  /* ---------- sliders, presets, device view ---------- */
  const sliders = M.SLIDERS.map(key => ({ key, input: $("ribbon-" + key), out: $("ribbon-" + key + "-value") }));
  for (const s of sliders) s.input.addEventListener("input", () => { config[s.key] = Number(s.input.value); apply(); });
  function syncSliders() { for (const s of sliders) { s.input.value = config[s.key]; s.out.textContent = config[s.key]; } }

  const preset = $("ribbon-preset");
  for (const [key, p] of Object.entries(M.PRESETS)) preset.add(new Option(p.name, key));
  preset.add(new Option("Custom", "custom"));
  preset.addEventListener("change", () => {
    if (preset.value === "custom") return;
    config = M.normalize(M.PRESETS[preset.value]); apply(); renderList();
  });
  function syncPreset() {
    const match = Object.entries(M.PRESETS).find(([, p]) => JSON.stringify(M.normalize(p)) === JSON.stringify(config));
    preset.value = match ? match[0] : "custom";
  }
  const device = $("ribbon-device"), cost = $("ribbon-cost");
  device.addEventListener("change", () => wake(true));

  const payload = $("ribbon-payload"), payloadSize = $("ribbon-payload-size");
  function syncPayload() {
    const bytes = M.encode(config);
    payload.value = JSON.stringify(config);
    payloadSize.textContent = `${bytes.length} bytes on the puck: ` + [...bytes].map(b => b.toString(16).padStart(2, "0")).join(" ");
  }
  $("ribbon-copy").addEventListener("click", async () => {
    try { await navigator.clipboard.writeText(payload.value); $("ribbon-copy").textContent = "Copied"; }
    catch { payload.select(); $("ribbon-copy").textContent = "Selected · press ⌘C"; }
    setTimeout(() => { $("ribbon-copy").textContent = "Copy settings"; }, 1600);
  });
  payload.addEventListener("change", () => {
    try { config = M.normalize(JSON.parse(payload.value)); apply(); renderList(); }
    catch { syncPayload(); }
  });
  $("ribbon-reset").addEventListener("click", () => { config = M.defaults(); apply(); renderList(); });

  function apply() {
    config = M.normalize(config);
    ribbon.setConfig(config);
    syncSliders(); syncPreset(); syncPayload(); save();
    wake(true);
  }

  /* ---------- drawing loop ---------- */
  let costShown = 0, worst = 0;
  function draw(now) {
    raf = 0;
    const dt = last ? Math.min(0.1, (now - last) / 1000) : 1 / 60;
    last = now;
    if (!paused) { readLevels(dt); ribbon.advance(dt); }
    const band = ribbon.render(image.data, { rgb565: device.checked });
    ctx.putImageData(image, 0, 0);
    worst = Math.max(worst * 0.995, band.bytes);
    if (dirty || now - costShown > 250) {
      costShown = now;
      cost.textContent = `This frame changes rows ${band.sentTop}–${band.sentBottom}: ${(band.bytes / 1024).toFixed(0)} KB of the panel's 424 KB (${Math.round(band.bytes / (466 * 466 * 2) * 100)}%). Recent peak ${(worst / 1024).toFixed(0)} KB.`;
    }
    dirty = false;
    if (!paused && visible && !document.hidden) raf = requestAnimationFrame(draw);
    else last = 0;
  }
  function wake(redraw) {
    if (redraw) dirty = true;
    if (!raf && visible && !document.hidden && (!paused || dirty)) raf = requestAnimationFrame(draw);
  }
  window.addEventListener("gallery-motion", e => { paused = e.detail.paused; last = 0; wake(true); });
  document.addEventListener("visibilitychange", () => { last = 0; wake(true); });
  new IntersectionObserver(entries => { visible = entries[0].isIntersecting; last = 0; wake(true); }).observe(canvas);

  renderList(); syncSliders(); syncPreset(); syncPayload();
  setState("idle");
})();
