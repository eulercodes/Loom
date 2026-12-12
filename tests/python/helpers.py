import json, os, subprocess, sys, tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PY = os.path.join(ROOT, "resources", "python")


def run_script(script, *args):
    """Runs a Loom helper script and returns (events, stderr). Non-JSON stdout lines are ignored."""
    res = subprocess.run([sys.executable, os.path.join(PY, script), *map(str, args)], capture_output=True, text=True)
    events = []
    for line in res.stdout.splitlines():
        try:
            events.append(json.loads(line))
        except ValueError:
            pass
    return events, res.stderr, res.returncode


def run_graph(graph):
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        json.dump(graph, f)
    try:
        return run_script("runner.py", f.name)
    finally:
        os.unlink(f.name)


def node(i, target, kind="function", params=None, title=None, x=0, y=0):
    return {"id": i, "target": target, "kind": kind, "title": title or target.split(".")[-1], "category": "", "package": "t",
            "x": x, "y": y, "params": params or {}}


def edge(a, b, slot=None):
    return {"from": a, "to": b, "slot": slot}


def graph(nodes, edges, code=None):
    g = {"format": "loom-graph", "version": 1, "nodes": nodes, "edges": edges}
    if code:
        g["custom_code"] = code
    return g


def by_event(events, name):
    return [e for e in events if e["event"] == name]
