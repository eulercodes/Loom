#!/usr/bin/env python3
"""Loom model inspector (ONNX): a Netron-style graph, plus a traced run with real per-operator timings.

    python inspect_model.py graph model.onnx --out graph.json
    python inspect_model.py trace model.onnx [--shape 1,3,224,224]     # JSON-lines events like runner.py

`graph` writes a Loom graph (one brick per operator, weights summarised under node "info").
`trace` runs the model with ONNX Runtime (optimisations off, profiling on) on random inputs of the
right shape and streams, for every operator: kernel time, output shape, and value statistics.
Requires: pip install onnx onnxruntime numpy
"""
import json, os, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from runner import emit, summarize  # noqa: E402

CATEGORY = {}
for cat, ops in {
    "Layers": "Conv ConvTranspose Gemm MatMul MatMulInteger LSTM GRU RNN Attention Embedding Gather".split(),
    "Activations": "Relu LeakyRelu PRelu Elu Selu Celu Sigmoid Tanh Softmax LogSoftmax Gelu HardSigmoid HardSwish Softplus Softsign Mish Erf".split(),
    "Normalization": "BatchNormalization LayerNormalization InstanceNormalization GroupNormalization LRN Dropout".split(),
    "Pooling": "MaxPool AveragePool GlobalAveragePool GlobalMaxPool LpPool ReduceMean ReduceMax ReduceSum".split(),
    "Glue": "Input Output".split(),
}.items():
    for op in ops:
        CATEGORY[op] = cat


def category(op):
    return CATEGORY.get(op, "Tensor ops")


def dims(vi):
    tt = vi.type.tensor_type
    return [d.dim_value if d.HasField("dim_value") else (d.dim_param or "?") for d in tt.shape.dim]


def load(path):
    import onnx
    model = onnx.load(path)
    try:
        model = onnx.shape_inference.infer_shapes(model)
    except Exception:
        pass
    for i, n in enumerate(model.graph.node):          # unique, stable names (also used to match profiler events)
        n.name = f"n{i}"
    return model


def structure(model):
    """Shared by `graph` and `trace` so node ids always agree. ids: inputs, then operators, then outputs."""
    import onnx
    g = model.graph
    init = {i.name for i in g.initializer}
    inputs = [i for i in g.input if i.name not in init]
    nodes, producer, nid = [], {}, 1
    for vi in inputs:
        nodes.append({"id": nid, "op": "Input", "title": vi.name, "ins": [], "outs": [vi.name], "node": None})
        producer[vi.name] = (nid, 0)
        nid += 1
    for n in g.node:
        nodes.append({"id": nid, "op": n.op_type, "title": n.op_type, "ins": list(n.input), "outs": list(n.output), "node": n})
        for k, o in enumerate(n.output):
            producer[o] = (nid, k)
        nid += 1
    for vi in g.output:
        nodes.append({"id": nid, "op": "Output", "title": vi.name, "ins": [vi.name], "outs": [], "node": None})
        nid += 1
    edges = []
    for n in nodes:
        for t in n["ins"]:
            if t in producer:
                src, k = producer[t]
                multi = len(next(x for x in nodes if x["id"] == src)["outs"]) > 1
                edges.append({"from": src, "to": n["id"], "slot": k if multi else None, "tensor": t})
    return nodes, edges, init


def layout(nodes, edges):
    depth = {n["id"]: 0 for n in nodes}
    for _ in range(len(nodes)):
        changed = False
        for e in edges:
            if depth[e["to"]] < depth[e["from"]] + 1:
                depth[e["to"]] = depth[e["from"]] + 1
                changed = True
        if not changed:
            break
    cols = {}
    for n in nodes:
        cols.setdefault(depth[n["id"]], []).append(n["id"])
    pos = {}
    for d, ids in cols.items():
        for k, i in enumerate(ids):
            pos[i] = (d * 250, (k - (len(ids) - 1) / 2) * 110)
    return pos


def weight_info(arr, name):
    import numpy as np
    a = np.asarray(arr)
    f = a.astype("float64").reshape(-1) if a.size else a.reshape(-1)
    info = {"name": name, "shape": list(a.shape), "count": int(a.size), "dtype": str(a.dtype)}
    if f.size and a.dtype.kind in "biuf":
        info.update(mean=float(f.mean()), std=float(f.std()), min=float(f.min()), max=float(f.max()), zero_frac=float((f == 0).mean()))
    return info


def attr_text(a):
    import onnx
    try:
        v = onnx.helper.get_attribute_value(a)
        if isinstance(v, bytes):
            v = v.decode(errors="replace")
        elif hasattr(v, "dims"):
            v = f"tensor{list(v.dims)}"
        elif isinstance(v, (list, tuple)):
            v = [x.decode() if isinstance(x, bytes) else x for x in v]
        return str(v)[:80]
    except Exception:
        return "?"


def cmd_graph(path, out):
    import onnx
    from onnx import numpy_helper
    model = load(path)
    g = model.graph
    nodes, edges, init = structure(model)
    inits = {i.name: i for i in g.initializer}
    vinfo = {v.name: v for v in list(g.value_info) + list(g.input) + list(g.output)}
    pos = layout(nodes, edges)
    total = 0
    jn = []
    for n in nodes:
        info, params, attrs = {"op": n["op"]}, {}, []
        if n["node"] is not None:
            for a in n["node"].attribute:
                params[a.name] = attr_text(a)
                attrs.append({"name": a.name, "default": "", "annotation": "", "required": False})
            ws = [weight_info(numpy_helper.to_array(inits[t]), t) for t in n["ins"] if t in inits]
            info["weights"] = ws[:40]
            info["params"] = sum(w["count"] for w in ws)
            total += info["params"]
        info["outputs"] = [{"name": o, "shape": dims(vinfo[o]) if o in vinfo else [],
                            "dtype": onnx.TensorProto.DataType.Name(vinfo[o].type.tensor_type.elem_type) if o in vinfo else ""}
                           for o in n["outs"]]
        if n["op"] == "Output" and n["ins"] and n["ins"][0] in vinfo:
            info["outputs"] = [{"name": n["ins"][0], "shape": dims(vinfo[n["ins"][0]]), "dtype": ""}]
        cat = category(n["op"])
        jn.append({"id": n["id"], "target": f"onnx::{n['op']}", "kind": "op", "title": n["title"] if n["op"] in ("Input", "Output") else n["op"],
                   "category": cat, "package": "onnx", "x": pos[n["id"]][0], "y": pos[n["id"]][1], "params": params, "info": info,
                   "brick": {"id": f"onnx::{n['op']}", "package": "onnx", "module": "onnx", "name": n["op"], "kind": "op",
                             "category": cat, "doc": f"ONNX operator {n['op']}", "params": attrs, "caps": []}})
    ins = [i for i in g.input if i.name not in init]
    meta = {"model": {"path": os.path.abspath(path), "format": "onnx", "params": total, "ops": len(g.node),
                      "opset": max((o.version for o in model.opset_import), default=0), "producer": model.producer_name,
                      "inputs": [{"name": i.name, "shape": dims(i)} for i in ins]}}
    json.dump({"format": "loom-graph", "version": 1, "meta": meta, "nodes": jn,
               "edges": [{"from": e["from"], "to": e["to"], "slot": e["slot"]} for e in edges]}, open(out, "w"))
    print(f"{len(jn)} nodes, {total} parameters")
    return 0


def np_dtype(elem):
    import onnx
    from onnx import helper
    return helper.tensor_dtype_to_np_dtype(elem)


def cmd_trace(path, shape_arg):
    import numpy as np
    import onnx
    import onnxruntime as ort
    model = load(path)
    g = model.graph
    nodes, edges, init = structure(model)
    existing = {o.name for o in g.output}
    vinfo = {v.name: v for v in list(g.value_info) + list(g.input) + list(g.output)}
    expose = []
    for n in g.node:                                   # expose every intermediate tensor as an output
        for o in n.output:
            if o and o not in existing:
                g.output.append(vinfo[o] if o in vinfo else onnx.helper.make_tensor_value_info(o, onnx.TensorProto.FLOAT, None))
                existing.add(o)
                expose.append(o)
    tmp = tempfile.mkdtemp(prefix="loom-ort-")
    so = ort.SessionOptions()
    so.enable_profiling = True
    so.profile_file_prefix = os.path.join(tmp, "prof")
    so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_DISABLE_ALL
    sess = ort.InferenceSession(model.SerializeToString(), so, providers=["CPUExecutionProvider"])
    feeds, rng = {}, np.random.default_rng(0)
    user_shape = [int(x) for x in shape_arg.split(",")] if shape_arg else None
    for k, i in enumerate([i for i in g.input if i.name not in init]):
        shp = [d if isinstance(d, int) and d > 0 else 1 for d in dims(i)]
        if k == 0 and user_shape:
            shp = user_shape
        dt = np_dtype(i.type.tensor_type.elem_type)
        feeds[i.name] = rng.standard_normal(shp).astype(dt) if np.dtype(dt).kind == "f" else np.zeros(shp, dtype=dt)
    names = [o.name for o in sess.get_outputs()]
    emit(event="plan", order=[n["id"] for n in nodes])
    sess.run(names, feeds)                              # warm-up
    t0 = time.perf_counter()
    vals = dict(zip(names, sess.run(names, feeds)))
    total_ms = (time.perf_counter() - t0) * 1000.0
    prof = sess.end_profiling()
    dur = {}
    for ev in json.load(open(prof)):
        if ev.get("cat") == "Node" and ev.get("name", "").endswith("_kernel_time"):
            dur.setdefault(ev["name"][: -len("_kernel_time")], []).append(ev.get("dur", 0) / 1000.0)
    for n in nodes:
        for e in [e for e in edges if e["to"] == n["id"]]:
            emit(event="flow", src=e["from"], dst=n["id"])
        emit(event="start", id=n["id"])
        if n["op"] == "Input":
            summ, ms = summarize(feeds[n["outs"][0]]), 0.0
        elif n["op"] == "Output":
            summ, ms = summarize(vals[n["ins"][0]]), 0.0
        else:
            summ = summarize(vals[n["outs"][0]])
            ms = min(dur.get(n["node"].name, [0.0]))
        emit(event="done", id=n["id"], ms=round(ms, 4), summary=summ)
    emit(event="finished", total_ms=round(total_ms, 3))
    return 0


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("graph", "trace"):
        print(__doc__)
        return 2
    try:
        if sys.argv[1] == "graph":
            return cmd_graph(sys.argv[2], sys.argv[sys.argv.index("--out") + 1])
        shape = sys.argv[sys.argv.index("--shape") + 1] if "--shape" in sys.argv else ""
        return cmd_trace(sys.argv[2], shape)
    except ImportError as e:
        emit(event="error", id=None, message=f"{e}. Install the missing package in your Loom environment: pip install onnx onnxruntime numpy")
        return 1
    except Exception as e:  # noqa: BLE001
        emit(event="error", id=None, message=f"{type(e).__name__}: {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
