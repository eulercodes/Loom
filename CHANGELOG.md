# Changelog

All notable changes to Loom are documented here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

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

[Unreleased]: https://github.com/eulercodes/loom/compare/v0.3.0...HEAD
[0.3.0]: https://github.com/eulercodes/loom/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/eulercodes/loom/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/eulercodes/loom/releases/tag/v0.1.0
