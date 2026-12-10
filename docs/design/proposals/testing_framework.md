# Testing Framework

Proposal, not implemented. Initial audit on 2026-11-29; refreshed on 2026-11-30
with hybrid per-plugin ownership and a [detailed split map](testing_split_map.md).
The maps await approval before any test or build definition moves. The refreshed
baseline is commit `a40b2a88e3acebb691cc812890c523187b132a50`, with a clean worktree
at the beginning of the follow-up audit.

Refresh 2026-12-10: the root CMake helper and smoke timeout have landed,
and new tests and plugins have been added. The original mapping is retained as
an auditable snapshot; its [current additions and reconciliation](testing_split_map.md#2026-12-10-additions)
are required reading before any move. The worktree contained unrelated in-flight
changes when this refresh began, including `tests/test_filters.cpp`; counts
below describe that worktree, not a clean commit.

## Recommendation

Keep Qt Test, CTest, pytest, and the application's GPU probes. Organize tests by
the contracts they protect and select execution by requirements and cost. A new
framework would not solve the present problems: mixed responsibilities in two
large suites, coarse process isolation, uneven reporting, and incomplete coverage
of the boundaries between document, views, and Python.

Read with [Architecture](../architecture.md), [Data Model](../data_model.md),
[Rendering](../rendering.md#verifying-the-render-path), and
[Test Data](../test_data.md). Keep the descriptor/smoke/behaviour rules and existing
data locations. Use **hybrid ownership**: plugin-specific numerical behavior and
I/O regressions belong in `tests/plugins/<plugin>/`, while descriptor rules,
registry-wide sweeps and document execution contracts remain shared. A plugin
spanning several user-facing categories is still a valid maintenance boundary;
categories do not determine source ownership.

Keep workflows that assert a relationship between several plugins in
`tests/integration/`, and document/undo/persistence contracts in `tests/core/`.
A plugin used only to prepare a fixture or provide a measurement oracle does
not automatically own the test. Resolve actual filter IDs through the manifests
before assigning ownership. The detailed map records the boundary decisions.

Prefer the central `tests/plugins/` tree over `<plugin>/tests/` for now: discovery,
shared support and build orchestration stay together. Directories do not dictate
executable boundaries. Document constructs the static plugin registry, so merely
moving a source into a plugin folder does not make it independently linkable.

## Current inventory (2026-12-10)

- Root CMake defines `meshlab2_add_test()` and 26 C++ suites. This Release
  build registers 28 CTest entries, including two script-mode cases; no labels
  are set. The smoke entry has a 2,400 s CTest timeout and a
  `QTEST_FUNCTION_TIMEOUT=1800000` environment value. These are configuration
  facts, not newly measured execution times.
- `test_filters.cpp` has 22,898 lines and 317 out-of-class definitions;
  `test_document.cpp` has 7,229 lines and 140. Together, 457 = 419 previously
  mapped + 38 additions. Current line numbers and new ownership proposals are
  in the split map. The original helper map needs a fresh audit before moving.
- The 26 C++ suites include the new `test_renderoverlaypanel.cpp`,
  `test_updatecheck.cpp`, and `test_environmentmap.cpp`. Five pytest modules
  and 13 GPU probes now exist. No fixtures or files have moved under this plan.

## Historical inventory (2026-11-30)

The counts, line numbers and CMake observations in this section and the initial
file map below are the original snapshot, superseded by the refresh above.

- Root `CMakeLists.txt:647–1100` contains the test setup; there is no
  `tests/CMakeLists.txt`. Tests and Qt Test discovery are not gated by
  `BUILD_TESTING`.
- There are 23 `tests/test_*.cpp` suites. The configured `build-release`
  registers 25 CTest entries: those 23 executables and two script-mode runs.
  `ctest --show-only=json-v1` reports no labels, explicit test timeouts, or
  processor requirements. This is registration inspection, not a test run.
- `test_filters.cpp` now has 20,688 lines and 290 out-of-class test-method
  definitions; `test_document.cpp` has 6,403 lines and 129. These are source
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
  The follow-up rebuilt `build-release` and measured the complete SingleMesh
  smoke executable; see the timing section below. No coverage percentage is claimed.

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

## Historical organization map: intact suites and deferred splits

This is the 2026-11-30 file map; the current reconciliation and three new suites
are in [the additions](testing_split_map.md#2026-12-10-additions).
Each name below is relative to `tests/` unless stated otherwise. For intact
suites, filenames and CTest names stay the same. Group membership comes from the linked
sources and assertions, not from the filename alone. Directory membership says
what a test protects; labels separately say how it runs.

| Current | Target | Measured evidence | Verdict / count |
|---|---|---|---|
| Root CMake test block | `tests/CMakeLists.txt` | Root lines 647–1100 register all suites and script cases | Move one block; retain root test enablement |
| `test_preferences.cpp` | `core/` | Preference schema/storage assertions | Move 1 intact suite |
| `test_filter_descriptors.cpp`, `test_filter_smoke.cpp`, `test_filter_creation.cpp` | `filters/` | Descriptor validation and two registry-driven runtime sweeps | Move 3 intact suites; retain tiers |
| `test_filters.cpp`, `test_document.cpp` | Per-method destinations in [the detailed map](testing_split_map.md) | 419 definitions: 275 plugin-owned, 20 shared filter, 27 integration, 92 core, 2 UI, 2 repository, 1 benchmark | Defer these 2 source files until split-map approval; no intermediate relocation |
| `test_mathmarkdown.cpp`, `test_parameterform.cpp`, `test_layerwidget.cpp`, `test_toolstrip.cpp`, `test_undographlayout.cpp`, `test_viewsplitterlayout.cpp`, `test_viewgridlayout.cpp` | `ui/` | Help/form/widgets and layout; the two view-layout tests cover splitter/tile layout rather than pixels | Move 7 suites |
| `test_colormap.cpp`, `test_clipplane.cpp`, `test_linegeometry.cpp`, `test_rendersettingsjson.cpp`, `test_shader_interfaces.cpp`, `test_viewaxisgizmo.cpp`, `test_viewfrustumgizmo.cpp`, `test_viewgrid.cpp`, `test_viewtrackball.cpp` | `render/` | Rendering arithmetic, state, baked shader interfaces, and gizmo interaction; no rendered-pixel checks | Move 9 suites; classify headless/widget requirements individually |
| `test_third_party.cpp` | `repository/` | Reads dependency declarations against About-library metadata | Move 1 suite |
| `isolatedsettings.cpp`, `testdatasets.h` | `support/` | Shared settings isolation and optional dataset lookup | Move 2 support files |
| `test_script_mode.py` | `app/` | Invoked twice through the real executable, for success/failure | Move 1 script, retain 2 registrations |
| `python/tests/` | Unchanged | Four pytest modules and one wheel-specific smoke script | Keep 5 files |
| `render_probes/*/generate_api.py` | Unchanged | 12 scripts use the application's existing hook | Keep 12 files |
| `data/`, `sample_mesh/`, `datasets/`, `local/` | Unchanged | Documented size/provenance policy and existing consumers | Keep all 4 locations |

Totals: **23 C++ suites = 21 intact + 2 to split**, with the intact suites
accounted for as **1 + 3 + 7 + 9 + 1**; **2 support files**;
**18 Python entry files = 1 app + 5 wheel/API + 12 GPU**. Moving only the intact
suites/support/app script changes paths for **24 files = 21 + 2 + 1**, plus one
CMake block, and preserves the then-current 25 CTest registrations. The subsequent
split changes source composition; executable grouping is a separate decision.
No fixtures are moved.

The implementation must update references in CMake, AGENTS.md, design docs and
scripts. Moving CMake must preserve absolute fixture paths, the root `.qsb`
location, report destinations, and settings isolation. Reuse the existing `meshlab2_add_test` helper and keep explicit libraries and
dependencies per suite; do not make every test link MeshLab2Plugins.

## Detailed split by ownership

The [historical detailed mapping](testing_split_map.md) assigns every method in
the two large suites at its baseline, with source links, target paths, evidence
and a disposition. Its historical totals
are **417 ordinary test methods + 1 benchmark + 1 data factory = 419 definitions**,
plus **2 inline lifecycle hooks**. It also maps **79 free helper functions**:
78 retained and one unused helper proposed for removal after approval.

- Document: layers/signals, undo/revisions/memory, mesh I/O, project/raster
  persistence, camera/lens arithmetic, helper-process lifecycle.
- Filters: numerical behavior belongs to its manifest-owning plugin, with
  descriptor conformance and shared execution contracts kept central. Keep
  distinct algorithms and their own numerical contracts even when they solve
  similar problems. Chains and comparisons that genuinely span plugins stay
  in integration; setup alone does not turn a plugin regression into one.
- I/O: format-specific round trips and reader/writer regressions belong to the
  I/O plugin. Dispatch, project persistence, stored state and general load/save
  policy belong to Document; comparisons across formats stay in integration.
- Put load/performance measurements in an opt-in benchmark lane, recording
  compiler, build type, threads, input size, and machine. Do not infer
  performance from a tiny fixture or enforce machine-specific timing thresholds
  as ordinary correctness assertions.

These are proposed destinations, not an approved migration. The historical map has 61
destination source paths, including the existing descriptor suite; it does not
propose 61 new executables. Keep the existing aggregate linkage where needed,
then measure before choosing per-plugin processes. Preserve assertions and
compare function/data-row inventories before and after. Consolidate helpers
only where they are actually shared; do not build a general mesh-fixture framework.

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

## Choosing tests during development

Choose checks by **changed behavior and dependencies**, not by a fixed rule
that every edit runs every test. Record the change scope, selected checks,
configuration, skips, and what was not run. When a change crosses boundaries,
run the union of the relevant rows. A local targeted pass is evidence for its
scope; the full matrix on a known revision remains a separate integration gate.

| Change | Development checks | Widen when |
|---|---|---|
| Isolated filter plugin implementation | Its affected behavioral tests, a targeted smoke ladder and degenerate row for each changed SingleMesh filter; descriptor suite if manifests/registration change. Test default and relevant non-default parameters, error/cancel and undo for changes that affect them. | Shared helpers, Document contracts, output domains, registration, libraries or other plugins change; use the corresponding rows below. |
| New filter plugin | Descriptor suite; changed filters' smoke rows (or creation suite for None → NewMeshes); plugin behavior tests and build/registration checks. For other input domains run representative behavior/refusal tests; the SingleMesh sweep does not cover them. | Dependencies or configuration change: test enabled and disabled builds and third-party metadata as appropriate. |
| I/O plugin | Plugin's format regressions and affected load/save/project integration; include independent inputs and round trips for changed capabilities. | Shared dispatch, masks, origin, material or project behavior changes: run affected Document and cross-format tests. |
| Document, filter dispatch, undo, shared mesh or plugin interface | Affected core and integration contracts, relevant plugin tests; for broadly used filter execution or snapshot changes run descriptor, creation and full smoke sweeps plus behavior suites. | GPU invalidation, Python, persistence or UI signals are affected: add those checks. |
| Widget or per-view interaction | Affected offscreen Qt widget/layout tests and document/view integration tests. | A shader, GPU resource or screen-only behavior changes: add relevant real-GPU probes or documented manual interaction. |
| Render state, shader, QRhi cache or backend | CPU render-state/interface tests and relevant GPU probes on affected backends; record device/API. | Cross-view resource lifetime or platform-specific paths change: exercise multiple views and relevant platforms. |
| Python binding or facade | Relevant pytest cases and script-mode checks; compare owned vs borrowed document behavior where applicable. | Packaging, plugin inventory or helpers change: test the repaired wheel and packaged helpers on affected platforms. |
| Test harness, fixtures, registration, CMake, dependencies, vcglib shared primitive | The affected tests and configuration(s), plus all consumers of the changed contract or fixture. Registration/build changes require registry/descriptor/third-party checks and enabled/disabled configuration coverage as applicable. | Consumer set cannot be bounded confidently: run the full appropriate suite. |
| Documentation only | Check links, examples and generated artifacts that depend on the edited material. For the normative vocabulary, run descriptor checks because they parse it at runtime. | Executable examples, generated documentation, or runtime-read files changed: run their consumers. |

**Commands available today.** CTest selects whole registered executables; it
cannot select individual Qt Test functions with `ctest -R`. In the configured
build, use the test executable directly for a function or data row, for example:

```bash
QT_QPA_PLATFORM=offscreen build-release/MeshLab2FilterDescriptorTests
QT_QPA_PLATFORM=offscreen build-release/MeshLab2FilterTests functionName
QT_QPA_PLATFORM=offscreen build-release/MeshLab2FilterSmokeTests 'runsOrRefuses:filter_id' 'survivesDegenerateInput:filter_id'
QT_QPA_PLATFORM=offscreen ctest --test-dir build-release --output-on-failure --no-tests=error -R '^MeshLab2ParameterFormTests$'
```

Replace `filter_id` and `functionName` with actual tags/functions from the built
binary (`-datatags` / `-functions`); check both smoke data functions list the
row first. Use the executable path/layout of the selected build on each platform.
For targeted smoke, retain the CTest environment by setting
`QTEST_FUNCTION_TIMEOUT=1800000` when needed. A row failing or skipped is not a
pass; selecting an absent plugin/filter is not evidence that it works. Keep
Qt Test settings isolation and scratch-directory behavior. For creation rows,
inspect `-datatags` and invoke `runWithDefaults:filter_id`; direct execution uses
the current working directory for its report, so run from a scratch/build
location rather than overwriting the tracked report.

**Proposed selection after the split.** Add orthogonal CTest labels for component
(e.g. `plugin.filter_meshing`), contract (`descriptor`, `smoke`, `behavior`),
and requirements (`gpu`, `dataset`, `wheel`, `slow`). A plugin selection must
include its behavior and applicable shared contract rows, not just its folder.
Discover filter IDs from the built registry and verify membership against
manifests; fail an empty selection. Avoid a manually maintained second filter
inventory. Select rows at runtime or create CTest entries per row only if startup,
link cost, parallel resource use and platform limits justify it. Never select
both aggregate and constituent rows in the same lane. CTest labels select CTest
entries, so grouping several plugins into one executable by itself cannot give
per-plugin selection; register filtered invocations or use Qt Test selectors.

**Integration cadence.** Before handover, run the tests justified by the change;
run the full headless CTest suite for broad/uncertain shared changes and at a
chosen integration point or CI gate, rather than after every isolated edit.
Full-data, repaired-wheel and real-GPU runs are separate lanes because their
requirements differ. A green run with optional skips is not proof of those
lanes. CI must report which revision, enabled plugins, datasets and backends ran.
The existing Linux packaging workflow runs CTest, while the separate macOS
workflow is manual; do not assume macOS/Windows or GPU coverage from Linux green.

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

## Smoke timing on 2026-11-30

The complete `MeshLab2FilterSmokeTests` entry was measured after a successful
`cmake --build build-release -j 4`. This includes both `runsOrRefuses` (the
fixture ladder) and `survivesDegenerateInput` (the triangle sweep), not the
separate creation suite or the whole CTest suite. The command was:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build-release -V \
  -R '^MeshLab2FilterSmokeTests$' --no-tests=error
```

Measurement environment: macOS 27.2.1, arm64; `CMAKE_BUILD_TYPE=Release`,
`CMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG`, Apple Clang, Ninja, Qt/Qt Test 6.12.0.
The build completed before timing; no other test/build was launched by this
review during the measured runs. Algorithm thread settings were left at their
defaults. This is a local wall-clock observation, not a CI runtime guarantee.
The successful build emitted compiler warnings and dependency deployment-target
linker warnings; these were not investigated as part of the documentation review.

Three consecutive runs, measured with a monotonic clock around CTest:

| Run | Wall time, including process startup | Qt Test reported duration | Result |
|---|---:|---:|---|
| 1 | 158.377 s | 156.465 s | 751 passed, 0 failed, 1 skipped |
| 2 | 155.776 s | 155.613 s | 751 passed, 0 failed, 1 skipped |
| 3 | 155.450 s | 155.279 s | 751 passed, 0 failed, 1 skipped |

**Median: 155.776 s (about 2 min 36 s); mean: 156.534 s.** The observed range
was 155.450–158.377 s. Every run reported the same ladder outcome: **347 filters
ran and 28 refused on every fixture**, out of 375 SingleMesh filters. Those
accepted refusals are passing contract checks, not skipped tests. The one skip
is `survivesDegenerateInput(remesh_to_quads_quadwild_bimdf)`, whose existing
exception explains the excessive remesh size on a single triangle. Qt Test's
751 pass count includes lifecycle checks as well as the data rows.

The smoke suite therefore fits a roughly three-minute local check on this build,
but it should not be classified as a millisecond descriptor check. This timing
does not establish the startup cost of running each row in its own process;
that remains a separate measurement before choosing a process-per-filter layout.

## Audit limits

The original 2026-11-29 audit was source/build-registration inspection only.
The 2026-11-30 follow-up rebuilt the release tree and ran the smoke suite for
timing. It did not run the full CTest suite, Python tests, GPU probes, native UI
interactions, or algorithm benchmarks. No application/test implementation,
CMake file or fixture was changed. The maps need approval before implementation.
Built-binary `-functions` discovery matched all 289 executable FilterTests
functions and 129 DocumentTests functions against the map. CTest still registers
25 entries at that time, and the final `cmake --build build-release -j 4` succeeded.

On 2026-12-10 the existing Release binary's descriptor suite reported 472 passed,
and the two targeted `measure_mesh_summary` smoke rows passed (4 Qt Test passes
including setup/cleanup, 0 failures, 0 skips). These binaries were not rebuilt
for this refresh, so these checks validate the selection mechanism, not the
current uncommitted source. Full tests and performance timings were not rerun.
The final release rebuild could not be started: the required `pgrep -fl ninja`
check returned `sysmond service not found` / `Cannot get process list`, so there
was no evidence that the shared build tree was idle.
