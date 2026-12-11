// Run with: node docs/viewer.test.js
const assert = require("assert"), fs = require("fs"), path = require("path");
const { topo, analyze, edgePath } = require("./viewer.js");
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
console.log("viewer tests passed");
