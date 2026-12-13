# Contributing to Loom

Thanks for helping. Bug reports, example pipelines, docs and code are all welcome.

## Set up
You need a C++17 compiler, CMake 3.21+, Ninja and Qt 6.2+ (Widgets, Network, Test), plus Python 3.9+ for running pipelines.

```bash
git clone https://github.com/eulercodes/loom.git && cd loom
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
./build/loom
```

Ubuntu: `sudo apt install qt6-base-dev libgl1-mesa-dev cmake ninja-build`. macOS: `brew install qt cmake ninja`. Windows: the Qt online installer (MSVC kit) and the "x64 Native Tools" prompt.

## Try your change quickly
```bash
python -m venv .venv && .venv/bin/pip install scikit-learn
.venv/bin/python resources/python/introspect.py sklearn --out /tmp/sk.json
.venv/bin/python resources/python/runner.py examples/clean_pipeline.loom.json
node docs/viewer.test.js
.venv/bin/pip install numpy onnx onnxruntime && .venv/bin/python -m unittest discover -s tests/python -v
```
Torch tests (`tests/python/test_torch.py`) skip themselves unless torch is installed; CI runs them on the CPU wheel.
`loom --screenshot out.png --size 1900x1000 pipeline.json` runs a pipeline headless (`QT_QPA_PLATFORM=offscreen`) and saves a PNG, handy for docs.

## Layout
- `src/core`: no widgets. Graph model, analyzer, venv/pip, introspection, runner, LLM client. Keep it testable.
- `src/ui`: canvas, panels, main window.
- `resources/python`: `introspect.py` and `runner.py`, embedded in the binary.
- `docs`: GitHub Pages site and the web viewer. `examples`: sample pipelines.

## Guidelines
- Add a test in `tests/test_core.cpp` for logic in `src/core`, and in `tests/test_gui.cpp` for anything that touches `MainWindow` (it runs a real window offscreen). If you change an analyzer rule, mirror it in `docs/viewer.js` and its test.
- Keep the dispatch rules in `runner.py` and `Graph::toPython()` in sync, and update the README table.
- Run `clang-format` on C++ you touch. Keep PRs focused; describe what you ran.
- Regenerate icons and banners with `python scripts/make_brand.py` (source: `branding/logo.jpeg`); regenerate examples with `scripts/make_examples.py`.

By contributing you agree your work is released under the MIT licence. Please follow the [Code of Conduct](CODE_OF_CONDUCT.md).
