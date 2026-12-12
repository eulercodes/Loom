/* Loom web viewer: renders a loom-graph JSON, replays its recorded run and flags leakage.
 * Pure functions are exported for tests (node docs/viewer.test.js); DOM code only runs in a browser. */
"use strict";

const W = 196, H = 76;
const CATEGORY = {
  Models: "#4A90E8", Ensembles: "#5B7FEA", Preprocessing: "#3DD6C8", Transformers: "#3EBAD6",
  Decomposition: "#6CC6A0", Datasets: "#F2B54A", "Model Selection": "#B08BF0", Metrics: "#F07A9B",
  Layers: "#4AC0F0", Losses: "#F0626B", Optimizers: "#E88F4A", Clustering: "#8CD05A", Glue: "#9AA4B6",
};
const color = (c) => CATEGORY[c] || "#9AA4B6";
const SPLITTERS = new Set(["train_test_split", "KFold", "StratifiedKFold", "ShuffleSplit", "StratifiedShuffleSplit",
  "GroupKFold", "TimeSeriesSplit", "RepeatedKFold", "LeaveOneOut", "cross_val_score", "cross_validate",
  "cross_val_predict", "random_split"]);

function brickOf(n) {
  const b = n.brick || {};
  return { name: b.name || String(n.target || "").split(".").pop(), kind: b.kind || n.kind, category: b.category || n.category || "",
           caps: b.caps || [], doc: b.doc || "" };
}

function topo(g) {
  const ids = g.nodes.map((n) => n.id).sort((a, b) => a - b);
  const indeg = Object.fromEntries(ids.map((i) => [i, 0]));
  g.edges.forEach((e) => indeg[e.to]++);
  const ready = ids.filter((i) => indeg[i] === 0), order = [];
  while (ready.length) {
    const n = ready.shift(); order.push(n);
    g.edges.filter((e) => e.from === n).forEach((e) => { if (--indeg[e.to] === 0) ready.push(e.to); });
  }
  return order.length === ids.length ? order : null;
}

function reaches(g, from, to) {
  const seen = new Set(), stack = [from];
  while (stack.length) {
    const c = stack.pop();
    if (c === to) return true;
    if (seen.has(c)) continue;
    seen.add(c);
    g.edges.filter((e) => e.from === c).forEach((e) => stack.push(e.to));
  }
  return false;
}

/* Mirrors src/core/Analyzer.cpp for the checks that need no runtime data. */
function analyze(g) {
  const out = [], byId = Object.fromEntries(g.nodes.map((n) => [n.id, n]));
  const label = (id) => `${byId[id].title || brickOf(byId[id]).name} (#${id})`;
  if (!topo(g)) out.push({ sev: "high", kind: "structure", title: "The graph contains a cycle", detail: "Bricks must form a DAG to run.", nodes: [] });
  const splitters = g.nodes.filter((n) => SPLITTERS.has(brickOf(n).name)).map((n) => n.id);
  const models = g.nodes.filter((n) => { const b = brickOf(n); return b.kind === "class" && b.caps.includes("fit") && b.caps.includes("predict"); }).map((n) => n.id);
  g.nodes.forEach((n) => {
    const b = brickOf(n);
    const learns = b.kind === "class" && (b.caps.includes("fit_transform") || (b.caps.includes("fit") && b.caps.includes("transform"))) &&
      ["Preprocessing", "Transformers", "Decomposition"].includes(b.category);
    if (!learns) return;
    const s = splitters.find((sp) => reaches(g, n.id, sp));
    if (s !== undefined) out.push({ sev: "high", kind: "leakage", title: `${label(n.id)} learns from all rows before the split`,
      detail: `${n.title} is fitted upstream of ${byId[s].title}, so its statistics include the held-out rows. Fit it on the training partition only.`, nodes: [n.id, s] });
  });
  if (models.length && !splitters.length) out.push({ sev: "warning", kind: "leakage", title: "No train/test split in the pipeline",
    detail: "A model is fitted but nothing separates training from evaluation data.", nodes: models });
  g.nodes.filter((n) => brickOf(n).category === "Metrics").forEach((m) => {
    g.edges.filter((e) => e.to === m.id).forEach((e) => {
      if (brickOf(byId[e.from]).name === "train_test_split" && (e.slot === 0 || e.slot === 2))
        out.push({ sev: "warning", kind: "leakage", title: `${label(m.id)} scores the training partition`, detail: "Use the test slots (1 and 3).", nodes: [m.id, e.from] });
    });
  });
  const run = g.run || {}, total = Object.values(run).reduce((a, r) => a + r.ms, 0);
  Object.entries(run).forEach(([id, r]) => {
    if (total > 0 && r.ms >= 50 && r.ms / total >= 0.4) out.push({ sev: "warning", kind: "bottleneck",
      title: `${label(+id)} takes ${Math.round((100 * r.ms) / total)}% of the run`, detail: `${r.ms.toFixed(0)} ms of ${total.toFixed(0)} ms.`, nodes: [+id] });
  });
  return out;
}

/* Series for a training curve. Values may be null (unknown) or "nan"/"inf" strings (diverged). */
function curveOf(train) {
  const num = (v) => (typeof v === "number" && isFinite(v) ? v : null);
  const loss = (train.loss || []).map(num), val = (train.val_loss || []).map(num), metric = (train.metric || []).map(num);
  const hasLoss = loss.some((v) => v !== null);
  return { main: hasLoss ? loss : metric, val, name: hasLoss ? "loss" : (train.metric_name || "metric"),
           diverged: (train.loss || []).some((v) => v === "nan" || v === "inf") };
}

function edgePath(a, b) {
  const x1 = a.x + W, y1 = a.y + H / 2, x2 = b.x, y2 = b.y + H / 2, dx = Math.max(60, Math.abs(x2 - x1) / 2);
  return `M${x1},${y1} C${x1 + dx},${y1} ${x2 - dx},${y2} ${x2},${y2}`;
}

if (typeof module !== "undefined") module.exports = { topo, reaches, analyze, brickOf, edgePath, curveOf };

/* ───────────── browser only ───────────── */
if (typeof document !== "undefined") (() => {
  const $ = (s) => document.querySelector(s);
  const svg = $("#stage"), NS = "http://www.w3.org/2000/svg";
  const reduce = matchMedia("(prefers-reduced-motion: reduce)").matches;
  let graph = null, token = 0, findings = [], vb = { x: 0, y: 0, w: 1000, h: 500 };
  const el = (n, a = {}, parent) => { const e = document.createElementNS(NS, n); for (const k in a) e.setAttribute(k, a[k]); parent && parent.appendChild(e); return e; };
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
  const speed = () => +$("#speed").value;
  const status = (t) => ($("#status").textContent = t);
  const clip = (s, n) => (s.length > n ? s.slice(0, n - 1) + "…" : s);

  function setView() { svg.setAttribute("viewBox", `${vb.x} ${vb.y} ${vb.w} ${vb.h}`); }
  function fit() {
    const xs = graph.nodes.map((n) => n.x), ys = graph.nodes.map((n) => n.y), pad = 60;
    const x0 = Math.min(...xs) - pad, y0 = Math.min(...ys) - pad, w = Math.max(...xs) + W + pad - x0, h = Math.max(...ys) + H + pad - y0;
    const r = svg.clientWidth / svg.clientHeight, k = Math.max(w / r, h);
    vb = { w: k * r, h: k, x: x0 - (k * r - w) / 2, y: y0 - (k - h) / 2 }; setView();
  }

  function render() {
    svg.replaceChildren();
    const defs = el("defs", {}, svg);
    const glow = el("filter", { id: "glow", x: "-50%", y: "-50%", width: "200%", height: "200%" }, defs);
    el("feGaussianBlur", { stdDeviation: "4" }, glow);
    const byId = Object.fromEntries(graph.nodes.map((n) => [n.id, n]));
    const eg = el("g", {}, svg), ng = el("g", {}, svg), pg = el("g", { class: "particles" }, svg);
    graph.edges.forEach((e, i) => {
      e._el = el("path", { d: edgePath(byId[e.from], byId[e.to]), class: "edge" }, eg);
      const into = graph.edges.filter((x) => x.to === e.to);
      const tag = [into.length > 1 ? `arg ${into.indexOf(e) + 1}` : "", e.slot === "obj" ? "object" : Number.isInteger(e.slot) ? `[${e.slot}]` : ""].filter(Boolean).join(" ");
      if (tag) {
        const p = e._el.getPointAtLength(e._el.getTotalLength() * 0.5), t = el("g", { class: "tag" }, eg);
        const w = tag.length * 5.2 + 12;
        el("rect", { x: p.x - w / 2, y: p.y - 8, width: w, height: 16, rx: 8 }, t);
        el("text", { x: p.x, y: p.y + 3.5, "text-anchor": "middle" }, t).textContent = tag;
      }
    });
    graph.nodes.forEach((n) => {
      const b = brickOf(n), c = color(b.category), g = (n._el = el("g", { class: "node", transform: `translate(${n.x},${n.y})`, tabindex: 0 }, ng));
      el("title", {}, g).textContent = `${n.target}\n${b.doc}`;
      el("rect", { class: "body", width: W, height: H, rx: 10 }, g);
      el("path", { d: `M0,10 a10,10 0 0 1 10,-10 h${W - 20} a10,10 0 0 1 10,10 v16 h-${W} z`, fill: c, opacity: 0.92 }, g);
      el("text", { class: "t", x: 10, y: 17 }, g).textContent = clip(n.title || b.name, 24);
      el("text", { class: "s", x: 10, y: 43 }, g).textContent = clip(n.package === "loom" ? b.category : (n.target || "").split(".").slice(0, -1).join("."), 34);
      n._badge = el("text", { class: "b", x: 10, y: 62 }, g);
      n._heat = el("rect", { y: H - 4, height: 4, width: 0, rx: 2 }, g);
      el("circle", { cx: 0, cy: H / 2, r: 7, fill: c }, g);
      el("circle", { cx: W, cy: H / 2, r: 7, fill: "#3DD6C8" }, g);
      n._pg = pg;
    });
    fit(); showFindings(); showExtras();
  }

  function showExtras() {
    const code = $("#code");
    code.hidden = !graph.custom_code;
    if (graph.custom_code) code.querySelector("pre").textContent = graph.custom_code;
    const box = $("#training");
    box.replaceChildren();
    Object.entries(graph.run || {}).forEach(([id, r]) => {
      if (!r.train) return;
      const c = curveOf(r.train), all = c.main.concat(c.val).filter((v) => v !== null);
      if (!all.length) return;
      const lo = Math.min(...all), hi = Math.max(...all), n = Math.max(c.main.length, c.val.length), W = 280, H = 90;
      const pts = (series) => series.map((v, i) => (v === null ? null : `${(i / Math.max(1, n - 1)) * (W - 8) + 4},${H - 6 - ((v - lo) / (hi - lo || 1)) * (H - 14)}`)).filter(Boolean).join(" ");
      const title = (graph.nodes.find((n) => n.id === +id) || {}).title || id, last = c.main.filter((v) => v !== null).pop();
      const d = document.createElement("div");
      d.className = "curve";
      d.innerHTML = `<b></b><svg viewBox="0 0 ${W} ${H}" width="100%"><polyline fill="none" stroke="#4A90E8" stroke-width="2" points="${pts(c.main)}"/>` +
        `<polyline fill="none" stroke="#F2B54A" stroke-width="2" points="${pts(c.val)}"/></svg><span></span>`;
      d.children[0].textContent = `${title}: ${c.name} per epoch`;
      d.children[2].textContent = `${n} epochs · last ${c.name} ${last === undefined ? "n/a" : last.toPrecision(3)}${c.diverged ? " · diverged" : ""}`;
      box.appendChild(d);
    });
  }

  function showFindings() {
    findings = analyze(graph);
    const box = $("#findings");
    box.replaceChildren();
    if (!findings.length) { box.innerHTML = '<p class="ok">No issues detected by the offline checks.</p>'; return; }
    findings.forEach((f) => {
      const d = document.createElement("button");
      d.className = "finding " + f.sev;
      d.innerHTML = `<b></b><span></span><em></em>`;
      d.children[0].textContent = f.title; d.children[1].textContent = `${f.kind} · ${f.sev}`; d.children[2].textContent = f.detail;
      d.onclick = () => { graph.nodes.forEach((n) => n._el.classList.toggle("flag", f.nodes.includes(n.id))); };
      box.appendChild(d);
    });
  }

  function flow(e, dur) {
    return new Promise((res) => {
      e._el.classList.add("active");
      if (reduce) return sleep(dur).then(() => { e._el.classList.remove("active"); res(); });
      const L = e._el.getTotalLength(), dots = [0, 1, 2].map(() => el("circle", { r: 4, class: "dot", filter: "url(#glow)" }, svg.querySelector(".particles"))), t0 = performance.now();
      (function frame(now) {
        const k = (now - t0) / dur;
        if (k >= 1 || !e._el.isConnected) { dots.forEach((d) => d.remove()); e._el.classList.remove("active"); return res(); }
        dots.forEach((d, i) => { const p = e._el.getPointAtLength(L * Math.max(0, Math.min(1, k - i * 0.07))); d.setAttribute("cx", p.x); d.setAttribute("cy", p.y); });
        requestAnimationFrame(frame);
      })(t0);
    });
  }

  function reset() {
    token++;
    graph.nodes.forEach((n) => { n._el.classList.remove("running", "done", "flag"); n._badge.textContent = ""; n._heat.setAttribute("width", 0); });
    graph.edges.forEach((e) => e._el.classList.remove("active"));
    svg.querySelectorAll(".dot").forEach((d) => d.remove());
  }

  async function play() {
    if (!graph) return;
    reset(); const my = token, order = topo(graph), run = graph.run || {};
    if (!order) return status("Cannot replay: the graph has a cycle.");
    const maxMs = Math.max(1, ...Object.values(run).map((r) => r.ms));
    $("#play").disabled = true; $("#stop").disabled = false;
    status(graph.run ? "Replaying the recorded run…" : "No recorded run in this file: replaying the order only.");
    for (const id of order) {
      if (my !== token) return;
      const n = graph.nodes.find((x) => x.id === id), r = run[id];
      await Promise.all(graph.edges.filter((e) => e.to === id).map((e) => flow(e, 700 / speed())));
      if (my !== token) return;
      n._el.classList.add("running");
      await sleep((280 + Math.min(900, Math.log1p(r ? r.ms : 20) * 110)) / speed());
      if (my !== token) return;
      n._el.classList.replace("running", "done");
      if (r && r.stats) n._el.querySelector("title").textContent += `\nmean ${r.stats.mean.toPrecision(3)}  std ${r.stats.std.toPrecision(3)}  range [${r.stats.min.toPrecision(3)}, ${r.stats.max.toPrecision(3)}]` + (r.stats.nan ? `  NaN ${r.stats.nan}` : "");
      if (r) n._badge.textContent = `${r.shape || r.type}  ·  ${r.ms < 1000 ? r.ms.toFixed(r.ms < 10 ? 2 : 0) + " ms" : (r.ms / 1000).toFixed(2) + " s"}`;
    }
    graph.nodes.forEach((n) => { const r = run[n.id]; if (r) n._heat.setAttribute("width", Math.max(8, (W * r.ms) / maxMs)); });
    const hi = findings.filter((f) => f.sev === "high");
    if (hi.length) graph.nodes.forEach((n) => n._el.classList.toggle("flag", hi.some((f) => f.nodes.includes(n.id))));
    status(hi.length ? "Done. Highlighted bricks have a high-severity finding." : "Done. Bars show each brick’s time relative to the slowest.");
    $("#play").disabled = false; $("#stop").disabled = true;
  }

  function load(g, name) {
    if (!g || g.format !== "loom-graph" || !Array.isArray(g.nodes)) return status("That file is not a Loom graph.");
    graph = g; render(); status(`${name}: ${g.nodes.length} bricks, ${g.edges.length} connections. Press Replay.`);
    $("#play").disabled = false; $("#stop").disabled = true;
  }
  async function loadUrl(u) { try { load(await (await fetch(u)).json(), u.split("/").pop().replace(".loom.json", "")); } catch { status("Could not load the example."); } }

  $("#play").onclick = play;
  $("#stop").onclick = () => { reset(); $("#play").disabled = false; $("#stop").disabled = true; status("Stopped."); };
  $("#fit").onclick = () => graph && fit();
  $("#example").onchange = (e) => loadUrl(e.target.value);
  $("#file").onchange = async (e) => { const f = e.target.files[0]; if (f) try { load(JSON.parse(await f.text()), f.name); } catch { status("Invalid JSON."); } };
  ["dragover", "drop"].forEach((t) => svg.addEventListener(t, async (e) => {
    e.preventDefault(); if (t !== "drop") return;
    const f = e.dataTransfer.files[0]; if (f) try { load(JSON.parse(await f.text()), f.name); } catch { status("Invalid JSON."); }
  }));
  svg.addEventListener("wheel", (e) => {
    if (!graph) return; e.preventDefault();
    const k = Math.exp(e.deltaY * 0.0012), r = svg.getBoundingClientRect(), px = vb.x + ((e.clientX - r.left) / r.width) * vb.w, py = vb.y + ((e.clientY - r.top) / r.height) * vb.h;
    vb = { x: px - (px - vb.x) * k, y: py - (py - vb.y) * k, w: vb.w * k, h: vb.h * k }; setView();
  }, { passive: false });
  let drag = null;
  svg.addEventListener("pointerdown", (e) => { drag = { x: e.clientX, y: e.clientY, vx: vb.x, vy: vb.y }; svg.setPointerCapture(e.pointerId); });
  svg.addEventListener("pointermove", (e) => { if (!drag) return; const r = svg.getBoundingClientRect(); vb.x = drag.vx - ((e.clientX - drag.x) / r.width) * vb.w; vb.y = drag.vy - ((e.clientY - drag.y) / r.height) * vb.h; setView(); });
  svg.addEventListener("pointerup", () => (drag = null));
  addEventListener("resize", () => graph && fit());
  loadUrl($("#example").value);
})();
