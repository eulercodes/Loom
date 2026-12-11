# Architecture

```
┌──────────────────────────── Loom (Qt 6, C++17) ────────────────────────────┐
│  ui/       Canvas · LibraryPanel · EnvPanel · InspectorPanel · Insights    │
│  core/     Graph · Analyzer · BrickLibrary · LlmClient                     │
│            VenvManager · Introspector · RunSession   ──┐ QProcess          │
└────────────────────────────────────────────────────────┼───────────────────┘
                                                         ▼
                    venv/bin/python  introspect.py  →  bricks JSON
                    venv/bin/python  runner.py      →  JSON-lines events
```

## Core (no widgets)
- **Graph** holds nodes, edges (stable ids, slots) and serialises to JSON. `addEdge` rejects cycles; a second edge between two nodes takes the next slot. `toPython()` emits a script that mirrors the runner.
- **VenvManager** wraps `python -m venv` and `pip` through `QProcess` and streams output to the UI.
- **Introspector** runs `introspect.py` in the venv: it imports a package and its public submodules (capped, failures skipped), and records each class/function once, preferring the shortest public module path. Categories come from module and name heuristics plus capabilities.
- **BrickLibrary** keeps bricks per package, cached as JSON in `<env>/.loom`.
- **RunSession** saves the graph to a temp file, starts `runner.py`, and turns one JSON line per event (`plan`, `flow`, `start`, `done`, `error`, `finished`) into Qt signals.
- **Analyzer** holds the offline rules; **LlmClient** builds a metadata-only prompt and posts it to an OpenAI-compatible endpoint.

## UI
`CanvasScene` owns `NodeItem`/`EdgeItem` graphics items and edits the `Graph` directly. A 60 fps timer advances particles and pulses only while something is active. `MainWindow` queues run events and replays them at the chosen pace so even a millisecond-long pipeline is watchable.

## Runner protocol
One JSON object per stdout line:

| event | fields |
|---|---|
| `plan` | `order` |
| `flow` | `src`, `dst` (data moves along an edge) |
| `start` | `id` |
| `done` | `id`, `ms`, `summary` (`type`, `shape`, `dtype`, `bytes`, `len`) |
| `error` | `id`, `message`, `trace` |
| `finished` | `total_ms` |

## Web viewer
`docs/viewer.js` is dependency-free. Its analyzer mirrors `Analyzer.cpp`; both are tested against the files in `examples/`.
