# Security policy

## Supported versions
Only the latest release receives security fixes.

## Reporting a vulnerability
Please do **not** open a public issue. Use GitHub's private reporting: **Security > Report a vulnerability** on <https://github.com/eulercodes/loom>. You will get a first answer within a few days.

## Things worth knowing when you use Loom
Loom is a tool that runs Python code on your machine, so treat it like an IDE:

- **Scanning imports packages.** Introspection imports a package and its public submodules inside the virtual environment you chose. Importing runs top-level code of that package. Only scan packages you would be willing to `import`.
- **Running a pipeline executes bricks.** Opening a pipeline file does not run anything; pressing Run does. Pipelines can carry parameters that are evaluated as Python literals (`ast.literal_eval`) and passed to arbitrary callables from installed packages. Only run pipelines you trust.
- **Environments are isolated, not sandboxed.** A venv keeps packages apart; it does not restrict file or network access.
- **The LLM sees metadata only.** Brick names, parameters, shapes, timings and the offline findings are sent to the endpoint you configure. Row-level data is never sent. Parameters can still contain strings you typed, so review them before using a hosted API.
- **API keys** entered in the settings dialog are stored in plain text in your user settings. Prefer the `LOOM_LLM_API_KEY` environment variable on shared machines.
