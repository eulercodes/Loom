#!/usr/bin/env python3
"""Loom runner.

Executes a Loom graph (JSON) in topological order and streams one JSON event per line to
stdout so the desktop app can animate the data flow live.

    python runner.py graph.json

Events: plan, flow, start, done, progress (training epochs), error, finished.

Dispatch rules for a brick given the outputs of its upstream bricks (inputs):
    function          -> fn(*inputs, **params)
    class             -> obj = Class(**params), then the first match of:
                         fit_transform(*inputs) | fit(*inputs[:2]) -> obj | obj(*inputs) | transform(*inputs)
    reference node    -> a node with no inputs whose outgoing edges are all "obj" edges is not called:
                         its output is the function / instance itself (custom losses, untrained models)
    loom.Predict      -> model.predict(X)  (or model(X) for callables)
    loom.Transform    -> fitted.transform(X)
    loom.Select       -> inputs[0][params["index"]]
    loom.Show         -> passes its input through
    loom.ModelInput / loom.Model
                      -> everything between them is assembled into ONE model (a torch.nn.Module when
                         torch is installed) and dry-run once so every layer reports shape and time
    loom.Train        -> inputs: model, X, y, [loss]; torch / keras / partial_fit / fit, with live progress
An edge may carry "slot": an int picks inputs[slot] of a tuple/list output; "obj" passes the fitted
object (or the function itself) instead of the transformed data.
"""
import ast, copy, hashlib, importlib, json, linecache, os, sys, threading, time, traceback, types, uuid
from collections import OrderedDict

OBJECTS = {}   # node id -> fitted / constructed object (or function) for "obj" edges
CANCEL = threading.Event()   # set by the worker when the user presses Stop
CACHE_SCHEMA = 1


class Cancelled(Exception):
    """Raised at a safe point (between bricks, between epochs) after the user pressed Stop."""


def check_cancel():
    if CANCEL.is_set():
        raise Cancelled()


def clean(v):
    """Strict JSON has no NaN/Inf: send them as the strings "nan" / "inf" / "-inf" (Qt rejects bare NaN)."""
    if isinstance(v, float) and (v != v or v in (float("inf"), float("-inf"))):
        return "nan" if v != v else ("inf" if v > 0 else "-inf")
    if isinstance(v, dict):
        return {k: clean(x) for k, x in v.items()}
    if isinstance(v, (list, tuple)):
        return [clean(x) for x in v]
    return v


def emit(**ev):
    sys.__stdout__.write(json.dumps(clean(ev), default=str, allow_nan=False) + "\n")
    sys.__stdout__.flush()


def literal(v):
    try:
        return ast.literal_eval(v)
    except Exception:
        return v


def try_import(name):
    try:
        return importlib.import_module(name)
    except Exception:
        return None


# ───────────────────────────── summaries ─────────────────────────────

def as_array(x):
    """Best-effort numeric numpy view of arrays, tensors, DataFrames and sparse matrices."""
    np = try_import("numpy")
    if np is None:
        return None
    try:
        if hasattr(x, "detach"):
            x = x.detach().cpu().numpy()
        elif hasattr(x, "to_numpy"):
            x = x.to_numpy()
        elif hasattr(x, "toarray") and hasattr(x, "nnz"):
            x = x.data
        elif hasattr(x, "numpy") and not isinstance(x, np.ndarray):
            x = x.numpy()
        a = np.asarray(x)
    except Exception:
        return None
    return a if a.dtype.kind in "biuf" else None


def array_stats(a):
    np = try_import("numpy")
    flat = a.reshape(-1)
    if flat.size > 1_000_000:
        flat = flat[:: flat.size // 1_000_000 + 1]
    f = flat.astype("float64")
    nan, inf = int(np.isnan(f).sum()), int(np.isinf(f).sum())
    g = f[np.isfinite(f)]
    if g.size == 0:
        return {"nan": nan, "inf": inf}
    lo, hi = float(g.min()), float(g.max())
    hist, _ = np.histogram(g, bins=24, range=(lo, hi if hi > lo else lo + 1.0))
    return {"min": lo, "max": hi, "mean": float(g.mean()), "std": float(g.std()), "nan": nan, "inf": inf,
            "zero_frac": float((g == 0).mean()), "hist": [int(h) for h in hist]}


def preview_of(x, a):
    try:
        if hasattr(x, "head") and hasattr(x, "to_string"):
            return x.head(6).to_string(max_cols=8)[:700]
        if a is not None and a.ndim == 0:             # a plain number: show it as it is
            return repr(x)[:300]
        if a is not None and a.size:
            np = try_import("numpy")
            v = a if a.ndim <= 1 else a.reshape(a.shape[0], -1)
            v = v[:6] if v.ndim == 1 else v[:6, :8]
            return np.array2string(v, precision=4, suppress_small=True, threshold=60, max_line_width=90)[:700]
        return repr(x)[:300]
    except Exception:
        return ""


def item_text(i):
    sh = getattr(i, "shape", None)
    try:
        return f"{type(i).__name__}{tuple(int(d) for d in sh)}" if sh is not None else type(i).__name__
    except Exception:
        return type(i).__name__


def param_count(x):
    try:
        if hasattr(x, "parameters") and callable(x.parameters):
            return int(sum(p.numel() for p in x.parameters()))
        if hasattr(x, "count_params"):
            return int(x.count_params())
    except Exception:
        pass
    return 0


def summarize(x):
    s = {"type": type(x).__name__}
    shape = getattr(x, "shape", None)
    containers = isinstance(x, (list, tuple, dict, set))
    if shape is not None:
        try:
            s["shape"] = [int(d) for d in shape]
        except Exception:
            pass
    elif containers:
        s["len"] = len(x)
        if isinstance(x, (list, tuple)):
            s["items"] = [item_text(i) for i in list(x)[:6]]
    dt = getattr(x, "dtype", None)
    if dt is not None:
        s["dtype"] = str(dt)
    nb = getattr(x, "nbytes", None)
    if nb is None and hasattr(x, "memory_usage"):
        try:
            nb = int(x.memory_usage(deep=True).sum())
        except Exception:
            nb = None
    if nb is None and hasattr(x, "element_size") and hasattr(x, "nelement"):
        nb = int(x.element_size() * x.nelement())
    if nb is not None:
        s["bytes"] = int(nb)
    a = None if containers else as_array(x)
    if a is not None and a.size:
        s["stats"] = array_stats(a)
    s["preview"] = preview_of(x, a)
    n = param_count(x)
    if n:
        s["params"] = n
    return s


# ───────────────────────────── result cache ─────────────────────────────

class Cache:
    """Results of bricks, keyed by a hash of the brick's definition and everything upstream of it.
    Least-recently-used entries are evicted once the estimated size passes the budget."""

    def __init__(self, budget_bytes=1 << 30):
        self.d, self.bytes, self.budget = OrderedDict(), 0, budget_bytes

    def get(self, key):
        e = self.d.get(key)
        if e is not None:
            self.d.move_to_end(key)
        return e

    def put(self, key, entry):
        size = int(entry.get("bytes", 0))
        if size > self.budget:                         # a single huge result: do not cache it, do not evict others
            return False
        old = self.d.pop(key, None)
        if old:
            self.bytes -= int(old.get("bytes", 0))
        self.d[key] = entry
        self.bytes += size
        while self.bytes > self.budget and len(self.d) > 1:
            _, ev = self.d.popitem(last=False)
            self.bytes -= int(ev.get("bytes", 0))
        return True

    def clear(self):
        self.d.clear()
        self.bytes = 0


def estimate_bytes(summary):
    return int(summary.get("bytes", 0) or 0) + 4 * int(summary.get("params", 0) or 0) + 512


def file_fingerprints(params):
    """(param, path, mtime, size) for every parameter that names an existing file, so editing the file on disk
    invalidates the brick that reads it."""
    out = []
    for k in sorted(params):
        v = params[k]
        for x in (v if isinstance(v, (list, tuple)) else [v]):
            if isinstance(x, str) and 0 < len(x) < 4096:
                try:
                    if os.path.isfile(x):
                        st = os.stat(x)
                        out.append((k, x, st.st_mtime_ns, st.st_size))
                except OSError:
                    pass
    return out


def compute_keys(graph, nodes, edges, order):
    code_hash = hashlib.sha256((graph.get("custom_code") or "").encode()).hexdigest()
    keys = {}
    for nid in order:
        n = nodes[nid]
        parts = [CACHE_SCHEMA, n["target"], n.get("kind", ""), sorted((n.get("params") or {}).items()),
                 file_fingerprints(parse_params(n)), is_reference(n, edges)]
        if n["target"].startswith("loom_custom."):
            parts.append(code_hash)                       # editing the custom code invalidates every custom brick
        if n.get("cache") is False:
            parts.append(uuid.uuid4().hex)                # "always re-run": a new key every time, and so downstream too
        parts.append([(keys[e["from"]], e.get("slot")) for e in edges if e["to"] == nid])
        keys[nid] = hashlib.sha256(json.dumps(parts, default=str).encode()).hexdigest()
    return keys


NO_COPY = {"loom.Predict", "loom.Transform", "loom.Select", "loom.Show"}


def model_like(x):
    if isinstance(x, (type, types.ModuleType)):
        return False
    return any(hasattr(x, a) for a in ("fit", "partial_fit", "parameters", "state_dict"))


def protect(x):
    """A brick that mutates a model (Train, fit) must never mutate the copy held by the cache: a later run
    would silently continue training instead of starting fresh. Data is trusted not to be modified in place."""
    if not model_like(x):
        return x
    try:
        return copy.deepcopy(x)
    except Exception as exc:  # noqa: BLE001
        emit(event="log", text=f"could not copy a {type(x).__name__} for protection ({exc}); "
                               "if it is modified, mark the brick that creates it 'Always re-run'")
        return x


# ───────────────────────────── helpers ─────────────────────────────

def toposort(nodes, edges):
    ids = [n["id"] for n in nodes]
    indeg = {i: 0 for i in ids}
    for e in edges:
        indeg[e["to"]] += 1
    ready = [i for i in ids if indeg[i] == 0]
    order = []
    while ready:
        i = ready.pop(0)
        order.append(i)
        for e in edges:
            if e["from"] == i:
                indeg[e["to"]] -= 1
                if indeg[e["to"]] == 0:
                    ready.append(e["to"])
    if len(order) != len(ids):
        raise ValueError("graph has a cycle")
    return order


def resolve(target):
    mod, _, name = target.rpartition(".")
    return getattr(importlib.import_module(mod), name)


def parse_params(node):
    return {k: literal(v) for k, v in node.get("params", {}).items() if v != ""}


def load_custom(code):
    """Executes the user's custom code as the importable module `loom_custom`."""
    mod = types.ModuleType("loom_custom")
    sys.modules["loom_custom"] = mod
    # let tracebacks show the user's own source lines
    linecache.cache["<loom custom code>"] = (len(code), None, code.splitlines(True), "<loom custom code>")
    exec(compile(code, "<loom custom code>", "exec"), mod.__dict__)


def user_trace(exc):
    """A traceback without Loom's own frames: only the user's code and the libraries it called."""
    frames = [f for f in traceback.extract_tb(exc.__traceback__) if not f.filename.endswith("runner.py")]
    if not frames:                                    # the failure is inside the runner itself: show everything
        return traceback.format_exc(limit=6)
    return "".join(["Traceback (most recent call last):\n"] + traceback.format_list(frames[-10:])
                   + traceback.format_exception_only(type(exc), exc))


def pick(value, slot, src):
    if slot == "obj":
        return OBJECTS[src]
    return value if slot is None else value[slot]


def is_reference(node, edges):
    """No inputs and every outgoing edge is an "obj" edge: pass the callable/instance itself."""
    if node["target"].startswith("loom."):
        return False
    if any(e["to"] == node["id"] for e in edges):
        return False
    out = [e for e in edges if e["from"] == node["id"]]
    return bool(out) and all(e.get("slot") == "obj" for e in out)


def make_reference(node):
    obj = resolve(node["target"])
    return obj if node.get("kind") == "function" else obj(**parse_params(node))


# ───────────────────────────── model building ─────────────────────────────

def model_regions(nodes, edges):
    """{model node id: set(member ids)}: nodes between a loom.ModelInput and a loom.Model."""
    def walk(starts, step):
        seen, stack = set(), list(starts)
        while stack:
            c = stack.pop()
            if c in seen:
                continue
            seen.add(c)
            stack.extend(step(c))
        return seen
    inputs = [n["id"] for n in nodes if n["target"] == "loom.ModelInput"]
    down = walk(inputs, lambda c: [e["to"] for e in edges if e["from"] == c])
    regions = {}
    for n in nodes:
        if n["target"] == "loom.Model":
            anc = walk([e["from"] for e in edges if e["to"] == n["id"]], lambda c: [e["from"] for e in edges if e["to"] == c])
            regions[n["id"]] = anc & down
    return regions


def dry_batch(node, edges, results):
    params = parse_params(node)
    torch, np = try_import("torch"), try_import("numpy")
    up = [e for e in edges if e["to"] == node["id"]]
    if up:                                           # real data: take its first rows
        v = pick(results[up[0]["from"]], up[0].get("slot"), up[0]["from"])
        v = v[:8]
        return torch.as_tensor(as_array(v), dtype=torch.float32) if torch else v
    shape = tuple(int(d) for d in params.get("shape", (8, 4)))
    data = np.random.default_rng(0).standard_normal(shape).astype("float32")
    return torch.as_tensor(data) if torch else data


def build_model(node, members, nodes, edges, order, results):
    layer_ids = [i for i in order if i in members and nodes[i]["target"] != "loom.ModelInput"]
    input_ids = sorted(i for i in members if nodes[i]["target"] == "loom.ModelInput")
    if not layer_ids or not input_ids:
        raise ValueError("Model needs layers: connect loom.ModelInput -> layers -> loom.Model")
    out_edges = [e for e in edges if e["to"] == node["id"]]
    if not out_edges or out_edges[0]["from"] not in members:
        raise ValueError("Connect the last layer to loom.Model")
    out_edge = out_edges[0]
    spec = {}
    for i in layer_ids:
        n = nodes[i]
        if n["target"].startswith("loom."):
            raise ValueError(f"{n.get('title', n['target'])} cannot be used inside a model")
        obj, params = resolve(n["target"]), parse_params(n)
        spec[i] = ("fn", obj, params) if n.get("kind") == "function" else ("mod", obj(**params), None)
    in_edges = {i: [e for e in edges if e["to"] == i] for i in layer_ids}

    torch = try_import("torch")
    nn = torch.nn if torch else None

    class GraphModule(nn.Module if nn else object):
        def __init__(self):
            if nn:
                super().__init__()
                self.layers = nn.ModuleDict({str(i): s[1] for i, s in spec.items()
                                             if s[0] == "mod" and isinstance(s[1], nn.Module)})
            self._plain = {i: sp for i, sp in spec.items() if not (nn and sp[0] == "mod" and isinstance(sp[1], nn.Module))}
            self._trace = None

        if not nn:
            def __call__(self, *xs):
                return self.forward(*xs)

        def forward(self, *xs):
            vals = {i: xs[k] if k < len(xs) else xs[0] for k, i in enumerate(input_ids)}
            for i in layer_ids:
                args = []
                for e in in_edges[i]:
                    src = e["from"]
                    args.append(pick(vals[src] if src in vals else results[src], e.get("slot"), src))
                layers = getattr(self, "layers", None)
                if layers is not None and str(i) in layers:      # from the instance, not the closure: copies stay independent
                    kind, callee, params = "mod", layers[str(i)], None
                else:
                    kind, callee, params = self._plain[i]
                t0 = time.perf_counter()
                out = callee(*args, **params) if kind == "fn" else callee(*args)
                vals[i] = out
                if self._trace:
                    self._trace(i, out, (time.perf_counter() - t0) * 1000.0, [e["from"] for e in in_edges[i]])
            return pick(vals[out_edge["from"]], out_edge.get("slot"), out_edge["from"])

    GraphModule.__name__ = GraphModule.__qualname__ = "LoomModel"
    model = GraphModule()

    rec = []                                        # what the dry run reported, replayed when the model comes from the cache

    def say(**ev):
        emit(**ev)
        rec.append(ev)

    def trace(i, out, ms, srcs):                    # animate the dry run, layer by layer
        for s in srcs:
            say(event="flow", src=s, dst=i)
        say(event="start", id=i)
        say(event="done", id=i, ms=round(ms, 3), summary=summarize(out))

    batch = [dry_batch(nodes[i], edges, results) for i in input_ids]
    for i, b in zip(input_ids, batch):
        say(event="start", id=i)
        say(event="done", id=i, ms=0.0, summary=summarize(b))
    model._trace = trace
    try:
        if torch:
            with torch.no_grad():
                model(*batch)
        else:
            model(*batch)
    finally:
        model._trace = None
    return model, rec


# ───────────────────────────── training ─────────────────────────────

def train(model, X, y, p, loss_fn, progress):
    torch = try_import("torch")
    if torch is not None and isinstance(model, torch.nn.Module):
        return train_torch(torch, model, X, y, p, loss_fn, progress)
    if hasattr(model, "compile") and hasattr(model, "fit") and type(model).__module__.split(".")[0] in ("keras", "tensorflow"):
        return train_keras(model, X, y, p, progress)
    epochs = int(p.get("epochs", 10))
    np = try_import("numpy")
    if hasattr(model, "partial_fit"):
        classes = np.unique(as_array(y)) if (np is not None and y is not None) else None
        for ep in range(1, epochs + 1):
            check_cancel()
            t0 = time.perf_counter()
            try:
                model.partial_fit(X, y, classes=classes) if ep == 1 and classes is not None else model.partial_fit(X, y)
            except TypeError:
                model.partial_fit(X, y)
            loss = getattr(model, "loss_", None)
            metric = model.score(X, y) if (y is not None and hasattr(model, "score")) else None
            progress(epoch=ep, epochs=epochs, loss=num(loss), metric=num(metric), metric_name="score",
                     ms=(time.perf_counter() - t0) * 1000.0)
        return model
    if hasattr(model, "fit"):
        t0 = time.perf_counter()
        model.fit(X, y) if y is not None else model.fit(X)
        metric = model.score(X, y) if (y is not None and hasattr(model, "score")) else None
        progress(epoch=1, epochs=1, loss=None, metric=num(metric), metric_name="score", ms=(time.perf_counter() - t0) * 1000.0)
        return model
    raise TypeError("Train needs a torch / keras module or an estimator with fit or partial_fit")


def num(v):
    try:
        return None if v is None else float(v)
    except Exception:
        return None


def train_torch(torch, model, X, y, p, loss_fn, progress):
    nn = torch.nn
    epochs, bs = int(p.get("epochs", 10)), int(p.get("batch_size", 32))
    lr, val_split = float(p.get("lr", 1e-3)), float(p.get("val_split", 0.0))
    name = str(p.get("loss", "mse")).lower()
    dev_name = str(p.get("device", "auto"))
    dev = torch.device("cuda" if dev_name == "auto" and torch.cuda.is_available() else ("cpu" if dev_name == "auto" else dev_name))
    classification = loss_fn is None and name in ("cross_entropy", "ce")

    def tens(a, long=False):
        arr = as_array(a)
        return torch.as_tensor(arr).to(dev, torch.long if long else torch.float32)

    Xt, yt = tens(X), tens(y, long=classification)
    if loss_fn is None:
        table = {"mse": nn.MSELoss, "l1": nn.L1Loss, "huber": nn.HuberLoss, "bce": nn.BCEWithLogitsLoss,
                 "cross_entropy": nn.CrossEntropyLoss, "ce": nn.CrossEntropyLoss}
        if name not in table:
            raise ValueError(f"unknown loss '{name}'; use one of {sorted(table)} or connect a loss function")
        loss_fn = table[name]()
    opts = {"adam": torch.optim.Adam, "adamw": torch.optim.AdamW, "rmsprop": torch.optim.RMSprop,
            "sgd": lambda ps, lr: torch.optim.SGD(ps, lr=lr, momentum=0.9)}
    oname = str(p.get("optimizer", "adam")).lower()
    if oname not in opts:
        raise ValueError(f"unknown optimizer '{oname}'; use one of {sorted(opts)}")
    model.to(dev)
    opt = opts[oname](model.parameters(), lr=lr)
    n = len(Xt)
    idx = torch.randperm(n, generator=torch.Generator().manual_seed(int(p.get("seed", 0)))).to(dev)
    nval = int(n * val_split)
    tr, va = idx[: n - nval], idx[n - nval:]

    def run(out, yb):
        if not classification and out.shape != yb.shape and out.numel() == yb.numel():
            out = out.reshape(yb.shape)
        return loss_fn(out, yb), out

    for ep in range(1, epochs + 1):
        check_cancel()
        t0 = time.perf_counter()
        model.train()
        order = tr[torch.randperm(len(tr), device=dev)]
        total, seen, correct = 0.0, 0, 0
        for i in range(0, len(order), bs):
            b = order[i: i + bs]
            opt.zero_grad()
            loss, out = run(model(Xt[b]), yt[b])
            loss.backward()
            opt.step()
            total += float(loss) * len(b)
            seen += len(b)
            if classification:
                correct += int((out.argmax(1) == yt[b]).sum())
        val_loss = metric = None
        if nval:
            model.eval()
            with torch.no_grad():
                vl, vout = run(model(Xt[va]), yt[va])
            val_loss = float(vl)
            if classification:
                metric = float((vout.argmax(1) == yt[va]).float().mean())
        elif classification:
            metric = correct / max(seen, 1)
        progress(epoch=ep, epochs=epochs, loss=total / max(seen, 1), val_loss=val_loss, metric=metric,
                 metric_name="accuracy", ms=(time.perf_counter() - t0) * 1000.0)
    model.eval()
    return model


def train_keras(model, X, y, p, progress):
    keras = try_import("keras") or try_import("tensorflow.keras")
    epochs = int(p.get("epochs", 10))
    if getattr(model, "optimizer", None) is None:
        losses = {"mse": "mse", "l1": "mae", "bce": "binary_crossentropy", "cross_entropy": "sparse_categorical_crossentropy", "ce": "sparse_categorical_crossentropy"}
        loss = losses.get(str(p.get("loss", "mse")).lower(), str(p.get("loss")))
        opt = keras.optimizers.get(str(p.get("optimizer", "adam")))
        opt.learning_rate = float(p.get("lr", 1e-3))
        model.compile(optimizer=opt, loss=loss, metrics=["accuracy"] if "crossentropy" in loss else [])
    t = {"t0": time.perf_counter()}

    def on_end(ep, logs):
        if CANCEL.is_set():
            model.stop_training = True                 # keras stops after this epoch; we raise right after fit()
        now = time.perf_counter()
        acc = logs.get("val_accuracy", logs.get("accuracy"))
        progress(epoch=ep + 1, epochs=epochs, loss=num(logs.get("loss")), val_loss=num(logs.get("val_loss")),
                 metric=num(acc), metric_name="accuracy", ms=(now - t["t0"]) * 1000.0)
        t["t0"] = now
    model.fit(as_array(X), as_array(y), epochs=epochs, batch_size=int(p.get("batch_size", 32)),
              validation_split=float(p.get("val_split", 0.0)), verbose=0,
              callbacks=[keras.callbacks.LambdaCallback(on_epoch_end=on_end)])
    check_cancel()
    return model


# ───────────────────────────── dispatch ─────────────────────────────

def call_builtin(name, inputs, params):
    if name == "Predict":
        model, X = inputs[0], inputs[1]
        if hasattr(model, "predict"):
            return model.predict(X)
        torch = try_import("torch")
        if torch is not None and isinstance(model, torch.nn.Module):
            model.eval()
            with torch.no_grad():
                return model(X if hasattr(X, "shape") and hasattr(X, "dtype") and "torch" in str(type(X)) else torch.as_tensor(as_array(X), dtype=torch.float32))
        return model(X)
    if name == "Transform":
        return inputs[0].transform(inputs[1])
    if name == "Select":
        return inputs[0][int(params.get("index", 0))]
    if name == "Show":
        return inputs[0]
    if name == "ModelInput":
        return inputs[0] if inputs else None
    raise KeyError(name)


def run_node(node, inputs):
    params = parse_params(node)
    target = node["target"]
    if target.startswith("loom."):
        return call_builtin(target.split(".", 1)[1], inputs, params)
    obj = resolve(target)
    if node.get("kind") == "function":
        return obj(*inputs, **params)
    inst = obj(**params)
    OBJECTS[node["id"]] = inst
    if hasattr(inst, "fit_transform"):
        return inst.fit_transform(*inputs)
    if hasattr(inst, "fit"):
        return inst.fit(*inputs[:2]) or inst
    if callable(inst):
        return inst(*inputs)
    if hasattr(inst, "transform"):
        return inst.transform(*inputs)
    return inst


def execute(graph, cache=None, fresh=False):
    """Runs a graph and streams events. With a Cache, bricks whose definition and upstream are unchanged
    since an earlier run are not executed again; their stored results are reused ("cached": true)."""
    OBJECTS.clear()
    nodes = {n["id"]: n for n in graph["nodes"]}
    edges = graph["edges"]
    if graph.get("custom_code"):
        try:
            load_custom(graph["custom_code"])
        except BaseException as exc:  # noqa: BLE001
            emit(event="error", id=None, message=f"custom code: {type(exc).__name__}: {exc}", trace=user_trace(exc))
            return 1
    try:
        order = toposort(graph["nodes"], edges)
    except ValueError as e:
        emit(event="error", id=None, message=str(e))
        return 1
    regions = model_regions(graph["nodes"], edges)
    owned = set().union(*regions.values()) if regions else set()
    if cache is not None and fresh:
        cache.clear()
    keys = compute_keys(graph, nodes, edges, order)
    emit(event="plan", order=[i for i in order if i not in owned])
    results, t_all = {}, time.perf_counter()
    hits = misses = 0
    saved = 0.0
    try:
        for nid in order:
            if nid in owned:
                continue
            check_cancel()
            node = nodes[nid]
            in_edges = [e for e in edges if e["to"] == nid]
            for e in in_edges:
                emit(event="flow", src=e["from"], dst=nid)
            emit(event="start", id=nid)
            entry = cache.get(keys[nid]) if cache is not None else None
            if entry is not None:                                  # unchanged since an earlier run: reuse it
                results[nid] = entry["value"]
                if entry["has_obj"]:
                    OBJECTS[nid] = entry["obj"]
                for ev in entry.get("rec", []):                    # a model's layers report again, marked as cached
                    if ev["event"] == "done":
                        emit(**{**ev, "cached": True, "orig_ms": ev["ms"], "ms": 0.0})
                    else:
                        emit(**ev)
                emit(event="done", id=nid, ms=0.0, orig_ms=entry["ms"], cached=True, summary=entry["summary"])
                hits += 1
                saved += entry["ms"]
                continue
            t0 = time.perf_counter()
            rec = []
            try:
                target = node["target"]
                if target == "loom.Model":                   # its inputs are the layers it owns, not results
                    out, rec = build_model(node, regions[nid], nodes, edges, order, results)
                else:
                    inputs = [pick(results[e["from"]], e.get("slot"), e["from"]) for e in in_edges]
                    if target not in NO_COPY:
                        inputs = [protect(x) for x in inputs]
                    if target == "loom.Train":
                        out = train(inputs[0], inputs[1] if len(inputs) > 1 else None, inputs[2] if len(inputs) > 2 else None,
                                    parse_params(node), inputs[3] if len(inputs) > 3 else None,
                                    lambda **kw: emit(event="progress", id=nid, **kw))
                    elif is_reference(node, edges):
                        out = make_reference(node)
                        OBJECTS[nid] = out
                    else:
                        out = run_node(node, inputs)
            except Cancelled:
                raise
            except BaseException as exc:  # noqa: BLE001
                emit(event="error", id=nid, message=f"{type(exc).__name__}: {exc}", trace=user_trace(exc))
                return 1
            ms = (time.perf_counter() - t0) * 1000.0
            results[nid] = out
            summary = summarize(out)
            emit(event="done", id=nid, ms=round(ms, 3), summary=summary)
            misses += 1
            if cache is not None:
                cache.put(keys[nid], {"value": out, "has_obj": nid in OBJECTS, "obj": OBJECTS.get(nid), "summary": summary,
                                      "ms": ms, "rec": rec, "bytes": estimate_bytes(summary)})
    except Cancelled:
        emit(event="cancelled")
        return 1
    emit(event="finished", total_ms=round((time.perf_counter() - t_all) * 1000.0, 3),
         cache={"hits": hits, "misses": misses, "entries": len(cache.d) if cache is not None else 0,
                "bytes": cache.bytes if cache is not None else 0, "saved_ms": round(saved, 3)})
    return 0


def main():
    with open(sys.argv[1], encoding="utf-8") as f:
        graph = json.load(f)
    return execute(graph)


if __name__ == "__main__":
    sys.exit(main())
