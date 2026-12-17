# Repository Layout

**Status:** Proposed on 2026-12-17, awaiting approval.

At `fab72891` on `devel`, Git tracks 22 top-level directories, including the
`vcglib` gitlink. Seventeen are visible in a normal directory listing. This
checkout has 36 directories at that level, including 14 that belong to the
local checkout. Counts below come from the committed tree. A submodule counts
as one entry in the parent repository.

Group the shipped application assets under `resources/`, then group the
release packaging helpers and their input files under `tools/packaging/`.
These two moves reduce the root to 18 tracked directories, 13 visible.

## Tracked directory mapping

| Current | Target | Evidence in the audited tree | Verdict |
| --- | --- | --- | --- |
| `.claude/` | `.claude/` | 1 file, project settings for Claude Code. | Keep at the tool's configuration path. |
| `.codex/` | `.codex/` | 1 environment file with actions pointing to the local MeshLab builds. | Keep at the tool's configuration path. |
| `.github/` | `.github/` | 8 workflows and 4 action files for tests, docs and releases. | Keep at GitHub's discovery path. |
| `.idea/` | Local IDE configuration, if still needed | 1 tracked `.gitignore` for JetBrains-generated files. | Candidate for separate retirement after confirming IDE use. |
| `.opencode/` | `.opencode/` | 1 rules file. It names the `vcpkg-debug` preset, which is absent from `CMakePresets.json`. | Check whether OpenCode is in use, then refresh or retire the rules. |
| `ci/` | `ci/` | 6 files, comprising 3 vcpkg triplets and the 3-file rapidobj overlay. Five workflow files and `CMakePresets.json` refer to these paths. | Keep the dependency configuration together. |
| `cmake/` | `cmake/` | 3 files. Root CMake calls the Embree and macOS icon helpers. `early_python.cmake` is a compatibility no-op with no references in the tracked tree or the three local CMake caches checked. | Keep the active modules. Review the shim separately if older build trees are still supported. |
| `colormaps/` | `resources/colormaps/` | All 6 JSON files are registered as Qt resources by root CMake. | Move with the application assets. |
| `docs/` | `docs/` | 94 files, including the design notes and the Sphinx inputs built by `.github/workflows/docs.yml`. | Keep a single documentation entry point. |
| `environments/` | `resources/environments/` | Root CMake gathers 5 HDR maps and their JSON catalog. Packaging and environment-map tests rely on the shipped layout. | Move the source files and preserve the installed directory. |
| `external/` | `external/` | 9 dependency gitlinks in `.gitmodules` and 1 README. Root CMake uses JKQtPlotter and plugin builds use other entries. | Keep the dependency registry at its current paths. |
| `img/` | `resources/img/` | 82 files. Root CMake, the Windows icon template and AppImage packaging name 49 of them. The directory also contains 12 SVGs and 5 `_legacy.png` icons. | Move the whole directory and preserve Qt resource URLs and artwork. |
| `plugins/` | `plugins/` | 799 files. Root CMake adds this directory, which holds the static plugin builds, registry and vendored algorithm sources. | Keep the plugin entry point. |
| `python/` | `python/` | 22 files. `pyproject.toml` packages `python/pymeshlab2`. The directory also holds Python tests, examples and a benchmark. | Keep the wheel sources together. |
| `resources/` | `resources/` | 7 files. CMake uses the preference defaults, quick help and platform templates. The DMG script consumes the 3-file `resources/macos/` directory. | Use as the application asset root. Move the DMG inputs with their script. |
| `scripts/` | `tools/packaging/` | 3 files. The Linux and macOS workflows invoke the AppImage and DMG scripts. The wheel workflow tracks `repair_macos_wheel.py`, which `pyproject.toml` invokes. | Move the packaging helpers together. |
| `server/` | `server/` | 7 files under `update/`. `docs/design/release_process.md` documents the manual deployment and census commands. | Keep the independently deployed service discoverable. |
| `shaders/` | `shaders/` initially, optional `src/render/shaders/` later | 46 source and include files. Root CMake bakes the stages and point-quad variants, and the renderer loads `:/shaders/*.qsb`. | Treat as a separate move if another root directory is worth the renderer verification. |
| `src/` | `src/` | 182 files across app, core, rendering, UI, plugin infrastructure and native Python bindings. Root CMake builds from these paths. | Keep the main source entry point. |
| `tests/` | `tests/` | 79 files, including CTest sources, fixtures and render probes. Root CMake registers the native suites. | Keep tests and their inputs together. |
| `tools/` | `tools/` | 9 files, including the documented demo runner, macOS memory probe and standalone SSIM prototype cited by the image-comparison proposal. | Keep the developer tools and add `packaging/`. |
| `vcglib/` | `vcglib/` | 1 gitlink declared in `.gitmodules`. Root CMake uses its headers, Eigen tree and outline rasterizer source. | Keep this shared upstream at the established path. |

Of the 22 tracked directories, 4 consolidate in the recommended moves,
15 stay at their current root path, 1 has a deferred shader move, and
2 are subject to an editor-use decision. Moving the shaders too would bring
the count to 17 tracked directories, 12 visible. The 3 DMG input files move
from `resources/macos/` to `tools/packaging/macos/` in the packaging step.

## Local directories

| Current | Target | Evidence in this checkout | Verdict |
| --- | --- | --- | --- |
| `.git/` | `.git/` | Git metadata for this checkout. | Keep. |
| `.reference/` | `.reference/` | Git-ignored reference sources and datasets, documented in `AGENTS.md`. | Keep as local reference data. |
| `.venv/`, `.vscode/`, `.qtcreator/` | Current local paths | Local Python environment and editor settings. | Keep local. |
| `build-release/`, `build-claude/`, `build-wheel/` | Current build paths | Three CMake caches, all Release. The wheel build enables `MESHLAB2_PYTHON_WHEEL`. | Keep the build paths for this proposal. |
| `vcpkg/` | Current path, or a shared clone on a future reconfigure | A separate clone, referenced by all three local CMake caches as the toolchain. The preset accepts `VCPKG_ROOT`. | Keep the active clone. Point new configurations at a shared clone if one is useful. |
| `vcpkg_installed/` | Review locally | Has a triplet install and vcpkg metadata. All three inspected caches point inside their own build directories. | Candidate for local cleanup after checking for other consumers. |
| `.pytest_cache/`, `.codex-ppt-build/`, `output/` | Current ignored paths | Local cache and output directories. | Review separately if the goal is a tidier local checkout. |
| `state/` | None needed for Git | Empty on inspection, zero tracked files. | Candidate for local cleanup. |

The local table covers all 14 additional directories, including Git metadata.

## Implementation and verification

1. Move the three asset directories. Adjust root CMake, the Windows icon
   template, AppImage icon copy and source-tree fixture paths. Preserve
   `:/img/…` and `:/colormaps/…` using Qt resource prefixes and base paths
   or aliases. Preserve `Contents/Resources/environments/` on macOS and the
   `environments/` directory beside the executable on Windows and Linux.
   Reconfigure and build, run the colormap and environment-map tests, and
   check the toolbar and application icons in the built app.
2. Move the three packaging helpers and the macOS DMG input directory.
   Update the CI invocations, the wheel workflow's path filter, the
   cibuildwheel repair command and the release instructions. Run the DMG,
   AppImage and wheel jobs and check their packaged icons and assets.
3. If the shader move is approved, move the stages and their GLSL includes
   together. Verify the baked resource paths for the normal and point-quad
   variants, run the shader interface tests and exercise the point-quad render
   probe on a GPU-backed build.
