// Run with: node docs/viewer.test.js
const assert = require("assert"), fs = require("fs"), path = require("path");
const { topo, analyze, edgePath, curveOf } = require("./viewer.js");
const load = (n) => JSON.parse(fs.readFileSync(path.join(__dirname, "..", "examples", n), "utf8"));

const clean = load("clean_pipeline.loom.json"), leaky = load("leaky_pipeline.loom.json");
for (const g of [clean, leaky]) {
  const order = topo(g);
  assert(order && order.length === g.nodes.length, "topological order covers every node");
  g.edges.forEach((e) => assert(order.indexOf(e.from) < order.indexOf(e.to)));
}
assert(analyze(leaky).some((f) => f.kind === "leakage" && f.sev === "high"), "leaky example is flagged");
assert(!analyze(clean).some((f) => f.sev === "high"), "clean example has no high findings");
assert(/^M[\d.-]+,[\d.-]+ C/.test(edgePath({ x: 0, y: 0 }, { x: 300, y: 50 })));
const cyc = { nodes: [{ id: 1 }, { id: 2 }], edges: [{ from: 1, to: 2 }, { from: 2, to: 1 }] };
assert.strictEqual(topo(cyc), null, "cycles are detected");

// every shipped example loads, sorts, analyses and has a recorded run
for (const f of fs.readdirSync(path.join(__dirname, "..", "examples")).filter((x) => x.endsWith(".loom.json"))) {
  const g = load(f);
  assert.strictEqual(g.format, "loom-graph", f);
  assert(topo(g), f + " is acyclic");
  assert.doesNotThrow(() => analyze(g), f);
  assert(Object.keys(g.run || {}).length > 0, f + " has a recorded run");
}
const cnn = load("tiny_cnn.loom.json");
assert(cnn.nodes.every((n) => n.brick.kind === "op" || n.brick.name === "Input" || n.brick.name === "Output"), "onnx graph is made of operators");
assert(Object.values(cnn.run).some((r) => r.ms > 0), "operators carry measured kernel times");
const tr = load("training_pipeline.loom.json"), c = curveOf(Object.values(tr.run).find((r) => r.train).train);
assert.strictEqual(c.name, "score", "an estimator without a loss plots its metric");
assert(c.main.length === 30 && c.main.every((v) => typeof v === "number"));
assert.deepStrictEqual(curveOf({ loss: [1, "nan"], val_loss: [null, 2] }).diverged, true);
assert.strictEqual(curveOf({ loss: [1, 0.5] }).name, "loss");
assert(load("custom_code_pipeline.loom.json").custom_code.includes("class ClipOutliers"));
console.log("viewer tests passed");
