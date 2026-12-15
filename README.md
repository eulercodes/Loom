<p align="center">
  <img src="docs/assets/banner.png" alt="Loom: weave machine learning pipelines from any Python package" width="100%">
</p>

<p align="center">
  <a href="https://github.com/eulercodes/loom/actions/workflows/ci.yml"><img src="https://github.com/eulercodes/loom/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/eulercodes/loom/releases/latest"><img src="https://img.shields.io/github/v/release/eulercodes/loom?color=3DD6C8&label=release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-MIT-4A90E8" alt="MIT licence"></a>
  <img src="https://img.shields.io/badge/Qt-6-3EBAD6" alt="Qt 6">
  <img src="https://img.shields.io/badge/Linux%20%C2%B7%20Windows%20%C2%B7%20macOS-555" alt="Platforms">
  <a href="https://eulercodes.github.io/loom/"><img src="https://img.shields.io/badge/web%20viewer-open-3DD6C8" alt="Web viewer"></a>
</p>

**Loom** is a desktop app for building machine learning pipelines out of bricks. It creates a Python virtual environment, installs the packages you ask for, reads every public class and function in them, and gives you a searchable library of bricks to weave together on a canvas. Run the pipeline and watch the data move along the connections, with the **time, shape and statistics of every step**. Write your own losses and layers and they become bricks too. Assemble and train a `torch` model, or open an `.onnx` file and inspect every operator. An LLM you choose reviews the result for **data leakage** and **bottlenecks**.

<p align="center">
  <img src="docs/assets/screenshot-leaky.png" alt="Loom running a pipeline that scales the data before splitting it; the Insights panel flags the leak and the Timeline lists every step" width="100%">
</p>

> A real run of `examples/leaky_pipeline.loom.json`: the scaler sees every row before the split, and Loom says so. The Timeline at the bottom lists every step with its time and what the data looks like after it.

## Why

Notebooks hide the shape of a model. A diagram shows it but does not run. Loom is both: the diagram is the program, so what you see is what executes, and its structure is something a tool can reason about. That is what makes the leakage checks, per-step timing and live training curves possible.

## Features

- **Any package becomes bricks.** Scan `scikit-learn`, `torch`, `xgboost` or your own library. Loom indexes signatures, defaults, docs and capabilities and sorts bricks into categories such as Models, Preprocessing, Metrics, Datasets and Layers.
- **Environments handled for you.** Create a venv, `pip install`, list installed packages, all from the app.
- **A canvas like a lego set.** Drag from the library, wire output ports to input ports, edit parameters in the inspector. Connections carry the whole output, one item of a tuple (`train_test_split` returns four), or the object itself (a fitted scaler, a loss function, an untrained model).
- **Time every step.** A live clock, then *compute* and *wall-clock* time. A Timeline lists each brick in execution order with its time, a running total and its share.
- **Watch the data change.** Particles travel along each connection as bricks run. Every brick reports shape, dtype and value statistics; the Inspector's Data tab shows a histogram and compares the output with the inputs.
- **Your code, as bricks.** Write a loss, activation, layer, transformer or metric in the Code panel; it appears in the library.
- **Build, train, inspect.** Assemble a model from layer bricks and train it with a live loss curve, or open an ONNX model and see every operator with real kernel timings.
- **Leakage, numerics and training checks.** Fast offline rules on every pipeline; an LLM adds a deeper review with concrete suggestions.
- **Fast iteration.** A persistent Python worker and an incremental cache: edit one parameter and only what depends on it re-runs.
- **Edit without fear.** Undo/redo for every change, copy/paste/duplicate, tidy layout, and a prompt before you lose unsaved work.
- **Replay, export, share.** Saved pipelines keep their last run and replay at any pace, even without Python. Export a readable script. Open files in the [web viewer](https://eulercodes.github.io/loom/#viewer).
- **Native builds.** Qt 6 and C++17 on Linux, Windows and macOS.

<p align="center">
  <img src="docs/assets/screenshot-training.png" alt="Training with a live accuracy curve in the Inspector" width="49%">
  <img src="docs/assets/screenshot-onnx.png" alt="An ONNX model with per-operator timings" width="49%">
</p>

## Install

Download a package from the [latest release](https://github.com/eulercodes/loom/releases/latest):

| Platform | File | Notes |
|---|---|---|
| Linux | `Loom-x86_64.AppImage` | `chmod +x` and run |
| Windows | `Loom-windows-x64-setup.exe` or `Loom-windows-x64.zip` | Unsigned: SmartScreen may warn |
| macOS | `Loom-macos-universal.dmg` | Unsigned: right-click > Open the first time |

You also need **Python 3.9+** on the machine; Loom uses it to create environments.

### Build from source

Requires Qt 6.2+ (Widgets, Network, Test), CMake 3.21+ and a C++17 compiler.

```bash
git clone https://github.com/eulercodes/loom.git
cd loom
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/loom
```

## Your first pipeline in two minutes

1. Open the **Environment** tab, press **Create environment**.
2. Type `scikit-learn` and press **Install and scan**. Loom fills the **Bricks** tab with about 900 bricks.
3. Choose **File > Examples > Leaky pipeline** and press **Run**. Watch the flow, read the **Timeline**, then open **Insights** for the leakage finding.
4. Open **Clean pipeline** and compare: the scaler is fitted after the split and reused on the test data through an *object* connection.
5. Press **Run > Replay last run** to watch it again in slow motion. Build your own: search for `random forest`, drag it in, connect, run.

## Editing

| Action | Shortcut (canvas focused) |
|---|---|
| Undo / Redo | Ctrl+Z / Ctrl+Shift+Z or Ctrl+Y |
| Copy / Paste / Duplicate | Ctrl+C / Ctrl+V / Ctrl+D |
| Select all | Ctrl+A (drag on empty canvas to box-select) |
| Delete | Delete or Backspace |
| Run / Re-run everything / Stop | Ctrl+R / Ctrl+F5 / Ctrl+. |
| Tidy layout | Ctrl+L |
| Pan / zoom | middle-drag / scroll wheel |

Every change is undoable, and the Edit menu says what: *Undo Delete*, *Undo Edit test_size*. Typing in one parameter field counts as one step. Copies keep parameters, connection slots and object edges, and the clipboard holds plain JSON, so you can paste into another Loom window. Shortcuts act only while the canvas has focus; in the Code panel and in text fields Ctrl+Z and Ctrl+C keep their normal meaning.

The window title shows a modified marker while the pipeline differs from the file on disk (undoing back to the saved state clears it), and closing, opening or creating a pipeline asks before discarding changes.

When a brick fails, Loom selects it, marks it red and opens its **Data** tab with the message and a traceback that shows only your code and the libraries it called, with your own source lines, not Loom's internals.

The heat bars on bricks and in the Timeline use a dark-blue-to-yellow ramp (cividis) instead of red-green, so they stay readable with colour blindness; brighter always means a larger share of the run.

## Fast iteration

Loom runs your pipeline in **one long-lived Python worker** instead of starting Python every time, and it **reuses the result of every brick that did not change**.

- A brick is re-run only if its parameters, its upstream results, the custom code it uses, or a file named by one of its parameters changed. Reused bricks are marked ⚡ on the canvas and in the Timeline, and the Timeline says what was saved (`⚡ 4 of 7 reused, saved 974 ms`). The Timeline and heat bars still show each brick's *real cost*, not the near-zero time of a reused one.
- On the bundled scikit-learn pipeline a run went from about **780 ms** (a new process every time) to about **10 ms** recomputing everything, and about **1 ms** when nothing changed. While you build, the worker imports the packages your bricks use, so the first run is fast too (*Run > Keep Python warm*, on by default). These are small-data numbers from the author's machine; with real data the saving is whatever your slow bricks cost.
- **Run ▸ Re-run everything** (Ctrl+F5) ignores the cache. **Clear result cache** and **Restart Python** (fresh imports, e.g. after installing a package, which Loom does for you) are in the same menu.
- **Right-click a brick ▸ Always re-run this brick** (marked ↻) for bricks with side effects or randomness that should not be reused, for example `train_test_split` without a `random_state` when you want a new split every run. Bricks downstream of it re-run too.
- **Stop** halts between bricks and between training epochs and keeps everything that finished. Press it again, or wait six seconds, to force-stop a brick that never returns (that loses the cache). If the worker crashes, Loom says why and starts a new one on the next run.

What to know:

- Models are protected: a brick that trains or fits a model works on a **copy**, so a cached untrained model is never trained "again" by a re-run. **Arrays and data frames are not copied**: a brick that modifies its input in place can corrupt the cached upstream result. If a brick does that, mark it (or its upstream) *Always re-run*.
- Results live in the worker's memory, up to 1 GB by default (`LOOM_CACHE_MB`), evicting the least recently used. *Restart Python* frees it all.
- Files are tracked by modification time and size. Changes that do not touch the file (a database, a web API) are not noticed; use *Always re-run*.

## Time every step, watch the data change

While a pipeline runs, the toolbar shows a live clock; afterwards it shows **compute** time (inside Python, summed over steps) and **wall-clock** time (including Python start-up and imports) separately. The **Timeline** panel lists every brick in execution order:

| Column | Meaning |
|---|---|
| Output | shape, dtype and, for models, parameter count |
| Time, Σ | the brick's time and the running total |
| Share | a bar showing its share of the whole run |
| Mean, Std, Range | what the values look like after this step |

Select a brick and open the **Data** tab in the Inspector: a histogram of its output, the mean marked, a preview of the first values, and a *Change* line comparing the output with its first input (for example `mean 0.679 → 0.417, std 0.493 → 0.617`). Rows with NaN or Inf are shown in red.

Saved pipelines (`File > Save`) include their last run. **Run > Replay last run** animates it again at any pace (Live, Slow, Cinematic), and the [web viewer](https://eulercodes.github.io/loom/#viewer) can play the same file. Replay needs no Python.

## Your code, as bricks

Open the **Code** panel and write Python, or insert a template (loss, activation, `torch.nn.Module` layer, transformer, metric):

```python
# loom: category=Losses
def my_loss(pred, target, delta: float = 1.0):
    """Huber loss."""
    import torch
    err = pred.reshape(target.shape) - target
    return torch.where(err.abs() < delta, 0.5 * err ** 2, delta * (err.abs() - 0.5 * delta)).mean()
```

Every public function and class becomes a brick in the **custom** package, with its parameters, defaults and docstring. Loom reads the code with Python's `ast` module and **never executes it to do so**; it runs only when you press Run. The category comes from a `# loom: category=...` comment above the definition, or from the name and shape (loss, activation, `nn.Module`, `fit`/`transform`...). The code is saved inside the pipeline file.

To use a function itself rather than its result, for example a loss for `Train`, connect it with an **object** edge (right-click an edge > *Object itself*). A brick with no inputs whose outgoing edges are all object edges is not called; it just provides the function.

## Build and train a model

Three built-in bricks (category **Training**):

- **ModelInput**: the start of a model. Give it a dummy batch shape such as `(8, 4)`, or connect real data.
- **Model**: the end. Everything between `ModelInput` and `Model` is assembled into **one model**: a `torch.nn.Module` when torch is installed. Layers can be `torch.nn.Linear` bricks, your own `nn.Module` classes, or functions (`torch.relu`, your own activation), and can branch and merge. The model is dry-run once, so **every layer reports its output shape and time** and the data animates through it.
- **Train**: inputs in order `model, X, y` and optionally a loss function (object edge). Parameters: `epochs`, `lr`, `batch_size`, `optimizer` (adam, adamw, sgd, rmsprop), `loss` (mse, l1, huber, bce, cross_entropy), `val_split`, `device`. It streams loss (and validation loss and accuracy) per epoch to a live curve, and the Insights panel flags divergence, a loss that barely moves, and overfitting.

`Train` also accepts Keras models, and any estimator with `partial_fit` (one epoch per call) or `fit`. See `examples/training_pipeline.loom.json`.

## Inspect an existing model (ONNX)

**File > Open model (ONNX)** turns an `.onnx` file into a graph: one brick per operator, colored by kind (layers, activations, normalisation, pooling, tensor ops), with edges, tensor shapes from shape inference, **weights with their statistics and parameter counts**. Press **Run** to trace it with ONNX Runtime: Loom feeds random inputs of the right shape (set your own with *Run > Model input shape*) and reports, for every operator, the **real kernel time**, output shape and value statistics, animated along the graph. Optimisations are disabled so every operator is measured separately, which means times differ from an optimised deployment.

Loom installs `onnx` and `onnxruntime` into the environment on request. For PyTorch or TensorFlow models, export to ONNX first (`torch.onnx.export`, `tf2onnx`). Try `examples/tiny_cnn.onnx`, a small residual CNN.

## How bricks run

Each brick receives the outputs of its upstream bricks, in the order the connections were made (edge labels show `arg 1`, `arg 2`, ...).

| Brick type | What Loom does |
|---|---|
| function | `fn(*inputs, **params)` |
| class with `fit_transform` | `Class(**params).fit_transform(*inputs)`; output is the transformed data, the fitted object is available through an *object* connection |
| class with `fit` | `Class(**params).fit(*inputs[:2])`; output is the fitted model |
| callable class (e.g. `torch.nn.Module`) | `Class(**params)(*inputs)` |
| reference node (no inputs, only object edges out) | not called; provides the function or instance itself |
| `Predict` | `model.predict(X)`, or `model(X)` under `no_grad` for torch |
| `Transform` | `fitted.transform(X)` |
| `Select` | `inputs[0][index]` |
| `ModelInput` ... `Model` | the bricks in between are assembled into one model |
| `Train` | trains `model` on `X`, `y` with live progress |

Parameters are Python literals (`0.25`, `"gini"`, `[1, 2]`, `None`); anything that does not parse is passed as a string. `File > Export Python script` writes the same logic as plain code; model building and training bricks are not exported yet.

## Checks

| Check | Severity | Triggers when |
|---|---|---|
| Fit before split | high | a scaler, encoder, imputer or decomposition (including your own `fit`/`transform` classes) is upstream of `train_test_split`, a `KFold`, or `cross_val_score` |
| NaN or Inf | high | a brick's output contains them |
| Diverged training | high | the loss became NaN or Inf |
| Scoring the training half | warning | a metric reads slot 0 or 2 of `train_test_split` |
| No holdout | warning | a model is fitted and no splitter exists |
| Bottleneck | warning | one brick takes at least 40 % of a run (and 50 ms), or produces more than 256 MB |
| Dead activations | warning | an activation brick outputs more than 90 % zeros |
| Collapsed or exploding values | warning | output std below 1e-6, or magnitudes above 1e6 |
| Loss barely moved | warning | six or more epochs and under 5 % improvement |
| Overfitting | warning | validation loss rose more than 15 % from its best while training loss kept falling |
| Structure | warning / info | cycles, unset required parameters, unconnected bricks, estimators without features and targets |

The structural and leakage rules also run in the web viewer (`docs/viewer.js`), and both implementations are covered by tests.

### LLM review

Open **Insights > LLM settings** and point Loom at any OpenAI-compatible `/chat/completions` endpoint.

```bash
# local and private, with Ollama
ollama pull llama3.1
ollama serve        # Loom's default: http://localhost:11434/v1, model llama3.1
```

LM Studio, vLLM, and hosted APIs work the same way; set the key in the dialog or in `LOOM_LLM_API_KEY`. The model receives **only metadata**: brick names, parameters, output shapes, timings, value statistics (mean, std, range, zero fraction), training curves and the offline findings. It never receives your rows or your custom code, only the names and signatures of custom bricks.

## Files

| Path | What |
|---|---|
| `src/core` | Graph model, analyzer, venv and pip, introspection, runner session, LLM client (no widgets) |
| `src/ui` | Canvas, panels, timeline, code editor, main window, theme |
| `resources/python` | `runner.py`, `introspect.py`, `introspect_code.py`, `inspect_model.py`, embedded in the binary |
| `tests`, `tests/python` | C++ tests (QtTest) and Python tests (unittest) |
| `docs` | GitHub Pages site and web viewer; [architecture](docs/ARCHITECTURE.md), [graph format](docs/GRAPH_FORMAT.md) |
| `examples` | Five pipelines with recorded runs, and `tiny_cnn.onnx` |
| `packaging` | Desktop entry, AppStream, `.ico`, `.icns`, Inno Setup script |

Environment variables: `LOOM_ENV_DIR` (virtual environment to use), `LOOM_LLM_API_KEY`, `LOOM_CACHE_MB` (result cache budget, default 1024).

## Limits you should know about

Loom is version 0.4.

- **PyTorch support is verified by CI, not by the author's machine.** The model builder and trainer are exercised by `tests/python/test_torch.py` on GitHub's CPU runners. **Keras / TensorFlow training has no automated test yet.** The sklearn (`partial_fit`), custom-code, runner and ONNX paths run in the regular test suite.
- Only **ONNX** files can be opened as models. There is no `.pt`, `.h5` or `.safetensors` import.
- ONNX traces use **random inputs**: the statistics describe the model's behaviour on random data, not on yours. Per-operator times come from ONNX Runtime's profiler with optimisations off.
- Model building and training bricks are not part of *Export Python script* yet.
- Dispatch rules are heuristics based on method names. Libraries with unusual APIs may need a small helper function brick.
- Scanning imports modules, and a few submodules with optional dependencies are skipped (the log reports how many).
- Leakage rules cover the classic mistakes; they cannot prove a pipeline is clean.
- The Windows and macOS packages are unsigned.

See [SECURITY.md](SECURITY.md) for what running and scanning code means. In particular: custom code runs when you press Run, and ONNX files are parsed by `onnx` and executed by ONNX Runtime, so open models only from sources you trust.

## Roadmap

`.pt` and `.safetensors` import, exporting model building and training to Python, subgraph bricks (a saved pipeline as one brick), GPU and memory profiling, DataLoader and augmentation bricks, signed installers.

## Contributing

Issues and pull requests are welcome; start with [CONTRIBUTING.md](CONTRIBUTING.md). Release history is in [CHANGELOG.md](CHANGELOG.md).

## Licence

MIT. Copyright (c) 2026 Ehsan Asgharzadeh. See [LICENSE](LICENSE).
