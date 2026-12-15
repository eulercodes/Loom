#!/usr/bin/env python3
"""Regenerates examples/*.loom.json from real runs.

    python -m venv .venv && .venv/bin/pip install scikit-learn onnx onnxruntime numpy
    .venv/bin/python resources/python/introspect.py sklearn --out /tmp/sk.json
    .venv/bin/python scripts/make_onnx_example.py
    .venv/bin/python scripts/make_examples.py /tmp/sk.json

Each example is executed with runner.py (or inspect_model.py for the ONNX one) and the recorded timings,
value statistics and training curves are stored under "run", so the app and the web viewer can replay them.
"""
import json, os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
PY = sys.executable
OUT = ROOT / "examples"
scan = json.load(open(sys.argv[1]))
B = {b["id"]: b for b in scan["bricks"]}


def glue(name, doc, category="Glue", params=()):
    return {"id": f"loom.{name}", "package": "loom", "module": "loom", "name": name, "kind": "function", "category": category,
            "doc": doc, "params": [{"name": n, "default": d, "annotation": "", "required": False} for n, d in params], "caps": []}


B.update({b["id"]: b for b in (
    glue("Predict", "Takes (model, X) and returns model.predict(X)."),
    glue("Transform", "Takes (fitted, X) and returns fitted.transform(X)."),
    glue("Train", "Trains a model: model, X, y, [loss]. Streams loss per epoch.", "Training",
         [("epochs", "10"), ("lr", "0.001"), ("batch_size", "32")]),
)})
S = "sklearn."


def custom_bricks(code):
    with tempfile.TemporaryDirectory() as d:
        src, out = os.path.join(d, "c.py"), os.path.join(d, "o.json")
        open(src, "w").write(code)
        subprocess.run([PY, str(ROOT / "resources/python/introspect_code.py"), src, "--out", out], check=True, capture_output=True)
        return {b["id"]: b for b in json.load(open(out))["bricks"]}


def node(i, target, x, y, params=None, title=None, bricks=B):
    b = dict(bricks[target])
    b["doc"] = b["doc"][:160]
    return {"id": i, "target": target, "kind": b["kind"], "title": title or b["name"], "category": b["category"],
            "package": b["package"], "x": x, "y": y, "params": params or {}, "brick": b}


def edge(a, b, slot=None):
    return {"from": a, "to": b, "slot": slot}


def graph(nodes, edges, code=None):
    g = {"format": "loom-graph", "version": 1, "nodes": nodes, "edges": edges}
    if code:
        g["custom_code"] = code
    return g


def shape_text(sm):
    if "shape" in sm:
        return "(" + ", ".join(map(str, sm["shape"])) + ")"
    return f"len {sm['len']}" if "len" in sm else ""


def record(g, name, trace_model=None):
    """Runs the graph, stores {node id: NodeStats json} under "run"."""
    path = OUT / name
    json.dump(g, open(path, "w"), indent=1)
    if trace_model:
        cmd = [PY, str(ROOT / "resources/python/inspect_model.py"), "trace", str(trace_model)]
    else:
        cmd = [PY, str(ROOT / "resources/python/runner.py"), str(path)]
    res = subprocess.run(cmd, capture_output=True, text=True, check=True)
    run, train = {}, {}
    for line in res.stdout.splitlines():
        ev = json.loads(line)
        if ev["event"] == "error":
            raise SystemExit(f"{name} failed: {ev}")
        if ev["event"] == "progress":
            t = train.setdefault(ev["id"], {"loss": [], "val_loss": [], "metric": [], "metric_name": ev.get("metric_name", ""), "epochs": ev["epochs"]})
            for k in ("loss", "val_loss", "metric"):
                t[k].append(ev.get(k))
        if ev["event"] == "done":
            sm = ev["summary"]
            r = {"ms": round(ev["ms"], 3), "type": sm["type"], "shape": shape_text(sm), "dtype": sm.get("dtype", ""),
                 "bytes": sm.get("bytes", -1), "preview": sm.get("preview", "")}
            if "params" in sm:
                r["params"] = sm["params"]
            if "stats" in sm:
                r["stats"] = sm["stats"]
            run[ev["id"]] = r
    for i, t in train.items():
        run[i]["train"] = t
    g["run"] = {str(k): v for k, v in sorted(run.items())}
    json.dump(g, open(path, "w"), indent=1)
    print("wrote", name, f"({len(run)} steps)")


# ── 1. clean: scale after the split, reuse the fitted scaler on the test half
clean = graph([
    node(1, S + "datasets.load_iris", 0, 100, {"return_X_y": "True"}),
    node(2, S + "model_selection.train_test_split", 250, 100, {"test_size": "0.25", "random_state": "0"}),
    node(3, S + "preprocessing.StandardScaler", 500, 0),
    node(4, "loom.Transform", 750, 200, title="Apply scaler to test"),
    node(5, S + "linear_model.LogisticRegression", 750, 0, {"max_iter": "200"}),
    node(6, "loom.Predict", 1000, 100),
    node(7, S + "metrics.accuracy_score", 1250, 100),
], [edge(1, 2, 0), edge(1, 2, 1), edge(2, 3, 0), edge(3, 4, "obj"), edge(2, 4, 1),
    edge(3, 5), edge(2, 5, 2), edge(5, 6), edge(4, 6), edge(2, 7, 3), edge(6, 7)])
record(clean, "clean_pipeline.loom.json")

# ── 2. leaky: the scaler sees every row before the split
leaky = graph([
    node(1, S + "datasets.load_iris", 0, 100, {"return_X_y": "True"}),
    node(2, S + "preprocessing.StandardScaler", 250, 0, title="StandardScaler (all rows)"),
    node(3, S + "model_selection.train_test_split", 500, 100, {"test_size": "0.25", "random_state": "0"}),
    node(4, S + "linear_model.LogisticRegression", 750, 0, {"max_iter": "200"}),
    node(5, "loom.Predict", 1000, 100),
    node(6, S + "metrics.accuracy_score", 1250, 100),
], [edge(1, 2, 0), edge(2, 3), edge(1, 3, 1), edge(3, 4, 0), edge(3, 4, 2), edge(4, 5), edge(3, 5, 1), edge(3, 6, 3), edge(5, 6)])
record(leaky, "leaky_pipeline.loom.json")

# ── 3. your own code as bricks: a transformer and a metric defined in the app's Code panel
CODE = '''import numpy as np


class ClipOutliers:
    """Clips every column to mean ± k·std learned on the training data."""

    def __init__(self, k: float = 2.0):
        self.k = k

    def fit(self, X, y=None):
        X = np.asarray(X, dtype=float)
        self.mean_, self.std_ = X.mean(0), X.std(0)
        return self

    def transform(self, X):
        return np.clip(np.asarray(X, dtype=float), self.mean_ - self.k * self.std_, self.mean_ + self.k * self.std_)

    def fit_transform(self, X, y=None):
        return self.fit(X).transform(X)


# loom: category=Metrics
def balanced_error(y_true, y_pred):
    """Mean of the per-class error rates."""
    y_true, y_pred = np.asarray(y_true), np.asarray(y_pred)
    return float(np.mean([np.mean(y_pred[y_true == c] != c) for c in np.unique(y_true)]))
'''
CB = custom_bricks(CODE)
CB.update(B)
custom = graph([
    node(1, S + "datasets.load_iris", 0, 100, {"return_X_y": "True"}, bricks=CB),
    node(2, S + "model_selection.train_test_split", 250, 100, {"test_size": "0.3", "random_state": "1"}, bricks=CB),
    node(3, "loom_custom.ClipOutliers", 500, 0, {"k": "1.5"}, bricks=CB),
    node(4, "loom.Transform", 750, 200, title="Clip test with train limits", bricks=CB),
    node(5, S + "linear_model.LogisticRegression", 750, 0, {"max_iter": "300"}, bricks=CB),
    node(6, "loom.Predict", 1000, 100, bricks=CB),
    node(7, "loom_custom.balanced_error", 1250, 100, bricks=CB),
], [edge(1, 2, 0), edge(1, 2, 1), edge(2, 3, 0), edge(3, 4, "obj"), edge(2, 4, 1),
    edge(3, 5), edge(2, 5, 2), edge(5, 6), edge(4, 6), edge(2, 7, 3), edge(6, 7)], CODE)
record(custom, "custom_code_pipeline.loom.json")

# ── 4. training with live progress (sklearn's SGDClassifier via partial_fit; torch and keras models work the same way)
train = graph([
    node(1, S + "datasets.load_iris", 0, 100, {"return_X_y": "True"}),
    node(2, S + "linear_model.SGDClassifier", 250, 0, {"random_state": "0", "alpha": "0.01"}, title="SGDClassifier (untrained)"),
    node(3, "loom.Train", 500, 100, {"epochs": "30"}),
    node(4, "loom.Predict", 750, 100),
    node(5, S + "metrics.accuracy_score", 1000, 100),
], [edge(2, 3, "obj"), edge(1, 3, 0), edge(1, 3, 1), edge(3, 4), edge(1, 4, 0), edge(1, 5, 1), edge(4, 5)])
record(train, "training_pipeline.loom.json")

# ── 5. an ONNX model, traced with real per-operator timings
onnx_path = OUT / "tiny_cnn.onnx"
if onnx_path.exists():
    with tempfile.TemporaryDirectory() as tmp:                # private, unpredictable, removed afterwards
        gp = os.path.join(tmp, "graph.json")
        subprocess.run([PY, str(ROOT / "resources/python/inspect_model.py"), "graph", str(onnx_path), "--out", gp], check=True, capture_output=True)
        with open(gp) as f:
            g = json.load(f)
    g["meta"]["model"]["path"] = "tiny_cnn.onnx"            # relative: resolved next to the graph file
    record(g, "tiny_cnn.loom.json", trace_model=onnx_path)
