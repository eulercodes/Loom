#!/usr/bin/env python3
"""Turns your own Python (functions and classes) into Loom bricks. Parses with `ast`; never executes the code.

    python introspect_code.py code.py --out bricks.json

Category comes from a directive comment right above the definition, e.g.  `# loom: category=Losses`,
otherwise from the name and shape of the definition (loss, activation, nn.Module layer, estimator...).
"""
import ast, json, re, sys

ACTIVATIONS = ("relu", "gelu", "silu", "swish", "sigmoid", "tanh", "softmax", "mish", "elu", "leaky", "softplus", "activation")
DIRECTIVE = re.compile(r"#\s*loom:\s*category\s*=\s*([A-Za-z][\w ]*)")
METHODS = ("fit", "fit_transform", "transform", "predict", "predict_proba", "forward", "score")


def unparse(node):
    try:
        return ast.unparse(node)
    except Exception:
        return ""


def params_of(args):
    out = []
    pos = args.posonlyargs + args.args
    defaults = [None] * (len(pos) - len(args.defaults)) + list(args.defaults)
    for a, d in zip(pos, defaults):
        if a.arg in ("self", "cls"):
            continue
        out.append({"name": a.arg, "default": unparse(d) if d is not None else "",
                    "annotation": unparse(a.annotation) if a.annotation else "", "required": d is None})
    for a, d in zip(args.kwonlyargs, args.kw_defaults):
        out.append({"name": a.arg, "default": unparse(d) if d is not None else "",
                    "annotation": unparse(a.annotation) if a.annotation else "", "required": d is None})
    return out


def directive_for(lines, lineno):
    for k in range(lineno - 2, max(lineno - 4, -1), -1):          # up to two lines above (decorators count)
        m = DIRECTIVE.search(lines[k]) if 0 <= k < len(lines) else None
        if m:
            return m.group(1).strip()
        if lines[k].strip() and not lines[k].lstrip().startswith(("#", "@")):
            break
    m = DIRECTIVE.search(lines[lineno - 1])
    return m.group(1).strip() if m else None


def categorize(name, kind, caps, bases):
    n = name.lower()
    if "loss" in n or "criterion" in n:                            return "Losses"
    if any(a in n for a in ACTIVATIONS):                           return "Activations"
    if any(b.endswith("Module") for b in bases):                   return "Layers"
    if "metric" in n or n.endswith(("_score", "accuracy")):        return "Metrics"
    if kind == "class" and "fit" in caps and "predict" in caps:    return "Models"
    if kind == "class" and ("transform" in caps or "fit_transform" in caps): return "Transformers"
    if kind == "class" and "forward" in caps:                      return "Layers"
    return "Custom"


def main():
    src = open(sys.argv[1], encoding="utf-8").read()
    out = sys.argv[sys.argv.index("--out") + 1]
    try:
        tree = ast.parse(src)
    except SyntaxError as e:
        json.dump({"package": "custom", "bricks": [], "errors": [{"line": e.lineno or 1, "message": e.msg}]}, open(out, "w"))
        return 0
    lines = src.splitlines()
    bricks = []
    for node in tree.body:
        if not isinstance(node, (ast.FunctionDef, ast.ClassDef)) or node.name.startswith("_"):
            continue
        doc = (ast.get_docstring(node) or "").strip().split("\n\n")[0].replace("\n", " ")[:400]
        if isinstance(node, ast.FunctionDef):
            kind, caps, bases, params = "function", [], [], params_of(node.args)
        else:
            kind = "class"
            bases = [unparse(b) for b in node.bases]
            methods = {m.name: m for m in node.body if isinstance(m, ast.FunctionDef)}
            caps = [m for m in METHODS if m in methods]
            if "__call__" in methods or any(b.endswith("Module") for b in bases):
                caps += [c for c in ("forward", "__call__") if c not in caps]
            init = methods.get("__init__")
            params = params_of(init.args) if init else []
        cat = directive_for(lines, node.lineno) or categorize(node.name, kind, caps, bases)
        bricks.append({"id": f"loom_custom.{node.name}", "package": "custom", "module": "loom_custom", "name": node.name,
                       "kind": kind, "category": cat, "doc": doc, "params": params, "caps": caps})
    json.dump({"package": "custom", "version": "", "bricks": bricks, "errors": []}, open(out, "w"))
    print(f"{len(bricks)} custom bricks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
