# Changelog

All notable changes to Loom are documented here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.4.0] - 2026-12-14

Fast iteration.

### Added
- **Persistent Python worker.** Runs no longer start a new interpreter: one long-lived process keeps imports alive between runs. On the bundled scikit-learn example a run went from about 780 ms to about 10 ms, and the worker imports the packages your bricks use while you are idle, so the first run is fast too (*Run > Keep Python warm*).
- **Incremental re-run.** Results of bricks whose definition and upstream are unchanged are reused (marked ⚡ on the brick and in the Timeline). Edit one parameter and only that brick and what depends on it re-run; an unchanged pipeline re-runs in about a millisecond.
- The Timeline and heat bars judge a reused brick by what it really cost, and say what was saved ("⚡ 4 of 7 reused, saved 974 ms"). Analysis (bottlenecks) does the same.
- **Run ▸ Re-run everything** (Ctrl+F5), **Clear result cache**, **Restart Python**, and a per-brick **Always re-run** switch (right-click a brick) for bricks with side effects or randomness.
- **Stop that keeps your work.** Stop now halts between bricks and between training epochs without losing the cache; pressing it again (or waiting six seconds) force-stops a brick that never returns.
- **Crash recovery.** If the worker dies, the run reports why and the next run starts a new one. Closing Loom, or Loom dying, ends the worker.
- Cache invalidation covers: parameters, upstream results, edits to custom code, and edits to files named by a parameter (modification time and size). Training never continues from a cached model: model-like inputs are copied before a brick can change them.
- Python tests for the worker protocol, caching, cancellation and the copy protection; C++ tests that drive a real worker (reuse, fresh run, stop, kill, crash recovery).
- `LOOM_CACHE_MB` sets the worker's cache budget (default 1024).

### Security
- Fixed a CodeQL finding (`py/insecure-temporary-file`): `scripts/make_examples.py` created a temporary file with `tempfile.mktemp()`. It now uses a private `TemporaryDirectory`.
- The app no longer writes predictable file names into the shared temp directory (`/tmp/loom-model-graph.json` and similar, which invite races and symlink attacks on multi-user machines). Temporary files now live in one per-process directory that only the current user can access, with an unpredictable name, removed on exit. Scan results are deleted once read.
- Regression tests: an AST check that no Python in the repo calls `mktemp`, and a C++ test that the scratch directory is private and that no source file uses the shared temp directory directly.

### Fixed
- Scalar results (a number from `accuracy_score`, an `int`) showed an empty value preview.
- `GraphModule` read its layers from a closure instead of from the instance, which would have broken a copied model (its parameters would not have received gradients).
- Tracebacks of failures inside custom code show your source lines (carried over from 0.3, now also for worker runs).

### Changed
- `runner.py` runs graphs through `execute()`; `worker.py` is the new long-lived entry point. `runner.py graph.json` still works as a one-shot.

## [0.3.0] - 2026-12-13

Editing you can trust.

### Added
- **Undo / redo** for everything that changes a pipeline: adding, deleting, moving, connecting, renaming, parameter edits and code edits. Typing in one field is a single step. The menu and toolbar name the step ("Undo Delete").
- **Copy, paste, duplicate and select all** (Ctrl+C / V / D / A). Copies keep parameters, connection slots and *object* edges, and can be pasted into another Loom window. Shortcuts only act while the canvas has focus, so they never steal Ctrl+Z or Ctrl+C from text fields.
- **Tidy layout** (Ctrl+L): a layered left-to-right layout that keeps the graph where it was. Undoable.
- **Unsaved-changes protection.** The title shows a modified marker, and closing, opening, creating a pipeline or opening a model asks first. Undoing back to the saved state clears the marker.
- **Failed bricks explain themselves.** The failing brick is selected and marked, the Inspector opens its Data tab with the message and a traceback that shows only your code (including your source lines), not Loom's internals.
- **Colour-blind-safe heat ramp** (dark blue to bright yellow, based on cividis) for the node heat bars and the Timeline share bars. Brightness rises steadily, so it also works without colour.
- GUI integration tests (a real `MainWindow`, offscreen) in `ctest`.

### Changed
- The UI is built as a library (`loom_ui`) so it can be tested; behaviour is unchanged.
- The Inspector reports which parameter changed (`edited(nodeId, param)`).
- A run's stale results for a removed brick are dropped, so a new brick can never inherit them.

## [0.2.0] - 2026-12-12

### Added
- **Timing everywhere.** A Timeline panel lists every brick in execution order with its time, a running total, its share and what the data looks like afterwards (shape, mean, std, range). The toolbar shows a live clock, then compute time and wall-clock time separately.
- **Data journey.** Per-brick value statistics (min, max, mean, std, NaN/Inf, zero fraction, histogram, preview). The Inspector's new Data tab compares a brick's output with its inputs.
- **Replay.** Saved pipelines keep their last run. *Run ▸ Replay last run* animates it again at any pace, with no Python needed.
- **Code to bricks.** A Code panel with syntax highlighting and templates (loss, activation, layer, transformer, metric). Public functions and classes become bricks in a `custom` package; the code is parsed with `ast`, never executed, and is saved inside the pipeline.
- **Model building and training.** `ModelInput` ... `Model` assembles layer bricks into one model (a `torch.nn.Module` when torch is installed) and dry-runs it so every layer reports shape and time. `Train` trains torch, Keras, and `partial_fit`/`fit` estimators with a live loss curve and optional validation split. Losses and untrained models connect through the new *object* edge.
- **ONNX inspector.** *File ▸ Open model* turns an `.onnx` file into a graph (operators, edges, weights with statistics, parameter counts). *Run* traces it with ONNX Runtime and reports real per-operator kernel times plus activation statistics.
- New checks: NaN/Inf outputs, dead activations, collapsed or exploding values, diverged training, loss that barely moves, overfitting. The LLM prompt includes value statistics and training curves.
- Examples: custom-code pipeline, training pipeline, residual ONNX CNN. The web viewer shows training curves, custom code and ONNX graphs.
- `LOOM_ENV_DIR` environment variable to choose the virtual environment; `loom --screenshot ... --replay`.
- Python test suite (`tests/python`) and a `Python tests` workflow, including a CPU PyTorch job.

### Changed
- Edge mode *Fitted object* is now *Object itself*: it also passes a function or an untrained model instance. A node with no inputs whose outgoing edges are all object edges is not called.
- The runner protocol is strict JSON: NaN and Inf are sent as strings.
- Window layout is versioned; the new docks appear in their default places once.

## [0.1.0] - 2026-12-10

First public release.

### Added
- Qt 6 desktop app for Linux, Windows and macOS with a dark theme and native icons.
- Virtual environment manager: create a venv, `pip install` packages, list what is installed.
- Package introspection: public classes and functions become bricks with signatures, docs, capabilities and an automatic category.
- Searchable brick library grouped by package and category, cached next to the environment.
- Drag-and-drop canvas with typed edge modes: whole output, tuple item `[n]`, or fitted object.
- Live execution with an animated data flow, per-brick shape and timing, heat bars and a slow-motion replay.
- Offline pipeline checks: fit-before-split leakage, scoring on the training partition, missing holdout, unset parameters, structural problems and runtime bottlenecks.
- LLM review through any OpenAI-compatible endpoint (Ollama, LM Studio, hosted APIs). Only metadata is sent.
- Export to a readable Python script; pipelines save as JSON including the last run.
- Web viewer on GitHub Pages that replays saved runs and runs the leakage check in the browser.
- CI for all three platforms, release packaging (AppImage, Windows installer and zip, macOS universal dmg).

[Unreleased]: https://github.com/eulercodes/loom/compare/v0.4.0...HEAD
[0.4.0]: https://github.com/eulercodes/loom/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/eulercodes/loom/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/eulercodes/loom/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/eulercodes/loom/releases/tag/v0.1.0
