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
                    venv/bin/python  introspect_code.py → bricks from your code (ast only)
                    venv/bin/python  inspect_model.py   →  ONNX graph / traced run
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
| `progress` | `id`, `epoch`, `epochs`, `loss`, `val_loss`, `metric`, `metric_name`, `ms` (training) |
| `finished` | `total_ms` |

`done.summary` carries `type`, `shape`, `dtype`, `bytes`, `params` and `stats` (min, max, mean, std, nan, inf, zero_frac, a 24-bin histogram) plus a short `preview`. All numbers are strict JSON: NaN and Inf travel as the strings `"nan"`/`"inf"`.

## Model building and training (runner.py)
`model_regions()` finds the nodes between `loom.ModelInput` and `loom.Model`. Those nodes are *owned* by the model: the main loop skips them and `build_model()` instantiates them, assembles a `GraphModule` (a `torch.nn.Module` when torch imports, a plain callable otherwise), and dry-runs it with a small batch, emitting `flow`/`start`/`done` per layer. `train()` picks torch, Keras, or an estimator with `partial_fit`/`fit` and emits one `progress` event per epoch.

## Code to bricks
`introspect_code.py` parses your source with `ast` (never executes it) and emits bricks with id `loom_custom.<name>`. At run time `runner.py` executes the same source as the module `loom_custom`. The source lives in the graph file (`custom_code`).

## Model inspector
`inspect_model.py graph` builds one brick per ONNX operator (ids: inputs, operators, outputs), runs shape inference, and summarises weights. `inspect_model.py trace` exposes every intermediate tensor as an output, runs ONNX Runtime with optimisations disabled and profiling on, and reports per-operator kernel times with value statistics.

## Worker and result cache
`RunSession` owns one long-lived `worker.py` process (`QProcess`). Commands are JSON lines on stdin: `run` (graph, `fresh`), `cancel`, `warm` (modules), `clear_cache`, `cache_info`, `ping`, `shutdown`; events are the same JSON lines as `runner.py` plus `ready`, `cancelled`, `warmed`, `cache`, `log`. A reader thread in the worker hears `cancel` while a brick runs; it sets an event that `execute()` checks between bricks and the training loops check between epochs. Closing stdin ends the worker.

`runner.execute(graph, cache, fresh)` computes a **key per brick**: a SHA-256 of its target, kind, parameters, the modification time and size of any file a parameter names, whether it is a reference node, the custom-code hash for custom bricks, a random nonce for *Always re-run* bricks, and the keys of its upstream bricks with the edge slots. A hit emits `done` with `cached: true`, `orig_ms` and the stored summary (a cached `Model` replays its layers' events); a miss executes and stores the result in an LRU `Cache` with a byte budget. Model-like inputs are deep-copied before any brick except `Predict/Transform/Select/Show` receives them, so a cached model is never mutated.

`NodeStats` carries `ms` (this run), `origMs` and `cached`; `cost()` is what a step really costs and is what the Timeline, heat bars and `Analyzer` use. Crashes and kills are told apart by `m_expectedExit` in `RunSession`.

## Editing and history
`core/History` is a pure-Qt, snapshot-based undo stack: every committed edit stores the whole graph as JSON, consecutive commits with the same merge key (typing in one field) collapse into one step, and a *clean* marker tracks the state saved on disk. Graphs are small, so snapshots are simpler and safer than per-operation commands. `MainWindow::commitEdit()` is the single entry point; `restoreSnapshot()` rebuilds the scene, re-applies the visuals of the results that still exist, and prunes results of removed bricks. Edit shortcuts are scoped to the canvas (`Qt::WidgetWithChildrenShortcut`). `Graph::subgraph()/paste()` implement the clipboard and `Graph::autoLayout()` the tidy layout.

The UI is the static library `loom_ui`, so `tests/test_gui.cpp` can drive a real `MainWindow` offscreen.

## Replay and what the screen shows
`MainWindow` keeps two maps: `m_stats` is everything the run produced (analysis, saving) and `m_shown` is what the animation has revealed so far, so slow-motion replay never spoils results early.

## Web viewer
`docs/viewer.js` is dependency-free. Its analyzer mirrors `Analyzer.cpp`; both are tested against the files in `examples/`.
