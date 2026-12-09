# Non-Rigid Registration (Palma et al. 2018 port)

Porting the patch-wise non-rigid registration of *Scalable Non-Rigid Registration for
Multi-View Stereo Data* (Palma, Boubekeur, Ganovelli, Cignoni; ISPRS Journal of
Photogrammetry and Remote Sensing, 2018) to vcglib, plus a single MeshLab filter. The
algorithm bends a mesh B (usually an MVS reconstruction with low-frequency drift) onto a
reference mesh A. Its connectivity does not change.

**Status: not implemented; the plan awaits approval.** The prerequisite has landed in vcglib
(2026-12-08): `AlignPair::align(in, faceIndex, res)` over any face index, safe to run
concurrently, and a `PointMatchingScale` with no static state. The `initFix` grid-margin fix
landed with it. Nothing else has been written.

See also: [Vocabulary](../vocabulary.md), [Adding a Filter](../adding_a_filter.md),
[Filter Organization](../filter_organization.md).

## Source, measured

`.reference/papers/Scalable Non-Rigid Registration for Multi-View Stereo Data - 2018/src_no_rigid_align/`
is a command-line tool (Qt Core, OpenMP, Eigen, vcglib, libmorton). The paper PDF is in the
directory above. "Live" counts the lines left after removing comments, `/* */` blocks,
`#ifdef SAVE_DEBUG` dumps and `#ifndef NO_LOG` prints.

| File | Lines | Live | Content | Fate |
|---|---:|---:|---|---|
| `main.cpp` | 1 309 | 805 | One iteration of the algorithm, end to end; options via `qgetopt` | Split into vcglib stages |
| `voronoi.h` | 631 | 524 | Lloyd clustering on the mesh graph (7 distance metrics), quadric centroid, dual graph, isolated components | vcglib |
| `split.h` | 449 | 293 | Splitting the mesh into patches, normal and distance histograms, super-patch growth | vcglib |
| `octree.h` | 260 | 207 | Adaptive octree that places the initial seeds (Morton keys) | vcglib, without libmorton |
| `radius.h` | 88 | 76 | Per-vertex radius from the k nearest neighbours (density) | vcglib (or an existing primitive, stage 1) |
| `nearest.h` | 44 | 34 | `PointPair` for sorting | inline |
| `mesh.h` | 82 | 62 | Mesh types, PLY load and save | dropped |
| `AlignPair.{h,cpp}`, `point_matching_scale.h` | 1 422 | — | Forked ICP | **already upstream**, 2026-12-08 |
| `lib/newuoa` | — | — | NEWUOA minimizer | already `vcglib/wrap/newuoa` |
| `lib/libmorton` | — | — | Morton codes (MIT) | dropped: plain integer cell keys do the job |

About 2 000 live lines to port, before AlignPair. Cleaned up into vcglib's idioms, expect
**1 200–1 500 lines in vcglib** and **about 250 lines of filter plus its manifest**.

## The algorithm, stage by stage

| # | Stage | Paper | Source | Target |
|---|---|---|---|---|
| 1 | Density radius per vertex (k=32), cell size from the sparsest vertex's `2m/n` neighbours | §3.1 | `main.cpp:203-234`, `radius.h` | vcglib; `KdTree` already there |
| 2 | Seeds: adaptive octree, one seed per cell of at least `2n/m` vertices, snapped to the nearest vertex; about m/2 seeds, which the tool prints as `Control points m/2` (`main.cpp:188`, `198`) | §3.1 | `main.cpp:236-262`, `octree.h` | vcglib |
| 3 | Lloyd clustering by hop distance on the vertex graph (`-v` = 2 rounds), quadric-maximizing centroid | §3.1 | `voronoi.h:455-567`, `274-395` | vcglib. `VoronoiProcessing` is Dijkstra-geodesic and serial: different results, not a substitute |
| 4 | Dual graph of the clustering = deformation graph; isolated components become patches | §3.1 | `voronoi.h:138-188`, `568-631` | vcglib, as an edge mesh |
| 5 | Distance from B to A per vertex, capped at `d`; outlier cut at the 90th percentile in the bbox intersection | §3.2 | `main.cpp:356-415` | vcglib; `KdTreeFace` |
| 6 | Super-patches: grow each patch through the dual graph until its normal distribution covers the sphere (quality ≥ 1.2) or `-i` rings | §3.2 | `split.h:227-449` | vcglib; `GenNormal` already there |
| 7 | Per super-patch ICP, similarity (or rigid with `-r`), 3 passes with the distance cap divided by 4 each pass | §3.2 | `main.cpp:499-625` | **the new `AlignPair::align` overload**, in parallel |
| 8 | Stability: condition number of the 6×6 point-to-plane matrix (> `t` = 5 → unstable) | §3.2 | `main.cpp:585-615`, `655-717` | vcglib; Eigen |
| 9 | Alignment improvement: unstable patches get a transform fitted to 100 samples moved by their valid 1-ring neighbours, front by front | §3.3 | `main.cpp:720-930` | vcglib; `PointMatchingScale` |
| 10 | Blending: each vertex moved by its k=8 nearest patch transforms, weights `(1-d/dmax)²` (eq. 7) | §3.4 | `main.cpp:961-1105` | vcglib |
| 11 | Displacement per patch `D(gᵢ)` = mean shift of the bbox corners (eq. 8); converged if every `D(gᵢ) < 2eᵢ`, `eᵢ` the mean edge length of the patch | §3.5 | `main.cpp:1098-1103`, `1270-1286` | vcglib; returned |
| 12 | **Outer loop**: rerun on the output, doubling m and halving d, until stage 11 says converged | §3.5 | **not in the source** | vcglib driver |
| 13 | **Final warp**: one more run at 4m, super-patches bounded to the 1-ring, without stage 9 | §3.5 | **not in the source** | vcglib driver |

### Reconstructing stages 12 and 13

The tool was run by a script that is lost. The evidence that it was built for one: it reads
`fix move out` and writes the deformed B in the format it reads; the two values the paper
changes between iterations are the options `-c` (m, default 1000) and `-d` (d, default 0.01 of
B's diagonal); and it returns exit code 1 while some patch still moves more than `2eᵢ`, 0
once converged (`main.cpp:1306`), a result nothing inside the program reads.

The driver this plan assumes:

```text
m = m0, d = d0
repeat (at most maxIterations):
    converged = iterate(A, B, m, d)     // stages 1-11, B deformed in place
    if converged: break
    m *= 2;  d /= 2
finalWarp(A, B, 4m, d)                  // stages 1-8, 10, super-patches ≤ 1-ring
```

Not recoverable from the source, and asked of the authors (see [open questions](#open-questions)):
the starting m and d beyond the defaults, the iteration cap, and the final-warp flags. The
source has no switch that skips stage 9. Two candidates bound the super-patch:
- `-i 1` never grows it (bare patch). Only a `maxDilate == 1` run prints extra blank lines (`main.cpp:1298`), as a final run in a log would.
- `-i 2` grows it one ring, as the paper says.

`-t 0` is a separate mode (`main.cpp:509-511, 680-711`): 5× the ICP samples per patch, and a
patch is invalid only when it fails or moves more than 2× its mean edge. Fewer invalid
patches leave little for stage 9 to do, so it may be how "without §3.3" was run.

## vcglib side

One header, `vcg/complex/algorithms/nonrigid_align.h` (name open), class
`tri::NonRigidAlign<MeshType>`, following `vcglib/AGENTS.md`: no `printf`, progress through
`CallBackPos`, documented, `MeshAssert` and throw rather than assert, no macros.

- `struct Param`: m, d (absolute and as a fraction of the diagonal), outlier percentile,
  ICP sample range (150–1000), condition-number threshold, stage-9 sample count, max ring
  growth, similarity or rigid, k for blending (8), max outer iterations, final warp on or
  off, random seed.
- `static bool Iterate(A, B, param, stats, cb)`: stages 1–11 on B; returns converged.
- `static int Register(A, B, param, stats, cb)`: stages 12–13; returns the iterations run.
- `stats`: patches, unstable and failed per iteration, and the final per-vertex `D` (the
  interpolated displacement the source writes into `R()`), returned through a per-vertex
  attribute the caller names, not in `Q()`.

Rules applied in the port:
- **The A side.** A must be a triangle mesh (`KdTreeFace`). Selected faces of A are left out
  (`main.cpp:137-139` inverts a face selection), which lets a user mask changed regions; keep
  that as a parameter.
- **Threads.** OpenMP pragmas, as `meshtree.h` and `clean.h` already use. They compile to
  serial code where OpenMP is off. The plugin links OpenMP through the detection
  `filter_screened_poisson` already does.
- **Randomness.** Stage 7 (`AlignPair::myrnd`) and stage 9 (`MarsenneTwisterRNG` per patch)
  are seeded from `Param::seed` and the patch index, so a run is the same serial or
  parallel. The filter declares `randomSeed`.
- **Distance metrics.** Only hop distance (metric 0, the default and the paper's) is ported.
  The other six (`voronoi.h:57-107`) are research variants; see the open questions.
- **Dropped:** `mesh.h`, the option parser, timers, every debug dump (`SAVE_DEBUG`),
  `createConnectedGraph` (called from nowhere), libmorton.

A short sample in `apps/sample/` shows the call, as vcglib samples do: no assertions.

## MeshLab side

One filter in `filter_icp` (it already holds vcglib's ICP filters and cites Besl and Pulli):

| | |
|---|---|
| Name | *Align Layer to Reference by Non-Rigid Patch ICP* (pending a vocabulary ruling: today `Align` means deriving a transform) |
| Category | `Geometry/Alignment` (vocabulary: a transform the algorithm derives from correspondence is `Alignment`); `Geometry/Deformation` secondary |
| Input | current layer = B (triangle mesh); `referenceMesh` = A (triangle mesh), default `@otherMeshIndex` |
| Writes | B's vertex positions, then vertex normals; connectivity untouched (`markMeshGeometryChanged`) |
| Scalar | per-vertex displacement, `scalarOutputs: { "vertex": "nonrigid_displacement" }` (name open) |
| `outputValues` | iterations run, converged, patches, unstable and failed patches of the last iteration |
| Parameters | patch count m₀ (1000), max distance d₀ (1% of B's diagonal, `@bbox`-relative), max iterations, final warp (on), similarity/rigid, ignore selected faces of the reference, `randomSeed`; the rest under an advanced group |
| Reference | new `palma2018` entry in `filter_icp`'s `references` (DOI to confirm from the published version) |

It works in B's vertex space: A's and B's layer matrices are applied to copies at the start,
the way the rigid ICP filter does, and B's result is written back in its own frame.

## Staging

| Stage | Done when |
|---|---|
| 1. vcglib stages 1–4 (seeds, Lloyd, dual graph) | Patch count matches the 2018 rule (about m/2) within ±10% on a range map and a gargoyle; patches connected; same result serial and parallel |
| 2. vcglib stages 5–11, `Iterate` | On a known warp (below), one iteration cuts the residual; converged flag matches `D(gᵢ) < 2eᵢ` |
| 3. Cross-check against the 2018 binary | The 2018 tool, built in a scratch directory and run on the same pair with the same `-c -d`, and ours agree on patch count, unstable count and final residual within a stated tolerance (seeding differs, so not bit for bit) |
| 4. `Register` (outer loop, final warp) and the vcglib sample | Converges on the known warp in a few iterations; final residual below the rigid ICP's |
| 5. Filter, manifest, test rows | Descriptor and smoke tiers pass; one behavioural test |

Stages 1–4 are one vcglib commit (or two, split at stage 2), pushed and gitlink-bumped with
stage 5, as `vcglib/AGENTS.md` requires.

### Test data

As [Test Data](../test_data.md#range-maps-are-the-standing-corpus-for-alignment) asks of alignment tests: real geometry, a known
deformation. Take `faccia000.ply` from `.reference/meshlab/sample/rangemaps` (or the
committed gargoyle), apply a smooth low-frequency bend (a few % of the diagonal, a
sinusoid along the long axis) to a copy, register the copy back, and measure the
per-vertex residual against the original positions. The behavioural test does the
same on the small gargoyle, so CI has it. For stage 3 and a realistic check, one MVS pair
from the paper (Cathedral, Arena or Excavation) in `tests/local/`, if one is still
available.

## Open questions

1. **The lost driver**: starting m and d, iteration cap, and the final-warp flags (`-i 1` or `-i 2`, `-t 0` or not). Without an answer, stage 4 measures both variants and picks by residual.
2. **What `-c` counts**: the source seeds about m/2 patches for `-c m`. Was the paper's m the option value or the patch count? The filter's parameter should say patches.
3. **The six other distance metrics**: port hop only, or also Euclidean? The rest look experimental.
4. **Name**: may `Align` cover a non-rigid warp, or does this need its own verb (`Register` is rejected in the vocabulary today)?
5. **The cathedral preprocessing** (fixed patch count, `D < 10eᵢ`, run before the standard procedure) used an edited build: expose the convergence factor (default 2) as an advanced parameter?
6. **A paper dataset**: is one MVS pair from the evaluation still at hand for `tests/local/`?
