# Closing Shipped Proposals (2026-12)

An audit of `docs/` against the code on 2026-12-11 found seven proposals whose work had
shipped in whole or in part, while their text still sat in `proposals/` and, in places,
described the plan rather than what was built. The lifecycle in the
[README](../README.md) says that finished work is described in the reference documents and its
proposal moves here, and that partly finished work stays a proposal while its remaining scope
is live. This record holds the mapping table approved on 2026-12-11, the evidence behind each
verdict, and what was done with it.

**The rule applied:** before a proposal moves, every behaviour it alone described goes into a
reference document; every place where the plan and the code differ is said in the proposal
while it can still be edited; what is still wanted moves to a proposal of its own, so that
nothing live is buried in history; and every link to it, code comments included, follows.

## The mapping table

Verdicts: **M** move whole, **S** split (the shipped part here, the rest to a proposal),
**K** keep as a proposal. Evidence is what was run or read on 2026-12-11; the tests ran from a
Release build, offscreen, and all passed.

| # | Was | Now | Evidence | Verdict |
|---|---|---|---|---|
| 1 | `proposals/cgal_point_set_processing.md` | [history](cgal_point_set_processing.md) | all 17 filters, `@pointSpacing` and *Keep scan direction* in the manifests and code; `cgalPointSetProcessingStage1/2/3`, `openGRAlignsRangeMaps`, 34 smoke rows | **M**; its two live leftovers (labels in float scalars, a split-by-scalar filter) go to Integer Labels and to its status |
| 2 | `proposals/scalar_fields.md` | [history](scalar_fields.md) + [Integer Labels](../proposals/integer_labels.md) | stages 1 to 4: all 57 filters writing `VQ`/`FQ`/`EQ` declare `scalarOutputs`, the three *Define Custom … Scalar Attribute* filters gone; 15 tests; no categorical flag anywhere | **S** at §9 |
| 3 | `proposals/usd_support.md` | [history](usd_support.md) + [Scene I/O](../proposals/scene_io.md) | stages 0 to 3 in `io_usd`, `io_gltf` and the scene interface; 10 tests | **S**: provenance and frame of imported layers, glTF scene export, E57 and 3MF as layers, three USD checks |
| 4 | `proposals/texture_resampling.md` | [history](texture_resampling.md) + [Texture Resampling Coverage](../proposals/texture_resampling_coverage.md) | rows R0 to R4, F1 to F10, C1 to C3 in code; 8 tests | **S**: eleven parametrizers write UVs without the resampler, against the record's own rule |
| 5 | `proposals/environment_lighting.md` | [history](environment_lighting.md) + [Asset Downloads](../proposals/asset_downloads.md) | stages 1 and 2: asset folders, five CC0 maps, SH irradiance, cube map, GGX; 12 tests | **S** at stage 3 |
| 6 | `proposals/las_support.md` | [history](las_support.md) + [LAS Extensions](../proposals/las_extensions.md) | the origin (E57 and LAS), LAS 1.0–1.4 and LAZ, point budget, per-field options; 7 tests | **S**: extra bytes, coordinate system, unread fields, COPC |
| 7 | `proposals/load_options.md` | unchanged | stage 1 in code; stage 2 (options in the project) absent from `document_project.cpp`, stage 3 waits on scene I/O | **K**: stage 2 is small and live |

Totals: 7 examined; 1 moved whole, 5 split, 1 kept. Six records came here; five proposals were
written for what remains (Integer Labels, Scene I/O, Texture Resampling Coverage, Asset
Downloads, LAS Extensions).

## Plan and code that differed

Said in each record before it moved:

- **CGAL**: Poisson elimination has no progressive option; edge-aware refinement takes a size
  factor, not a target count; scanline orientation falls back to the point order instead of
  refusing; `@pointSpacing` samples at a fixed stride, not at random.
- **Named Scalars**: §4.6's memory accounting, each scalar on a line, was not built and had
  not been recorded as dropped (carried to Integer Labels).
- **USD**: prims whose `purpose` is `proxy` or `guide` are read, not skipped; "all 30
  validators pass" was one run by hand, and the planned `usdchecker` test was not written; §6's
  description of the renderer was overtaken two days later by environment lighting (metallic
  drawn, the roughness flag mode + 8 × channel).
- **Texture Resampling**: the vcglib class is `TextureResampling`, not `TextureResampler`; the
  filters are named as they were then; three paths have no test.
- **Environment Lighting**: the white-furnace and rotation results were measured, not committed
  as render probes; the AppImage and Windows packaging of the maps had not been run.
- **LAS**: "E57 now, LAS next" predates stage 2.

## Reference text written first

- [Adding a Filter](../adding_a_filter.md#bound-tokens): every bound token, `@pointSpacing`'s
  definition, cost and cache, and the `AlignmentLayers` policy the aligners share.
- [Data Model](../data_model.md): texture numbering and the parametrization/resampling
  contract; the material model and the USD import and export ("Materials and USD"); the LAS
  fields, point budget and export version; the named scalars' keep-not-replace rationale and the
  scalars the framework does not name; why the origin is per document.
- [Rendering](../rendering.md): the tangent-space normal-map convention.
- [User Interface](../user_interface.md): *Reload with Options...*.

Code comments that cited the moved proposals for a rule were then repointed to these reference
sections (`data_model.md#texture-numbering`, `#parametrization-and-resampling`,
`#materials-and-usd`, `#las-and-laz`, `#io-model`, `adding_a_filter.md#bound-tokens`), along
with older ones that cited history records for a rule (filter names, filter classification,
two-layer filters, project persistence), and the README now states the rule. Comments citing a
dated measurement or a vendored tree's provenance still name their record.

Also corrected on the way: the defragmentation filter's help, which still described the
`RenderTexture` step it no longer calls, and the material slot's comment in
`src/plugins/meshioplugin.h`, which said metallic was not drawn.
