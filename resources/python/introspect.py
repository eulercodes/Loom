#!/usr/bin/env python3
"""Loom introspector.

Imports a package inside the active virtual environment and writes a JSON
description of its public classes and functions ("bricks").

    python introspect.py <package> --out bricks.json [--max-modules 400]

Importing third-party modules can run their top-level code. Loom only
ever runs this inside the virtual environment you chose.
"""
import argparse, contextlib, importlib, inspect, io, json, pkgutil, sys, traceback

CAPS = ("fit", "fit_transform", "transform", "predict", "predict_proba",
        "forward", "score", "__call__")

def has_instance_call(cls):
    """True when instances (not the class itself) are callable, e.g. torch.nn.Module."""
    return any("__call__" in vars(k) for k in getattr(cls, "__mro__", ()) if k is not object)

def class_caps(cls):
    caps = [c for c in CAPS if c != "__call__" and hasattr(cls, c)]
    if has_instance_call(cls):
        caps.append("__call__")
    return caps

def guess_category(module, name, kind, caps):
    m, n = module.lower(), name.lower()
    est = "fit" in caps and "predict" in caps
    if "metric" in m:                                   return "Metrics"
    if "loss" in n or "criterion" in n or ".loss" in m: return "Losses"
    if "datasets" in m or n.startswith(("load_", "fetch_", "make_")): return "Datasets"
    if "model_selection" in m:                          return "Model Selection"
    if "ensemble" in m:                                 return "Ensembles"
    if "cluster" in m:                                  return "Clustering"
    if "decomposition" in m or "manifold" in m:         return "Decomposition"
    if any(t in m for t in ("preprocessing", "feature_extraction", "feature_selection", "impute")):
        return "Preprocessing"
    if kind == "class" and ("optim" in m or "scheduler" in m): return "Optimizers"
    if kind == "class" and not est and any(t in m for t in (".nn.", "nn.modules", "layers", "torch.nn")):
        return "Layers"
    if est:                                             return "Models"
    if "fit_transform" in caps or "transform" in caps:  return "Transformers"
    if kind == "class" and "forward" in caps:           return "Layers"
    return "Utilities"

def describe_params(obj):
    try:
        sig = inspect.signature(obj)
    except (TypeError, ValueError):
        return []
    out = []
    for p in sig.parameters.values():
        if p.name in ("self", "cls") or p.kind in (p.VAR_POSITIONAL, p.VAR_KEYWORD):
            continue
        has_default = p.default is not inspect.Parameter.empty
        try:
            default = repr(p.default) if has_default else ""
        except Exception:
            default = "<?>"
        ann = ""
        if p.annotation is not inspect.Parameter.empty:
            ann = getattr(p.annotation, "__name__", str(p.annotation))
        out.append({"name": p.name, "default": default[:80],
                    "annotation": ann[:60], "required": not has_default})
    return out

def first_line(doc):
    if not doc:
        return ""
    doc = inspect.cleandoc(doc)
    return doc.split("\n\n")[0].replace("\n", " ")[:400]

def public_names(mod):
    names = getattr(mod, "__all__", None)
    if isinstance(names, (list, tuple)):
        return [n for n in names if isinstance(n, str)]
    return [n for n in dir(mod) if not n.startswith("_")]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("package")
    ap.add_argument("--out", required=True)
    ap.add_argument("--max-modules", type=int, default=400)
    args = ap.parse_args()

    top = args.package.split(".")[0]
    errors, modules = [], []
    sink = io.StringIO()
    with contextlib.redirect_stdout(sink), contextlib.redirect_stderr(sink):
        try:
            root = importlib.import_module(args.package)
        except Exception as e:
            json.dump({"package": args.package, "bricks": [], "errors": [f"import failed: {e}"]},
                      open(args.out, "w"))
            return 1
        modules.append(root)
        path = getattr(root, "__path__", None)
        if path:
            for info in pkgutil.walk_packages(path, root.__name__ + ".", onerror=lambda n: None):
                if len(modules) >= args.max_modules:
                    break
                if any(part.startswith("_") or part in ("tests", "test", "testing", "conftest", "setup")
                       for part in info.name.split(".")):
                    continue
                try:
                    modules.append(importlib.import_module(info.name))
                except BaseException as e:   # noqa: BLE001 - optional deps, SystemExit, ...
                    errors.append(f"{info.name}: {type(e).__name__}")

        seen = {}
        for mod in modules:
            for name in public_names(mod):
                try:
                    obj = getattr(mod, name)
                except Exception:
                    continue
                if not (inspect.isclass(obj) or inspect.isfunction(obj) or inspect.isbuiltin(obj)):
                    continue
                home = getattr(obj, "__module__", "") or ""
                if home.split(".")[0] != top:
                    continue
                kind = "class" if inspect.isclass(obj) else "function"
                caps = class_caps(obj) if kind == "class" else []
                brick = {
                    "id": f"{mod.__name__}.{name}",
                    "package": top, "module": mod.__name__, "name": name, "kind": kind,
                    "category": guess_category(mod.__name__, name, kind, caps),
                    "doc": first_line(getattr(obj, "__doc__", "")),
                    "params": describe_params(obj), "caps": caps,
                }
                prev = seen.get(id(obj))
                if prev is None or len(brick["module"]) < len(prev["module"]):
                    seen[id(obj)] = brick

    bricks = sorted(seen.values(), key=lambda b: (b["category"], b["name"]))
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump({"package": top, "version": getattr(root, "__version__", ""),
                   "bricks": bricks, "errors": errors[:50]}, f)
    print(f"{len(bricks)} bricks from {len(modules)} modules")
    return 0

if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception:
        traceback.print_exc()
        sys.exit(2)
