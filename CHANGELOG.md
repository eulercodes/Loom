# Changelog

All notable changes to Loom are documented here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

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

[Unreleased]: https://github.com/eulercodes/loom/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/eulercodes/loom/releases/tag/v0.1.0
