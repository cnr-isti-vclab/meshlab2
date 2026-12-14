# Coarse Alignment Methods for the Multi-Scan Aligners

**Status: proposal, 2026-12-06. Nothing implemented.** It brings OpenGR's congruent-set matching
(Super4PCS, 4PCS, 3PCS, `plugins/filter_opengr`) to the aligners that place many scans at once, which
today can only start from Open3D's FPFH descriptors.

See also: [CGAL Point Set Processing](../history/cgal_point_set_processing.md) (where the OpenGR aligners were
added), [Open3D scan processing](../history/open3d_scan_processing.md), [Adding a Filter](../adding_a_filter.md).

## Where a coarse pose is found today

Measured in the code on 2026-12-06:

| Filter | Plugin | How each pair gets its first pose | Code |
|---|---|---|---|
| *Align Meshes Sequentially (Open3D)* | `filter_open3d` | `coarseMethod`: RANSAC or Fast Global Registration on FPFH, then point-to-plane ICP | `runSequentialAlignment` calls `runPairwise(coarseMethod, …)` with a filter id, once per attempt |
| *Align Meshes Globally (Open3D)* | `filter_open3d` | `pairInitialization`: the current poses, or RANSAC or FGR on FPFH computed once per layer, then ICP, then a pose graph | inline in `runGlobalAlignment`'s pair loop |
| *Align Meshes Globally (VCGLib)* | `filter_icp` | the current poses only: it needs the layers roughly placed | `align_meshes_globally_vcglib` |
| *Align Layer to Reference / Align Sets by Congruent Point Sets (OpenGR)* | `filter_opengr` | Super4PCS, 4PCS or 3PCS, one pair | `align()` in `openGRfilterplugin.cpp` |

So the congruent-set methods exist only for one pair at a time, chosen by hand. No filter calls
another plugin's filter or code: the only cross-plugin helper is `AlignmentLayers`
(`src/plugins/alignmentlayers.h`), shared policy for which layers move.

## Why it is worth having

FPFH describes local shape around each point. It is weak where the shape is weak, on smooth
surfaces, at low sampling density and in noise. Congruent sets need no descriptor, only point
positions and an accuracy, and use normals and colors only as an optional filter. They are a
different failure profile, not a replacement: they need an overlap estimate, they cost seconds per
pair (about 3 s on two range maps at the defaults), and their time limit is soft. Which scans each
method handles is to be measured, not assumed (see *Measurements* below).

## Options

### A. A direct call from Open3D into OpenGR

`filter_opengr` exports one function, `openGRAlign(doc, moving, reference, options)`, returning
the correction and the score. `filter_open3d` calls it under `MESHLAB2_PLUGIN_FILTER_OPENGR_ENABLED`
and adds `congruentPointSets` to its two enums.

- About 60 lines.
- Couples two backends: Open3D's manifest lists an option that a build without OpenGR has to refuse
  at run time, and the next method (OpenGR's own, or a third library) repeats the wiring.

### B. A registry of coarse methods, next to `AlignmentLayers` (recommended)

A small registry in `src/plugins/coarsealignment.{h,cpp}`. Each entry has an id, a label, a help,
and a function that moves nothing:

```cpp
struct CoarseAlignmentResult { bool success = false; QMatrix4x4 correction; double score = 0; QString error; };
using CoarseAligner = CoarseAlignmentResult (*)(const Document &doc, const std::vector<int> &moving,
                                                const std::vector<int> &reference, quint32 seed);
```

Plugins register their methods when they are created. OpenGR registers three, with its filter
defaults: accuracy twice the point spacing, overlap 0.5, 1000 samples, 10 s. Open3D registers RANSAC
and FGR, split out of `runPairwise` as they already are inside it. A new `enumOptions` source,
`"@coarseAligners"`, lists what is registered. It is the mechanism `@environmentMaps` already uses
(`resolvedEnumOptions` in `meshfilterplugin.cpp`), so the dialog only offers methods the build has.

- About 150 lines, most of it the RANSAC/FGR split, which is a move, not new code.
- The sequential aligner's chain, retries, group restarts and ICP refinement stay as they are; only
  the coarse step changes from `runPairwise(id)` to a registry call.
- Each method keeps its own parameters at its own defaults. The multi-scan dialog shows only what
  every method shares (the seed). The one-pair filters remain the place to tune a method.
- Cancel and progress pass through as they do now: OpenGR's visitor reports to
  `doc.progressCallback()` and throws on cancel (added 2026-12-06).

### C. Rejected: a backend-neutral sequential aligner

The sequential chain would move out of `filter_open3d` into the framework, taking a coarse step and a
fine step by filter id. That is the larger change. The chain's ICP and pose-graph refinement are
Open3D's, so it would still depend on one backend, and it would need running filters from inside a
filter without recording them in the history, which the framework does not do today.

## Scope, if B is approved

| Stage | What | Evidence it needs |
|---|---|---|
| 1 | Registry, `@coarseAligners`, OpenGR's three methods and Open3D's two registered; `coarseMethod` of *Align Meshes Sequentially* reads from it | the existing sequential tests pass unchanged with `ransac` and `fastGlobalRegistration`; a new run with `super4pcs` on `rangemaps/partial.mlp` |
| 2 | `pairInitialization` of *Align Meshes Globally (Open3D)* reads from it too, beside *Current Layer Poses* | the pair count is quadratic: at about 3 s a pair, 20 layers are 190 pairs and about 10 minutes, so the help has to say so, or the stage waits for a measured need |
| 3 (open) | A *find poses first* choice for *Align Meshes Globally (VCGLib)* | only if the maintainer wants the classic aligner to start from raw scans |

Parameter ids do not change. The enum default stays `ransac` and `currentPose`, so saved scripts
keep their meaning. Option ids added are `super4pcs`, `4pcs`, `3pcs`. The existing `ransac` and
`fastGlobalRegistration` ids are kept: the registry uses them as given, and stage 2 maps
`ransacFeatureMatching` to the same entry, so neither filter's values are renamed.

## Measurements to make before stage 1 lands

- **Sequential chain on `rangemaps/partial.mlp`:** pose error per layer and time, for RANSAC, FGR,
  Super4PCS and 3PCS. This is the dataset the four `open3dAlignMeshesSequentially*` tests use.
- **A smooth or sparse case where FPFH is known to struggle:** a Rocks scan, or the range maps
  decimated, to check whether the congruent-set methods are actually the better choice there. If
  they are not, the help says when to choose them, and nothing claims an advantage.

## Open questions

- Should the overlap estimate be exposed in the multi-scan dialog? It is the one OpenGR parameter a
  sequence of scans has a natural value for (consecutive scans overlap by much more than 0.5,
  typically), and 0.5 is the default either way.
- A pair's quality is logged as fitness by Open3D and as the share of matched samples by OpenGR.
  Both are only logged; the ICP fitness that follows is what accepts a pair. Is one word, *score*,
  for both enough in the log?
