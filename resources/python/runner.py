#!/usr/bin/env python3
"""Loom runner.

Executes a Loom graph (JSON) in topological order and streams one JSON
event per line to stdout so the desktop app can animate the data flow live.

    python runner.py graph.json

Dispatch rules for a brick given the outputs of its upstream bricks (inputs):
    function         -> fn(*inputs, **params)
    class            -> obj = Class(**params), then the first match of:
                        fit_transform(*inputs) | fit(*inputs[:2]) -> obj
                        | obj(*inputs) | transform(*inputs)
    loom.Predict  -> model.predict(X)  (or model(X) for callables)
    loom.Transform-> fitted.transform(X)   (reuse a fitted preprocessor)
    loom.Select   -> inputs[0][params["index"]]
    loom.Show     -> prints a summary and passes input through
An edge may carry "slot": an int picks inputs[slot] of a tuple/list output;
"obj" passes the fitted object itself instead of the transformed data.
"""
import ast, importlib, json, sys, time, traceback

def emit(**ev):
    sys.__stdout__.write(json.dumps(ev, default=str) + "\n")
    sys.__stdout__.flush()

def literal(v):
    try:
        return ast.literal_eval(v)
    except Exception:
        return v

def summarize(x):
    s = {"type": type(x).__name__}
    shape = getattr(x, "shape", None)
    if shape is not None:
        try:
            s["shape"] = [int(d) for d in shape]
        except Exception:
            s["shape"] = str(shape)
    elif isinstance(x, (list, tuple, dict, set)):
        s["len"] = len(x)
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
    return s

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

def call_builtin(name, inputs, params):
    if name == "Predict":
        model, X = inputs[0], inputs[1]
        if hasattr(model, "predict"):
            return model.predict(X)
        try:
            import torch
            with torch.no_grad():
                return model(X)
        except ImportError:
            return model(X)
    if name == "Transform":
        return inputs[0].transform(inputs[1])
    if name == "Select":
        return inputs[0][int(params.get("index", 0))]
    if name == "Show":
        return inputs[0]
    raise KeyError(name)

OBJECTS = {}   # node id -> fitted/constructed object

def run_node(node, inputs):
    params = {k: literal(v) for k, v in node.get("params", {}).items() if v != ""}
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

def main():
    graph = json.load(open(sys.argv[1], encoding="utf-8"))
    nodes = {n["id"]: n for n in graph["nodes"]}
    edges = graph["edges"]
    try:
        order = toposort(graph["nodes"], edges)
    except ValueError as e:
        emit(event="error", id=None, message=str(e))
        return 1
    emit(event="plan", order=order)
    results, t_all = {}, time.perf_counter()
    for nid in order:
        node = nodes[nid]
        inputs = []
        for e in [e for e in edges if e["to"] == nid]:
            emit(event="flow", src=e["from"], dst=nid)
            slot = e.get("slot")
            if slot == "obj":
                inputs.append(OBJECTS[e["from"]])
            else:
                val = results[e["from"]]
                inputs.append(val[slot] if slot is not None else val)
        emit(event="start", id=nid)
        try:
            if not node["target"].startswith("loom."):
                resolve(node["target"])          # import cost is not the brick's cost
            t0 = time.perf_counter()
            out = run_node(node, inputs)
        except BaseException as exc:  # noqa: BLE001
            emit(event="error", id=nid, message=f"{type(exc).__name__}: {exc}",
                 trace=traceback.format_exc(limit=4))
            return 1
        ms = (time.perf_counter() - t0) * 1000.0
        results[nid] = out
        emit(event="done", id=nid, ms=round(ms, 3), summary=summarize(out))
    emit(event="finished", total_ms=round((time.perf_counter() - t_all) * 1000.0, 3))
    return 0

if __name__ == "__main__":
    sys.exit(main())
