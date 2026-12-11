#!/usr/bin/env python3
"""Regenerates examples/*.loom.json from a real scan of scikit-learn.

    python -m venv .venv && .venv/bin/pip install scikit-learn
    .venv/bin/python resources/python/introspect.py sklearn --out /tmp/sk.json
    python scripts/make_examples.py /tmp/sk.json .venv/bin/python

The optional second argument is the venv interpreter: each example is executed with
runner.py and the recorded timings/shapes are stored under "run" for the web viewer.
"""
import json, subprocess, sys, pathlib

scan = json.load(open(sys.argv[1]))
B = {b["id"]: b for b in scan["bricks"]}
GLUE = {
    "Predict": {"id": "loom.Predict", "package": "loom", "module": "loom", "name": "Predict", "kind": "function",
                "category": "Glue", "doc": "Takes (model, X) and returns model.predict(X).", "params": [], "caps": []},
    "Transform": {"id": "loom.Transform", "package": "loom", "module": "loom", "name": "Transform", "kind": "function",
                  "category": "Glue", "doc": "Takes (fitted, X) and returns fitted.transform(X).", "params": [], "caps": []},
}
B.update({v["id"]: v for v in GLUE.values()})
S = "sklearn."

def node(i, target, x, y, params=None, title=None):
    b = dict(B[target]); b["doc"] = b["doc"][:160]
    return {"id": i, "target": target, "kind": b["kind"], "title": title or b["name"], "category": b["category"],
            "package": b["package"], "x": x, "y": y, "params": params or {}, "brick": b}

def edge(a, b, slot=None):
    return {"from": a, "to": b, "slot": slot}

def graph(nodes, edges):
    return {"format": "loom-graph", "version": 1, "nodes": nodes, "edges": edges}

# Scale after splitting, reuse the training statistics on the test split.
clean = graph([
    node(1, S+"datasets.load_iris", 0, 100, {"return_X_y": "True"}),
    node(2, S+"model_selection.train_test_split", 250, 100, {"test_size": "0.25", "random_state": "0"}),
    node(3, S+"preprocessing.StandardScaler", 500, 0),
    node(4, "loom.Transform", 750, 200, title="Apply scaler to test"),
    node(5, S+"linear_model.LogisticRegression", 750, 0, {"max_iter": "200"}),
    node(6, "loom.Predict", 1000, 100),
    node(7, S+"metrics.accuracy_score", 1250, 100),
], [edge(1, 2, 0), edge(1, 2, 1), edge(2, 3, 0), edge(3, 4, "obj"), edge(2, 4, 1),
    edge(3, 5), edge(2, 5, 2), edge(5, 6), edge(4, 6), edge(2, 7, 3), edge(6, 7)])

# Same task, but the scaler sees every row before the split: classic leakage.
leaky = graph([
    node(1, S+"datasets.load_iris", 0, 100, {"return_X_y": "True"}),
    node(2, S+"preprocessing.StandardScaler", 250, 0, title="StandardScaler (all rows)"),
    node(3, S+"model_selection.train_test_split", 500, 100, {"test_size": "0.25", "random_state": "0"}),
    node(4, S+"linear_model.LogisticRegression", 750, 0, {"max_iter": "200"}),
    node(5, "loom.Predict", 1000, 100),
    node(6, S+"metrics.accuracy_score", 1250, 100),
], [edge(1, 2, 0), edge(2, 3), edge(1, 3, 1), edge(3, 4, 0), edge(3, 4, 2), edge(4, 5), edge(3, 5, 1),
    edge(3, 6, 3), edge(5, 6)])
# 2 -> 3 : the scaler output is X; train_test_split needs (X, y)
leaky["edges"] = [edge(1, 2, 0), edge(2, 3), edge(1, 3, 1), edge(3, 4, 0), edge(3, 4, 2),
                  edge(4, 5), edge(3, 5, 1), edge(3, 6, 3), edge(5, 6)]

out = pathlib.Path(__file__).resolve().parent.parent / "examples"

def record(g, path):
    """Run the graph and attach {node id: {ms, type, shape, bytes}}."""
    json.dump(g, open(path, "w"), indent=1)
    if len(sys.argv) < 3:
        return
    runner = pathlib.Path(__file__).resolve().parent.parent / "resources/python/runner.py"
    res = subprocess.run([sys.argv[2], str(runner), str(path)], capture_output=True, text=True, check=True)
    run = {}
    for line in res.stdout.splitlines():
        ev = json.loads(line)
        if ev["event"] == "done":
            sm = ev["summary"]
            shape = "(" + ", ".join(map(str, sm["shape"])) + ")" if "shape" in sm else (f"len {sm['len']}" if "len" in sm else "")
            run[str(ev["id"])] = {"ms": round(ev["ms"], 2), "type": sm["type"], "shape": shape, "bytes": sm.get("bytes", -1)}
        elif ev["event"] == "error":
            raise SystemExit(f"example failed: {ev}")
    g["run"] = run
    json.dump(g, open(path, "w"), indent=1)

record(clean, out / "clean_pipeline.loom.json")
record(leaky, out / "leaky_pipeline.loom.json")
print("wrote", list(out.glob("*.json")))
