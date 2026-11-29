# Testing Framework

Proposal, not implemented. Source audit on 2026-11-29; the mapping below awaits
approval before any test or build definition moves. Counts describe the working
tree, including existing maintainer edits, rather than only HEAD.

## Recommendation

Keep Qt Test, CTest, pytest, and the application's GPU probes. Organize tests by
the contracts they protect and select execution by requirements and cost. A new
framework would not solve the present problems: mixed responsibilities in two
large suites, coarse process isolation, uneven reporting, and incomplete coverage
of the boundaries between document, views, and Python.

Read with [Architecture](../architecture.md), [Data Model](../data_model.md),
[Rendering](../rendering.md#verifying-the-render-path), and
[Test Data](../test_data.md). Keep the descriptor/smoke/behaviour rules and existing
data locations. Do not reorganize around individual plugin directories: plugins
such as `filter_meshing` span several user-facing categories, and shared document
contracts apply across plugins.

## Measured inventory

- Root `CMakeLists.txt:647–1100` contains the test setup; there is no
  `tests/CMakeLists.txt`. Tests and Qt Test discovery are not gated by
  `BUILD_TESTING`.
- There are 23 `tests/test_*.cpp` suites. The configured `build-release`
  registers 25 CTest entries: those 23 executables and two script-mode runs.
  `ctest --show-only=json-v1` reports no labels, explicit test timeouts, or
  processor requirements. This is registration inspection, not a test run.
- `test_filters.cpp` has 20,586 lines and 288 out-of-class test-method
  definitions; `test_document.cpp` has 6,321 lines and 128. These are source
  counts, not executed test-row counts. The latter mixes camera arithmetic,
  document/undo/memory contracts, format I/O, project persistence, helper
  processes, geometry checks, and a `QBENCHMARK` load measurement.
- `test_filter_smoke.cpp` runs SingleMesh filters through eight fixtures,
  including polylines, plus a separate degenerate-triangle check. It already
  checks substantial undo restoration; this should be preserved, not rebuilt.
  `test_filter_creation.cpp` covers None → NewMeshes. Neither is a universal
  runtime sweep of every input domain.
- `python/tests` contains four pytest modules (17 `test_*` functions) and
  `wheel_smoke.py`. The wheel tests already check manifest/registry parity and
  actually run packaged helper programs. Preserve those checks.
- There are 12 GPU probe scripts under `tests/render_probes`.
- Linux packaging already runs CTest and an extracted-AppImage smoke check.
  The standalone macOS CTest workflow is manual. macOS/Windows app packaging
  build the tests but do not invoke CTest; wheel validation uses cibuildwheel.
  `test_data.md`'s CI account does not mention the Linux CTest step.
- Both existing `build-release` and `build-wheel` caches say `Release`.
  No current timings, coverage percentages, or pass counts were measured.

## Improve reliability before moving files

### Make GPU checks fail the process

For example, `current_layer_outline/generate_api.py` accumulates failed checks
in `ok`, prints `FAILURES ABOVE`, and returns normally. Several other probes use
the same pattern. `src/app/main.cpp` returns success for a normally completed
`--generate-docs` script. Add a final assertion/exception when checks fail and
verify the exit status before treating the probes as automated gates.

Keep their existing pixel/property comparisons. Avoid one universal golden
image across graphics backends. Record backend, Qt version, viewport, device
pixel ratio, and failing images/measurements with each run. Run on actual
GPU/display hosts, including native backend and OpenGL where supported.

CTest can launch the existing application as a subprocess: it does not need to
link RenderWidget. Optional GPU registration is therefore possible without a
renderer-library extraction. Make it opt-in with an explicit GPU requirement;
the headless test environment must not leak into these commands. Screen-only
behaviour and live multi-view interaction still need a separate route.

### Give expensive algorithms a process boundary

Qt Test already has a per-function/data-row watchdog, but aborting a smoke
executable loses the remaining rows. Expose individual smoke rows, initially
for crash-prone or expensive algorithms, as separate CTest processes using the
existing `function:tag` invocation. Derive rows from the built registry/Qt Test
data tags, never a second handwritten filter list. Do not run both the aggregate
and individual rows in the same default lane.

Measure process startup and repeated fixture setup before extending this to
every row. Add explicit CTest timeouts and bounded parallelism; heavy OpenMP
algorithms need processor budgets rather than unrestricted `ctest -j`.
The existing smoke trace should be enabled in CI to identify the attempted
filter and fixture before an abort.

### Make coverage and omissions visible

Publish structured results on successful runs as well as failures. Use Qt Test
JUnit output for individual functions/rows and CTest output for process status;
a green aggregate process does not distinguish passing rows from skipped rows.
Report enabled plugins, registered filters, exercised input domains, expected
refusals, missing datasets, and optional plugins omitted by the build.

Preserve skips for missing optional data. A dedicated full-build job should
separately require its declared plugin inventory and dataset provisioning, so a
broken configuration cannot quietly become a smaller green run. Retain the
wheel's existing all-manifests parity check. Keep generated reports under the
build/artifact directory; the committed creation HTML report should be reviewed
for retirement, not regenerated in source by routine verification.

## Organization map: first, a mechanical move only

Each name below is relative to `tests/` unless stated otherwise. All target
filenames and CTest names stay the same. Group membership comes from the linked
sources and assertions, not from the filename alone. Directory membership says
what a test protects; labels separately say how it runs.

| Current | Target | Measured evidence | Verdict / count |
|---|---|---|---|
| Root CMake test block | `tests/CMakeLists.txt` | Root lines 647–1100 register all suites and script cases | Move one block; retain root test enablement |
| `test_document.cpp`, `test_preferences.cpp` | `core/` | Document/plugin integration and preference schema/storage assertions | Move 2 suites; document splitting deferred |
| `test_filter_descriptors.cpp`, `test_filter_smoke.cpp`, `test_filter_creation.cpp`, `test_filters.cpp` | `filters/` | Descriptor validation, two registry-driven runtime sweeps, behavioural assertions | Move 4 suites; retain tiers |
| `test_mathmarkdown.cpp`, `test_parameterform.cpp`, `test_layerwidget.cpp`, `test_toolstrip.cpp`, `test_undographlayout.cpp`, `test_viewsplitterlayout.cpp`, `test_viewgridlayout.cpp` | `ui/` | Help/form/widgets and layout; the two view-layout tests cover splitter/tile layout rather than pixels | Move 7 suites |
| `test_colormap.cpp`, `test_clipplane.cpp`, `test_linegeometry.cpp`, `test_rendersettingsjson.cpp`, `test_shader_interfaces.cpp`, `test_viewaxisgizmo.cpp`, `test_viewfrustumgizmo.cpp`, `test_viewgrid.cpp`, `test_viewtrackball.cpp` | `render/` | Rendering arithmetic, state, baked shader interfaces, and gizmo interaction; no rendered-pixel checks | Move 9 suites; classify headless/widget requirements individually |
| `test_third_party.cpp` | `repository/` | Reads dependency declarations against About-library metadata | Move 1 suite |
| `isolatedsettings.cpp`, `testdatasets.h` | `support/` | Shared settings isolation and optional dataset lookup | Move 2 support files |
| `test_script_mode.py` | `app/` | Invoked twice through the real executable, for success/failure | Move 1 script, retain 2 registrations |
| `python/tests/` | Unchanged | Four pytest modules and one wheel-specific smoke script | Keep 5 files |
| `render_probes/*/generate_api.py` | Unchanged | 12 scripts use the application's existing hook | Keep 12 files |
| `data/`, `sample_mesh/`, `datasets/`, `local/` | Unchanged | Documented size/provenance policy and existing consumers | Keep all 4 locations |

Totals: **23 C++ suites = 2 + 4 + 7 + 9 + 1**; **2 support files**;
**18 Python entry files = 1 app + 5 wheel/API + 12 GPU**. The initial move changes
paths for **26 files = 23 + 2 + 1**, plus one CMake block, and preserves the current
25 CTest registrations in this configuration. No fixtures are moved.

The implementation must update references in CMake, AGENTS.md, design docs and
scripts. Moving CMake must preserve absolute fixture paths, the root `.qsb`
location, report destinations, and settings isolation. Keep one small helper
for repetitive target/CTest setup, with explicit libraries and dependencies per
suite; do not make every test link MeshLab2Plugins.

## Split by responsibilities only after the mechanical move

The next useful split is within the two large suites, rather than more folders:

- Document: layers/signals, undo/revisions/memory, mesh I/O, project/raster
  persistence, camera/lens arithmetic, helper-process lifecycle.
- Filters: shared execution contracts, then coherent behaviour groups such as
  selection/transforms, reconstruction/remeshing, topology/polylines,
  parametrization/textures, and camera/alignment. Keep distinct algorithms and
  their own numerical contracts, even when they solve similar problems.
- Put load/performance measurements in an opt-in benchmark lane, recording
  compiler, build type, threads, input size, and machine. Do not infer
  performance from a tiny fixture or enforce machine-specific timing thresholds
  as ordinary correctness assertions.

These are candidate boundaries, not an approved method migration. Before that
phase, enumerate every test method and shared fixture into a second mapping
whose totals reconcile with the original suites. Preserve assertions and compare
test/data-row inventories before and after. Consolidate helpers only where they
are actually shared; do not build a general mesh-fixture framework.

## Coverage priorities from the application design

1. **Document transactions.** Expand existing tests around success, refusal,
   exceptions and cancellation; check the promised document state, undo/action
   records, revisions and notifications. A refusal's permitted side effects
   must come from the documented contract, not an assumed universal rollback.
   Extend runtime smoke coverage deliberately to multi-layer/raster/document
   domains using suitable fixtures and attributable refusal reasons.
2. **One document, several views.** Test that edits reach every view, while
   cameras/styles/visibility remain per-view; switching the active view updates
   the document visibility proxy; undo restores the intended view snapshot;
   closing a view does not invalidate another's resources. Existing splitter
   and grid arithmetic tests do not exercise MainWindow's wiring. Shared GPU
   cache reuse, invalidation, and QRhi lifetime need actual rendering coverage.
3. **Persistence.** Group existing format/project round trips visibly. Test
   preserved materials, attributes, units, origins, transforms and raster
   calibration according to each format's capabilities. Use independently
   authored fixtures as well as own-writer round trips, so reader and writer
   cannot agree on the same mistake.
4. **Python as a second application front end.** Add binding-specific contracts
   for array ownership/copy behaviour, object lifetime after layer removal or
   undo, error propagation and argument conversion. Exercise an exported action
   history through `--script` and compare resulting document properties. Avoid
   repeating every geometry algorithm in Python; keep packaged-helper execution.
5. **General geometry.** Keep MeshLab integration regressions here; library-level
   algorithm fixes belong in vcglib under its own rules. Do not turn its samples
   into a second MeshLab testing framework.

## Execution and rollout

Use `include(CTest)`/`BUILD_TESTING` and find Qt Test only when testing is enabled.
Start with labels for contracts/components and runtime requirements; introduce a
`fast` selection only after measuring it. Set the headless environment per
eligible test, not globally. Add presets for ordinary headless checks, full
behaviour/data checks, opt-in GPU checks, and benchmarks once their membership
is concrete. The wheel remains validated against the installed repaired wheel.

Use the already-built artifacts in packaging jobs: extend automatic headless
checks to macOS/Windows incrementally rather than adding another complete
dependency build and cache. Keep the manual dataset job; consider a scheduled
full-data run. Add a bounded ASan/UBSan configuration for supported dependencies,
especially malformed-input/I/O and geometry regressions, after basic reporting
and suite selection work. This is separate from Release performance measurement.

Recommended order: probe exit status and reporting; CTest metadata/settings;
approved mechanical map; measured large-suite split; missing cross-layer
contracts. Extract shared widget/render libraries only if concrete integration
tests justify the production build change. The existing real Document/plugin
integration is valuable and should not be replaced wholesale with mocks.

Qt Test already supports per-row selection, data-tag enumeration, watchdogs and
JUnit output ([Qt Test overview](https://doc.qt.io/qt-6/qtest-overview.html)).
CTest provides label selection, timeouts, processor-aware scheduling and JUnit
process results ([CTest manual](https://cmake.org/cmake/help/latest/manual/ctest.1.html)).

## Audit limits

This proposal is based on source/build-registration inspection. No tests, GPU
probes, native UI interactions, benchmarks, or rebuild were run for this review.
No application/test implementation, CMake file, fixture, or existing maintainer
edit was changed. The mapping needs approval before implementation.
