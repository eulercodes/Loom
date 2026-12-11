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

**Loom** is a desktop app for building machine learning pipelines out of bricks. It creates a Python virtual environment, installs the packages you ask for, reads every public class and function in them, and gives you a searchable library of bricks to snap together on a canvas. Run the pipeline and watch the data move along the connections, with the shape and time of every step. An LLM you choose reviews the result for **data leakage** and **bottlenecks**.

<p align="center">
  <img src="docs/assets/screenshot-leaky.png" alt="Loom running a pipeline that scales the data before splitting it; the Insights panel flags the leak" width="100%">
</p>

> The screenshot is a real run of `examples/leaky_pipeline.loom.json`. The scaler sees every row before the split, and Loom says so.

## Why

Notebooks hide the shape of a model. A diagram shows it but does not run. Loom is both: the diagram is the program, so what you see is what executes, and its structure is something a tool can reason about. That is what makes the leakage checks possible.

## Features

- **Any package becomes bricks.** Scan `scikit-learn`, `torch`, `xgboost` or your own library. Loom indexes signatures, defaults, docs and capabilities (`fit`, `transform`, `predict`, `forward`) and sorts bricks into categories such as Models, Preprocessing, Metrics, Datasets and Layers.
- **Environments handled for you.** Create a venv, `pip install`, list installed packages, all from the app. Nothing touches your system Python.
- **A canvas like a lego set.** Drag from the library, wire output ports to input ports, edit parameters in the inspector. Connections can carry the whole output, one item of a tuple (`train_test_split` returns four), or a fitted object.
- **Live, animated data flow.** Particles travel along each connection as bricks run. Every brick shows output shape and time, a heat bar shows its share, and slow-motion replay lets you follow the order of execution.
- **Leakage and bottleneck checks.** Fast offline rules run on every pipeline; an LLM adds a deeper review with concrete suggestions.
- **Export and share.** Export a readable Python script. Save pipelines as small JSON files that include the last run, then replay them in the [web viewer](https://eulercodes.github.io/loom/#viewer).
- **Native builds.** Qt 6 and C++17 on Linux, Windows and macOS, with proper icons for each.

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
2. Type `scikit-learn` and press **Install and scan**. Loom installs it and fills the **Bricks** tab with about 900 bricks.
3. Choose **File > Examples > Leaky pipeline** and press **Run**. Watch the flow, then open **Insights** to read the leakage finding.
4. Open the **Clean pipeline** example and compare: the scaler is fitted after the split, and the fitted object is reused on the test data through a `fitted` connection.
5. Build your own: search for `random forest`, drag it in, connect, run.

## How bricks run

Each brick receives the outputs of its upstream bricks, in the order the connections were made (edge labels show `arg 1`, `arg 2`, ...).

| Brick type | What Loom does |
|---|---|
| function | `fn(*inputs, **params)` |
| class with `fit_transform` | `Class(**params).fit_transform(*inputs)`; output is the transformed data, the fitted object stays available through a *fitted* connection |
| class with `fit` | `Class(**params).fit(*inputs[:2])`; output is the fitted model |
| callable class (e.g. `torch.nn.Module`) | `Class(**params)(*inputs)` |
| `Predict` (built in) | `model.predict(X)`, or `model(X)` under `no_grad` for torch |
| `Transform` (built in) | `fitted.transform(X)` |
| `Select` (built in) | `inputs[0][index]` |

Parameters are Python literals (`0.25`, `"gini"`, `[1, 2]`, `None`); anything that does not parse is passed as a string. `File > Export Python script` writes the same logic as plain code.

## Checks

| Check | Severity | Triggers when |
|---|---|---|
| Fit before split | high | a scaler, encoder, imputer or decomposition is upstream of `train_test_split`, a `KFold`, or `cross_val_score` |
| Scoring the training half | warning | a metric reads slot 0 or 2 of `train_test_split` |
| No holdout | warning | a model is fitted and no splitter exists |
| Bottleneck | warning | one brick takes at least 40 % of a run (and 50 ms), or produces more than 256 MB |
| Structure | warning / info | cycles, unset required parameters, unconnected bricks, estimators without features and targets |

The same rules run in the web viewer (`docs/viewer.js`) and are covered by tests on both sides.

### LLM review

Open **Insights > LLM settings** and point Loom at any OpenAI-compatible `/chat/completions` endpoint.

```bash
# local and private, with Ollama
ollama pull llama3.1
ollama serve        # Loom's default: http://localhost:11434/v1, model llama3.1
```

LM Studio, vLLM, and hosted APIs work the same way; set the key in the dialog or in `LOOM_LLM_API_KEY`. The model receives **only metadata**: brick names, parameters, output shapes, timings and the offline findings. It never receives your rows. It is asked to confirm or refute the findings, look for leakage the rules cannot see (target leakage, time ordering, encoding before the split) and propose prioritised changes using bricks from your library.

## Files

| Path | What |
|---|---|
| `src/core` | Graph model, analyzer, venv and pip, introspection, runner session, LLM client (no widgets) |
| `src/ui` | Canvas, panels, main window, theme |
| `resources/python` | `introspect.py` and `runner.py`, embedded in the binary |
| `docs` | GitHub Pages site and web viewer; [architecture](docs/ARCHITECTURE.md), [graph format](docs/GRAPH_FORMAT.md) |
| `examples` | Clean and leaky pipelines with recorded runs |
| `packaging` | Desktop entry, AppStream, `.ico`, `.icns`, Inno Setup script |

## Limits you should know about

Loom is version 0.1.

- Execution is a single forward pass. Neural-network bricks run as callables; there is no training loop brick yet.
- Dispatch rules are heuristics based on method names. Libraries with unusual APIs may need a small helper function brick.
- Scanning imports modules, and a few submodules with optional dependencies are skipped (the log reports how many).
- Leakage rules cover the classic mistakes; they cannot prove a pipeline is clean.
- The Windows and macOS packages are unsigned.

See [SECURITY.md](SECURITY.md) for what running and scanning code means.

## Roadmap

Training-loop and cross-validation bricks, GPU and memory profiling, subgraph bricks (a saved pipeline as one brick), more checks, signed installers.

## Contributing

Issues and pull requests are welcome; start with [CONTRIBUTING.md](CONTRIBUTING.md). Release history is in [CHANGELOG.md](CHANGELOG.md).

## Licence

MIT. Copyright (c) 2026 Ehsan Asgharzadeh. See [LICENSE](LICENSE).
