# Publishing checklist

One-time setup for `github.com/eulercodes/loom`:

1. **Create the repo** `eulercodes/loom` (empty, no README) and push:
   ```bash
   git init -b main && git add . && git commit -m "Loom 0.1.0"
   git remote add origin git@github.com:eulercodes/loom.git && git push -u origin main
   ```
2. **Pages**: Settings > Pages > Source: **GitHub Actions**. The `Pages` workflow deploys `docs/` plus `examples/` to <https://eulercodes.github.io/loom/>.
3. **Social preview**: Settings > General > Social preview > upload `docs/assets/social-preview.png` (1280 x 640).
4. **About box**: description "Weave machine learning pipelines from any Python package", website `https://eulercodes.github.io/loom/`, topics `qt6 cpp machine-learning mlops visual-programming data-leakage python pipeline`.
5. **Actions permissions**: Settings > Actions > General > Workflow permissions: read and write (the release job needs `contents: write`).
6. **Release**: make sure `project(Loom VERSION x.y.z)` in `CMakeLists.txt` and the `CHANGELOG.md` section match, then
   ```bash
   git tag v0.1.0 && git push origin v0.1.0
   ```
   The `Release` workflow builds AppImage, Windows installer and zip, macOS universal dmg, and attaches them with `SHA256SUMS.txt`.
