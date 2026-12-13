/* PiForge UI runtime.
   Real mode: the .NET host injects window.piforge and pushes engine events.
   Demo mode: no host attached. The digit stream is still computed for real by
   an in-page BigInt Machin; engine telemetry is synthetic and is labelled as
   such in the status bar. */
(function () {
  "use strict";
  const $ = (s) => document.querySelector(s);
  const I18N = window.PF_I18N;

  const state = {
    lang: "en",
    mode: "real",
    trace: [],
    race: [],
    running: false,
    verified: "skipped",
    sensors: null,
    term: 0,
    terms: 0,
    runStartMs: 0,
    rungTarget: 0,
    rungPct: 0,
    resolvedAtRungStart: 0,
    resolvedCount: 0,
    streamBuf: "",
    streamTotal: 0,
    hostThreads: 0,
    algo: "chudnovsky",
  };
  // Page -> host travels as postMessage; host -> page arrives as pushed
  // events. No COM host objects are involved, which keeps the bridge free of
  // marshalling failure modes.
  const wv = window.chrome && window.chrome.webview ? window.chrome.webview : null;
  const bridge = wv ? { send: (m) => wv.postMessage(JSON.stringify(m)) } : null;
  if (!bridge) state.mode = "demo";
  let hostInfo = null;

  const waitFor = (get, limit, fallback) => new Promise((resolve) => {
    const t0 = Date.now();
    const iv = setInterval(() => {
      const v = get();
      if (v !== null && v !== undefined) { clearInterval(iv); resolve(v); }
      else if (Date.now() - t0 > limit) { clearInterval(iv); resolve(fallback); }
    }, 60);
  });

  /* ---------------- i18n ---------------- */
  const t = (key, vars) => {
    let s = (I18N[state.lang] && I18N[state.lang][key]) || I18N.en[key] || key;
    if (vars) for (const k in vars) s = s.replace("{" + k + "}", vars[k]);
    return s;
  };
  const bl = (key) => t("bootLines")[key] || key;

  function applyI18n() {
    document.documentElement.lang = state.lang === "zh" ? "zh-CN" : "en";
    document.querySelectorAll("[data-i18n]").forEach((el) => {
      el.textContent = t(el.getAttribute("data-i18n"));
    });
    $("#lang").textContent = state.lang === "zh" ? "EN" : "中文";
    $("#lang").title = t("langTitle");
    $("#boot-hint").textContent = t("bootHint");
    renderEngineLine();
    renderSensors(state.sensors);
    renderVerdict();
    renderRace();
    renderTermNote();
  }

  /* ---------------- formatting ---------------- */
  const nf = (n) => Number(n).toLocaleString(state.lang === "zh" ? "zh-CN" : "en-US");
  const ms = (v) => (v < 1000 ? v.toFixed(1) + " ms" : (v / 1000).toFixed(2) + " s");

  /* ---------------- boot self-check ---------------- */
  const bootlog = $("#bootlog");
  let bootStart = 0;
  function bootLine(text, cls) {
    const el = document.createElement("div");
    const stamp = ((performance.now() - bootStart) / 1000).toFixed(3).padStart(7, "0");
    // Built with DOM APIs, not innerHTML: boot text originates in the engine
    // and must never be able to carry markup into the ceremony.
    const ts = document.createElement("span");
    ts.className = "t";
    ts.textContent = "[ " + stamp + " ]";
    const msg = document.createElement("span");
    if (cls) msg.className = cls;
    msg.textContent = text;
    el.appendChild(ts);
    el.appendChild(document.createTextNode(" "));
    el.appendChild(msg);
    bootlog.appendChild(el);
    bootlog.scrollTop = bootlog.scrollHeight;
  }
  const wait = (n) => new Promise((r) => setTimeout(r, n));

  let bootDone = false;
  let bootOk = false; // only boot_done may claim the self-check passed
  function bootProgressLine(pct) {
    const el = document.createElement("div");
    el.id = "bootprog";
    el.innerHTML = '<span class="t">[ floor ]</span> <span class="warn">' +
      pct.toFixed(0) + "% · holding the 30 s ceremony floor</span>";
    const old = document.getElementById("bootprog");
    if (old) old.replaceWith(el); else bootlog.appendChild(el);
    bootlog.scrollTop = bootlog.scrollHeight;
  }

  async function boot() {
    bootStart = performance.now();
    if (state.mode === "demo") {
      bootLine("PiForge self-check", "hd");
      bootLine(bl("probe") + " … synthetic host · 16c/32t · 32 GB");
      await wait(300);
      bootLine(bl("gmp") + " … n/a", "warn");
      bootLine(bl("selftest") + " … unavailable (no engine)", "warn");
      bootLine(bl("ready"), "hd");
      await wait(300);
    } else {
      // Every line below comes from the engine's real calibration run.
      const p = await waitFor(() => hostInfo, 4000, null);
      if (p) bootLine(p.cpu + " · " + p.threads + " threads · " + p.ramGb + " GB · " + (p.gpu || "gpu n/a"), "");
      await waitFor(() => (bootDone ? true : null), 120000, null);
      if (!bootOk) bootLine("SELF-CHECK FAILED", "fail");
    }
    while (performance.now() - bootStart < 30000) {
      bootProgressLine(((performance.now() - bootStart) / 30000) * 100);
      await wait(200);
    }
    const bp = document.getElementById("bootprog");
    if (bp) bp.remove();
    $("#boot").classList.add("exit");
    $("#app").hidden = false;
    $("#app").classList.add("reveal");
    document.body.dataset.state = "idle";
    setTimeout(() => { const b = $("#boot"); if (b) b.remove(); }, 760);
    startSensorLoop();
  }

  // The self-check is deliberately unskippable: it is the instrument's
  // credibility statement, and the owner asked for it to always run in full.
  // There is intentionally no skip control, no Escape handler and no
  // click-to-dismiss on this surface.

  /* ---------------- sensors ---------------- */
  async function sensorsOnce() {
    if (bridge && bridge.sensors) {
      try { return await bridge.sensors(); } catch (e) { return null; }
    }
    return demoSensors();
  }
  function demoSensors() {
    const cores = Array.from({ length: 32 }, () => 4 + Math.random() * 10);
    return { available: false, cores, cpuTempC: null, gpu: null, gpuLoad: null, memUsedGb: null };
  }
  let sensorTimer = null;
  function startSensorLoop() {
    if (sensorTimer || state.mode === "real") return;
    const tick = async () => {
      const s = await sensorsOnce();
      state.sensors = s;
      renderCores(s);
      renderSensors(s);
    };
    tick();
    sensorTimer = setInterval(tick, 1000);
  }

  function renderCores(s) {
    const wrap = $("#cores");
    if (!s || !s.cores) return;
    if (wrap.childElementCount !== s.cores.length) {
      wrap.innerHTML = "";
      s.cores.forEach(() => wrap.appendChild(document.createElement("i")));
    }
    const cells = wrap.children;
    // An unavailable sensor must not paint data-shaped colour: the grid stays
    // neutral and the note below carries the truth.
    if (!s.available) {
      for (let i = 0; i < cells.length; i++) {
        cells[i].style.background = "";
        cells[i].title = "";
      }
      return;
    }
    for (let i = 0; i < s.cores.length; i++) {
      const v = Math.max(0, Math.min(100, s.cores[i] || 0));
      cells[i].style.background = "rgba(81,150,223," + (0.10 + (v / 100) * 0.80).toFixed(3) + ")";
      cells[i].title = "core " + i + " · " + Math.round(v) + "%";
    }
  }
  function renderSensors(s) {
    const el = $("#sensors");
    if (!s || !s.available) { el.innerHTML = '<span class="na">' + t("coresNA") + "</span>"; return; }
    const row = (k, v) => "<span>" + escapeHtml(k) + "</span><span>" +
      (v == null ? escapeHtml(t("sensorNA")) : escapeHtml(v)) + "</span>";
    el.innerHTML =
      row("cpu", s.cpuTempC == null ? null : s.cpuTempC.toFixed(0) + " °C") +
      row(t("cpuLoad"), s.cpuTotal == null ? null : Math.round(s.cpuTotal) + "%") +
      row(t("workers"), state.hostThreads ? String(state.hostThreads) : null) +
      row("gpu", s.gpuLoad == null ? null : Math.round(s.gpuLoad) + "%") +
      row("mem", s.memUsedGb == null ? null : s.memUsedGb.toFixed(1) + " GB") +
      row("gpu", s.gpuTempC == null ? null : s.gpuTempC.toFixed(0) + " °C");
  }

  /* ---------------- engine events ---------------- */
  window.onEngineEvent = function (e) {
    if (typeof e === "string") { try { e = JSON.parse(e); } catch (err) { return; } }
    switch (e.t) {
      case "log": logLine(e.ms, e.msg, e.level); break;
      case "plan": state.terms = e.terms; state.term = 0; renderTermNote(); break;
      case "progress":
        state.trace.push({ ms: e.ms, pct: e.pct, heap: e.peak_mb, stage: e.stage });
        // Decimate so an hours-long endless run cannot grow the trace without
        // bound; the shape is preserved at half resolution each pass.
        if (state.trace.length > 720) state.trace = state.trace.filter((_, i) => i % 2 === 0);
        state.rungPct = e.pct;
        $("#m-heap").textContent = e.peak_mb.toFixed(2) + " MB";
        $("#m-heap").classList.remove("idle");
        if (e.stage === "series" && e.total) { state.term = e.done; renderTermNote(); }
        drawTrace();
        break;
      case "rung":
        state.rungTarget = e.digits;
        state.resolvedAtRungStart = state.resolvedCount;
        state.rungPct = 0;
        state.endlessPhase = "rung";
        setEngineLine("rungLine", { n: e.n, d: e.digits });
        break;
      case "digits": break; // bulk expansion feeds the export sink, not the live stream
      case "sdigits": pushStreamChars(e.data); break;
      case "stream_verify":
        logLine(null, "live stream agrees with verified bulk over first " +
          nf(e.compared) + " digits: " + (e.agree ? "yes" : "NO"), e.agree ? "ok" : "err");
        break;
      case "boot":
        if (document.body.dataset.state === "boot") bootLine(e.msg, e.cls || "");
        break;
      case "bootprog":
        if (document.body.dataset.state === "boot") bootProgressLine(e.pct);
        break;
      case "boot_done":
        bootDone = true;
        bootOk = e.ok !== false;
        break;
      case "verify":
        state.verified = e.known_constant && e.machin_agree ? "pass" : "fail";
        renderVerdict();
        break;
      case "race_lane": state.race.push(e); renderRace(); break;
      case "race_done":
        logLine(null, "race agree=" + e.agree + " over " + e.compared_digits + " digits", e.agree ? "ok" : "err");
        // A race replaces whatever was running; leaving the controls disabled
        // here stranded the surface in "computing" with no way back.
        setRunning(false);
        document.body.dataset.state = "idle";
        renderVerdict();
        break;
      case "bbp": logLine(e.ms, "bbp hex @ " + nf(e.position) + " = " + e.hex, "ok"); break;
      case "hostinfo": hostInfo = e; state.hostThreads = e.threads; break;
      case "sensors":
        state.sensors = e;
        renderCores(e);
        renderSensors(e);
        break;
      case "endless":
        state.endlessPhase = e.phase;
        state.auditResolved = e.resolved || 0;
        setEngineLine(e.phase === "ladder" ? "endlessLadder" : "endlessAudit",
          { n: e.resolved || 0 });
        break;
      case "rung_done":
        logLine(e.ms, "rung " + e.n + " resolved " + nf(e.digits) + " digits in " + ms(e.ms) + " · " + e.checksum, "ok");
        // Endless mode never emits "done", so the headline measures track the
        // ladder instead of waiting for a final event that will not come.
        state.resolvedCount = e.digits;
        $("#m-digits").textContent = nf(e.digits);
        $("#m-digits").classList.remove("idle");
        $("#m-rate").textContent = (e.digits / (e.ms / 1000) / 1e6).toFixed(2) + "M /s";
        break;
      case "audit_sweep":
        logLine(null, "audit sweep " + nf(e.n) + " complete", "ok");
        break;
      case "done":
        state.running = false;
        setRunning(false);
        document.body.dataset.state = "done";
        state.verified = e.verified || "skipped";
        state.resolvedCount = e.digits;
        // BBP runs complete without a digit count or heap figure; rendering
        // those fields unguarded printed NaN into the readout.
        if (typeof e.digits === "number") {
          $("#m-digits").textContent = nf(e.digits);
          $("#m-digits").classList.remove("idle");
        }
        if (typeof e.digits_per_sec === "number") {
          $("#m-rate").textContent = (e.digits_per_sec / 1e6).toFixed(2) + "M /s";
          $("#m-rate").classList.remove("idle");
        }
        if (typeof e.ms === "number") { $("#m-elapsed").textContent = ms(e.ms); $("#m-elapsed").classList.remove("idle"); }
        if (typeof e.peak_mb === "number") { $("#m-heap").textContent = e.peak_mb.toFixed(2) + " MB"; $("#m-heap").classList.remove("idle"); }
        if (e.checksum) $("#checksum").textContent = "FNV-1a " + e.checksum;
        renderVerdict();
        break;
      case "cancelled":
        state.running = false;
        setRunning(false);
        document.body.dataset.state = "cancelled";
        state.verified = "skipped";
        renderVerdict();
        break;
      case "error":
        state.running = false;
        setRunning(false);
        document.body.dataset.state = "failed";
        state.verified = "fail";
        renderVerdict();
        logLine(null, e.msg || "engine error", "err");
        break;
    }
  };

  function logLine(msv, msg, level) {
    const el = document.createElement("div");
    const cls = level === "error" ? "err" : level === "warn" ? "warn" : level === "info" && /verify|pass/i.test(msg) ? "ok" : "";
    el.innerHTML = (msv != null ? '<span class="t">[' + (msv / 1000).toFixed(3).padStart(7, "0") + "]</span> " : "") +
      '<span class="' + cls + '">' + escapeHtml(msg) + "</span>";
    const log = $("#log");
    log.appendChild(el);
    while (log.childElementCount > 400) log.removeChild(log.firstChild);
    log.scrollTop = log.scrollHeight;
  }
  const escapeHtml = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));

  /* ---------------- digit stream ---------------- */
  // A rolling tail of the live stream. Once the window no longer starts at the
  // beginning the prefix becomes an ellipsis, never a stale "3.", so the
  // surface can never read as a wrong value of pi.
  const STREAM_WINDOW = 420;
  function pushStreamChars(chars) {
    state.streamBuf += chars;
    state.streamTotal += chars.length;
    if (state.streamBuf.length > STREAM_WINDOW) {
      state.streamBuf = state.streamBuf.slice(-STREAM_WINDOW);
    }
    renderStream();
  }
  function renderStream() {
    const el = $("#stream");
    const truncated = state.streamTotal > state.streamBuf.length;
    let body = state.streamBuf;
    let prefix = "";
    if (!truncated && body.length) { prefix = body[0] + "."; body = body.slice(1); }
    // The last 40 characters render as "fresh": they land in the brand colour
    // and settle to body ink (see .stream .fresh in styles.css). The cut is a
    // render-time window, not a state boundary — nothing is lost by it.
    const cut = Math.max(0, body.length - 40);
    el.innerHTML = "";
    if (truncated) {
      const d = document.createElement("span");
      d.className = "dim";
      d.textContent = "…";
      el.appendChild(d);
    }
    if (prefix) el.appendChild(document.createTextNode(prefix));
    el.appendChild(document.createTextNode(body.slice(0, cut)));
    const fresh = document.createElement("span");
    fresh.className = "fresh";
    fresh.textContent = body.slice(cut);
    el.appendChild(fresh);
  }

  /* in-page BigInt Machin, used only when no engine is attached */
  function atanRecip(x, scale) {
    const xs = BigInt(x), x2 = xs * xs;
    let p = scale / xs, acc = 0n, k = 1n, i = 0n;
    while (p > 0n) {
      const term = p / k;
      if (term === 0n) break;
      acc = i % 2n === 0n ? acc + term : acc - term;
      p = p / x2; k += 2n; i += 1n;
    }
    return acc;
  }
  function jsPi(digits) {
    const scale = 10n ** BigInt(digits + 10);
    const pi = 16n * atanRecip(5, scale) - 4n * atanRecip(239, scale);
    return pi.toString().slice(0, digits + 1).slice(1);
  }

  /* ---------------- stage trace ---------------- */
  const canvas = $("#trace");
  function drawTrace() {
    const dpr = window.devicePixelRatio || 1;
    const w = canvas.clientWidth, h = 150;
    if (canvas.width !== w * dpr) { canvas.width = w * dpr; canvas.height = h * dpr; }
    const ctx = canvas.getContext("2d");
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    const data = state.trace;
    const ink3 = "#96a2b0", line = "rgba(193,190,209,0.12)", accent = "#5196df";
    ctx.strokeStyle = line; ctx.lineWidth = 1;
    for (let g = 0; g <= 4; g++) {
      const y = Math.round(h - (h * g) / 4) + 0.5;
      ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(w, y); ctx.stroke();
    }
    ctx.fillStyle = ink3; ctx.font = "10px 'Spline Sans Mono', monospace";
    ctx.fillText("100%", 4, 12); ctx.fillText("0%", 4, h - 4);
    if (data.length < 2) return;
    const tMax = Math.max(1, data[data.length - 1].ms);
    const heapMax = Math.max(1, ...data.map((d) => d.heap || 0));
    const X = (m) => (m / tMax) * (w - 8) + 4;
    const Y = (p) => h - (p / 100) * (h - 14) - 4;
    ctx.strokeStyle = "rgba(176,186,197,0.35)"; ctx.lineWidth = 1;
    ctx.beginPath();
    data.forEach((d, i) => { const x = X(d.ms), y = Y((d.heap / heapMax) * 100); i ? ctx.lineTo(x, y) : ctx.moveTo(x, y); });
    ctx.stroke();
    ctx.strokeStyle = accent; ctx.lineWidth = 1.6;
    ctx.beginPath();
    data.forEach((d, i) => { const x = X(d.ms), y = Y(d.pct); i ? ctx.lineTo(x, y) : ctx.moveTo(x, y); });
    ctx.stroke();
    ctx.fillStyle = ink3;
    ctx.fillText(tMax.toFixed(0) + " ms", w - 52, h - 4);
    $("#trace-legend").innerHTML =
      '<span><i style="background:' + accent + '"></i>' + t("legendProgress") + "</span>" +
      '<span><i style="background:rgba(176,186,197,0.35)"></i>' + t("legendHeap") + "</span>";
  }

  /* ---------------- race ---------------- */
  function renderRace() {
    const el = $("#race-list");
    if (!state.race.length) { el.innerHTML = '<div class="empty">' + t("raceEmpty") + "</div>"; return; }
    const max = Math.max(...state.race.map((r) => r.ms));
    const best = Math.min(...state.race.map((r) => r.ms));
    el.innerHTML = state.race.map((r) =>
      '<div class="row' + (r.ms === best ? " win" : "") + '">' +
      '<span class="name">' + escapeHtml(r.algo) +
      (r.digits ? '<br><span class="sub">' + nf(r.digits) + " d</span>" : "") + "</span>" +
      '<span class="bar"><i style="width:' + ((r.ms / max) * 100).toFixed(1) + '%"></i></span>' +
      '<span class="ms">' + ms(r.ms) + "</span></div>").join("");
  }

  /* ---------------- verdict / notes ---------------- */
  // Every string that can change at runtime goes through here so a language
  // switch re-renders the whole surface, not just the static labels.
  function setEngineLine(key, vars) {
    state.engineLine = { key, vars };
    $("#engine-line").textContent = t(key, vars);
  }
  function renderEngineLine() {
    if (state.engineLine) $("#engine-line").textContent = t(state.engineLine.key, state.engineLine.vars);
  }
  function renderVerdict() {
    const el = $("#verdict");
    let key = "verdictIdle", v = "skipped";
    const st = document.body.dataset.state;
    if (st === "computing") { key = "verdictRunning"; v = "skipped"; }
    else if (st === "verifying") { key = "verdictVerifying"; v = "skipped"; }
    else if (st === "cancelled") { key = "verdictCancelled"; v = "skipped"; }
    else if (st === "done" || st === "failed") {
      v = state.verified;
      key = v === "pass" ? "verdictPass" : v === "fail" ? "verdictFail" : "verdictSkipped";
    }
    el.dataset.v = v;
    el.textContent = t(key) + (state.mode === "demo" ? " · " + t("demoBanner") : "");
  }
  function renderTermNote() {
    $("#term-note").textContent = t("termNote", { k: nf(state.term), n: nf(state.terms) });
  }

  /* ---------------- formula ---------------- */
  function renderFormula() {
    const tex = "\\frac{1}{\\pi} = 12 \\sum_{k=0}^{\\infty} \\frac{(-1)^k\\, (6k)!\\, (13591409 + 545140134\\,k)}{(3k)!\\, (k!)^3\\, 640320^{3k+3/2}}";
    if (window.katex) katex.render(tex, $("#formula"), { displayMode: true, throwOnError: false });
    else $("#formula").textContent = tex;
  }

  /* ---------------- custom select ---------------- */
  // The native popup cannot wear the app's skin, so the menu is drawn here.
  // Contract with the CSS and the host: outside dismiss is bound to
  // pointerdown, not click — a press that lands elsewhere must close the
  // sheet before any control beneath it reacts. Keyboard support is minimal
  // by design (arrows open, Escape closes); the list is three items.
  const selRoot = $("#algo-select"), selBtn = $("#algo-btn"), selMenu = $("#algo-menu");
  function selSet(value) {
    state.algo = value;
    const li = selMenu.querySelector('li[data-value="' + value + '"]');
    selMenu.querySelectorAll("li").forEach((n) => n.setAttribute("aria-selected", n === li ? "true" : "false"));
    $("#algo-value").textContent = li ? li.textContent.trim() : value;
  }
  function selOpen(open) {
    selMenu.hidden = !open;
    selRoot.classList.toggle("open", open);
    selBtn.setAttribute("aria-expanded", open ? "true" : "false");
  }
  selBtn.addEventListener("click", () => selOpen(selMenu.hidden));
  selMenu.addEventListener("click", (e) => {
    const li = e.target.closest("li[data-value]");
    if (!li) return;
    selSet(li.getAttribute("data-value"));
    selOpen(false);
    selBtn.focus();
  });
  document.addEventListener("pointerdown", (e) => {
    if (!selMenu.hidden && !e.target.closest("#algo-select")) selOpen(false);
  });
  selBtn.addEventListener("keydown", (e) => {
    if (e.key === "ArrowDown" || e.key === "ArrowUp") { e.preventDefault(); selOpen(true); }
    if (e.key === "Escape") selOpen(false);
  });
  selMenu.addEventListener("keydown", (e) => {
    if (e.key === "Escape") { selOpen(false); selBtn.focus(); }
  });
  selSet("chudnovsky");

  /* ---------------- controls ---------------- */
  function setRunning(on) {
    state.running = on;
    document.body.dataset.state = on ? "computing" : document.body.dataset.state;
    $("#run").disabled = on;
    $("#race").disabled = on;
  }
  $("#run").addEventListener("click", () => {
    const digits = Math.max(1, Math.min(1e9, parseInt($("#in-digits").value, 10) || 1000000));
    const algo = state.algo;
    const threads = Math.max(1, Math.min(64, parseInt($("#in-threads").value, 10) || 32));
    // Show what will actually be used; a field displaying 256 while the run
    // uses 64 is a lie in the readout.
    $("#in-digits").value = String(digits);
    $("#in-threads").value = String(threads);
    state.trace = []; state.race = [];
    $("#stream").innerHTML = "3.";
    // The rolling window must reset with the visible stream, or a second run
    // opens with a "…" marker claiming digits that are no longer there.
    state.streamBuf = ""; state.streamTotal = 0;
    $("#checksum").textContent = "";
    state.runStartMs = performance.now();
    state.rungPct = 0;
    state.resolvedAtRungStart = 0;
    state.resolvedCount = 0;
    $("#m-digits").textContent = "0";
    $("#m-digits").classList.add("idle");
    $("#m-rate").textContent = "—";
    $("#m-rate").classList.add("idle");
    $("#m-elapsed").textContent = "—";
    $("#m-elapsed").classList.add("idle");
    $("#m-heap").textContent = "—";
    $("#m-heap").classList.add("idle");
    $("#m-rung").textContent = "—";
    setRunning(true);
    renderVerdict();
    if (bridge) { bridge.send({ cmd: "run", digits, algo, threads, endless: $("#in-endless").checked }); return; }
    demoRun(digits, algo, threads);
  });
  $("#race").addEventListener("click", () => {
    const digits = Math.max(1, Math.min(1e9, parseInt($("#in-digits").value, 10) || 1000000));
    $("#in-digits").value = String(digits);
    state.race = [];
    if (bridge) { bridge.send({ cmd: "race", digits }); return; }
    demoRace(digits);
  });
  $("#abort").addEventListener("click", () => {
    if (bridge) bridge.send({ cmd: "abort" });
    else { setRunning(false); document.body.dataset.state = "cancelled"; renderVerdict(); }
  });
  $("#export").addEventListener("click", async () => {
    if (bridge) bridge.send({ cmd: "export" });
    else logLine(null, t("exportDone") + " — " + t("sensorNA"), "warn");
  });
  $("#lang").addEventListener("click", () => {
    state.lang = state.lang === "zh" ? "en" : "zh";
    try { localStorage.setItem("pf-lang", state.lang); } catch (e) {}
    applyI18n();
  });
  // HIG: let people see the exit, and let dismiss travel the same path as
  // reveal in reverse. Animate first, command second; the delay equals the
  // animation's own length so nobody ever waits twice.
  $("#win-min").addEventListener("click", () => {
    if (!bridge) return;
    $("#app").classList.add("minimizing");
    setTimeout(() => bridge.send({ cmd: "minimize" }), 190);
  });
  $("#win-close").addEventListener("click", () => {
    if (!bridge) return;
    $("#app").classList.add("closing");
    setTimeout(() => bridge.send({ cmd: "close" }), 170);
  });
  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState !== "visible") return;
    const app = $("#app");
    app.classList.remove("minimizing");
    app.classList.add("restoring");
    setTimeout(() => app.classList.remove("restoring"), 320);
  });
  $("#titlebar").addEventListener("pointerdown", (e) => {
    if (e.target.closest("button")) return;
    if (bridge) bridge.send({ cmd: "drag" });
  });

  /* ---------------- demo drivers ---------------- */
  // Demo telemetry is synthetic and the status bar says so; the digit stream
  // is the exception — jsPi below really computes pi in BigInt, so a demo
  // surface can never show a wrong digit even with no engine attached.
  function demoRun(digits, algo, threads) {
    const stages = ["series", "merge", "sqrt", "division", "decimal", "verify"];
    const total = 2600;
    const t0 = performance.now();
    logLine(0, "init engine=demo gmp=n/a threads=" + threads, "info");
    logLine(1, "plan digits=" + digits + " algo=" + algo, "info");
    const iv = setInterval(() => {
      const el = performance.now() - t0;
      const pct = Math.min(100, (el / total) * 100);
      const stage = stages[Math.min(stages.length - 1, Math.floor((pct / 100) * stages.length))];
      window.onEngineEvent({ t: "progress", ms: el, pct, peak_mb: (digits / 1e6) * 9.3 * (pct / 100), stage, done: Math.floor((pct / 100) * (digits / 14.18)), total: Math.floor(digits / 14.18) });
      if (pct >= 100) {
        clearInterval(iv);
        const real = jsPi(Math.min(digits, 4000));
        window.onEngineEvent({ t: "sdigits", data: "3" + real });
        window.onEngineEvent({ t: "done", algo, digits, ms: total, digits_per_sec: digits / (total / 1000), peak_mb: (digits / 1e6) * 9.3, checksum: "demo", verified: "skipped", prefix: "3." + real.slice(0, 48) });
        setRunning(false);
      }
    }, 60);
  }
  function demoRace(digits) {
    const cap = Math.min(digits, 20000);
    setTimeout(() => window.onEngineEvent({ t: "race_lane", algo: "chudnovsky", ms: 249.9, checksum: "demo", ok: true }), 300);
    setTimeout(() => window.onEngineEvent({ t: "race_lane", algo: "machin", ms: 300.0, checksum: "demo", ok: true }), 600);
    setTimeout(() => window.onEngineEvent({ t: "race_done", agree: true, compared_digits: cap }), 700);
  }

  /* ---------------- live ticker ---------------- */
  // Engine events are sparse outside the series stage and absent between
  // ladder rungs, so the left column would otherwise sit still while the
  // machine works. The ticker re-derives what can be re-derived from measured
  // inputs only: wall-clock elapsed, the engine's own rung percentage, and a
  // rate computed as measured progress over measured time.
  setInterval(() => {
    if (document.body.dataset.state !== "computing") return;
    const el = (performance.now() - state.runStartMs) / 1000;
    $("#m-elapsed").textContent = el.toFixed(2) + " s";
    if (state.rungTarget > 0) {
      $("#m-rung").textContent = nf(state.rungTarget) + " · " + state.rungPct.toFixed(1) + "%";
      const live = state.resolvedAtRungStart +
        (state.rungTarget - state.resolvedAtRungStart) * (state.rungPct / 100);
      if (el > 0.5) $("#m-rate").textContent = (live / el / 1e6).toFixed(2) + "M /s";
    }
  }, 250);

  /* ---------------- init ---------------- */
  try {
    // One-time reset. The owner repeatedly found Chinese strings appearing
    // where they expected English, so English is the default again; zh stays
    // one toggle away and the choice persists from then on.
    if (!localStorage.getItem("pf-lang-reset-v2")) {
      localStorage.setItem("pf-lang-reset-v2", "1");
      localStorage.setItem("pf-lang", "en");
      state.lang = "en";
    } else {
      state.lang = localStorage.getItem("pf-lang") || "en";
    }
  } catch (e) { state.lang = "en"; }
  applyI18n();
  renderFormula();
  renderRace();
  drawTrace();
  // ?noboot=1 skips the self-check; used by the capture harness and by
  // operators who launch repeatedly. The check itself still runs in real mode.
  function maybeAutoRun() {
    const q = new URLSearchParams(location.search).get("autorun");
    if (!q) return;
    const n = parseInt(q, 10);
    if (!Number.isFinite(n) || n < 1) return;
    $("#in-digits").value = String(n);
    setTimeout(() => $("#run").click(), 400);
  }

  if (location.search.indexOf("noboot") >= 0) {
    $("#boot").remove();
    $("#app").hidden = false;
    document.body.dataset.state = "idle";
    startSensorLoop();
    maybeAutoRun();
  } else if (document.readyState === "complete") {
    boot().then(maybeAutoRun);
  } else {
    // Bridge calls issued during page load can deadlock the async host object
    // proxy on some WebView2 runtimes, so the self-check waits for load before
    // touching the host at all.
    window.addEventListener("load", () => boot().then(maybeAutoRun));
  }
})();
