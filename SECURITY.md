# Security policy

## Supported versions
Only the latest release receives security fixes.

## Reporting a vulnerability
Please do **not** open a public issue. Use GitHub's private reporting: **Security > Report a vulnerability** on <https://github.com/eulercodes/loom>. You will get a first answer within a few days.

## Things worth knowing when you use Loom
Loom is a tool that runs Python code on your machine, so treat it like an IDE:

- **Scanning imports packages.** Introspection imports a package and its public submodules inside the virtual environment you chose. Importing runs top-level code of that package. Only scan packages you would be willing to `import`.
- **Running a pipeline executes bricks.** Opening a pipeline file does not run anything; pressing Run does. Pipelines can carry parameters that are evaluated as Python literals (`ast.literal_eval`) and passed to arbitrary callables from installed packages. Only run pipelines you trust.
- **Custom code and models.** Loom parses the code in the Code panel with `ast` and never executes it to build bricks, but it runs when you press Run, with the permissions of your user. ONNX files are parsed by `onnx` and run by ONNX Runtime; treat model files like any other downloaded code or data and open only trusted ones.
- **Temporary files** are created in a per-process directory with owner-only permissions and an unpredictable name, never at a predictable path in the shared temp directory.
- **The worker keeps state.** Loom runs pipelines in one long-lived Python process that holds imported packages and cached results (data frames, models) in memory until you close Loom, press *Restart Python* or *Clear result cache*. It exits when Loom does, including if Loom crashes.
- **Environments are isolated, not sandboxed.** A venv keeps packages apart; it does not restrict file or network access.
- **The LLM sees metadata only.** Brick names, parameters, shapes, timings and the offline findings are sent to the endpoint you configure. Row-level data is never sent. Parameters can still contain strings you typed, so review them before using a hosted API.
- **API keys** entered in the settings dialog are stored in plain text in your user settings. Prefer the `LOOM_LLM_API_KEY` environment variable on shared machines.
