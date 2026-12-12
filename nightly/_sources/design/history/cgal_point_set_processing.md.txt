# CGAL Point Set Processing

Which algorithms of CGAL's [Point Set Processing](https://doc.cgal.org/latest/Point_set_processing_3/index.html)
package become MeshLab filters, in what order, under which names, and the framework support
they share. **Proposed 2026-12-03; plan and order approved the same day. Stage 1 and the `@pointSpacing`
token implemented 2026-12-03, stage 2 on 2026-12-04, stage 3's planes and structuring on 2026-12-05
(below); the OpenGR aligners on 2026-12-06.** Completed; moved to history on 2026-12-11. How the
shipped filters work is in their help; `@pointSpacing` and the other bound tokens are in
[Adding a Filter](../adding_a_filter.md#bound-tokens), the shared alignment policy beside it,
and the LAS fields, `scan_direction` among them, in [Data Model](../data_model.md#named-scalars).
Left open: how integer labels such as `cluster` and `plane` are represented, in
[Integer Labels](../proposals/integer_labels.md); a filter splitting a layer by a vertex scalar,
not built.

See also: [Vocabulary](../vocabulary.md), [Adding a Filter](../adding_a_filter.md),
[LAS/LAZ Support](las_support.md), [Named Scalars](scalar_fields.md).

## Why this package

`filter_cgal` already links CGAL (vcpkg, 6.2) for nine reconstruction filters, and uses only
two functions of this package: `compute_average_spacing` and `mst_orient_normals`
(*Orient Point Cloud Normals*). Every header the plan needs is installed
(`build-release/vcpkg_installed/*/include/CGAL/`: `wlop_simplify_and_regularize_point_set.h`,
`edge_aware_upsample_point_set.h`, `vcm_estimate_normals.h`, `vcm_estimate_edges.h`,
`poisson_eliminate.h`, `cluster_point_set.h`, `structure_point_set.h`,
`scanline_orient_normals.h`), and so is TBB (`vcpkg.json`), which the parallel WLOP and
bilateral smoothing need. Stages 1 and 2 add no dependency. CGAL's `callback` named parameter
(progress 0 to 1, `false` interrupts) is **not** used: see stage 1.

## Inventory

Every algorithm the package documents, against what MeshLab ships, measured by the filter
manifests (`plugins/*/filters.json`) on 2026-12-03.

| CGAL function | What it does | MeshLab today | Verdict |
|---|---|---|---|
| `jet_smooth_point_set` | Projects each point on a jet (polynomial) fitted to its k neighbors; no normals needed | Nothing moves point positions: *Smooth Point Cloud Normals* smooths normals only | **Stage 1** |
| `bilateral_smooth_point_set` | Projection onto an implicit surface that keeps sharp features; needs normals | Nothing | **Stage 1** |
| `jet_estimate_normals` | Normals from a jet fit; per CGAL, better on curved surfaces | vcglib and Open3D, both plane fits | **Stage 1** (third backend) |
| `vcm_estimate_normals` | Normals from the Voronoi Covariance Measure; robust to noise, slower | Same | **Stage 1** (fourth backend) |
| `compute_vcm` + `vcm_is_on_feature_edge` | Marks points on sharp edges | Nothing on point clouds | **Stage 1** |
| `wlop_simplify_and_regularize_point_set` | Thins the cloud and evens out its noise and spacing | Thinning only (grid, Poisson-disk, clustering) | **Stage 1** |
| `hierarchy_simplify_point_set` | Recursive splitting until clusters are small and flat: keeps points where the surface curves | Uniform thinning only | **Stage 2** |
| `edge_aware_upsample_point_set` | Densifies the cloud, more points near sharp edges; fills small holes; needs normals | Nothing | **Stage 2** |
| `cluster_point_set` | Connected parts of a cloud under a neighbor radius | Connected components for meshes only | **Stage 2** |
| `remove_outliers` | Ranks by average squared distance to neighbors; percentage cap and distance threshold | Open3D statistical and radius, LoOP | **Stage 2** (another implementation), as a selection like the others |
| `grid_simplify_point_set` | One point per cell, with `min_points_per_cell` dropping sparse cells | Open3D voxel grid, vcglib clustering | **Stage 2**: thins and denoises in one pass |
| `poisson_eliminate` | Weighted sample elimination to an exact count, optionally progressive | vcglib Poisson-disk pruning, by radius | **Stage 2** |
| `scanline_orient_normals` | Orients the normals of LIDAR scans from scan angle and scanline order | Nothing | **Stage 2**, needs one `io_las` addition (below) |
| `structure_point_set` | Snaps planar regions, creases and corners to exact geometry | Nothing | **Stage 3**: needs CGAL's plane detection (`Efficient_RANSAC`) as a filter first |
| `OpenGR::register_point_sets` | Global alignment with no initial guess (Super4PCS) | Open3D RANSAC feature matching | **Stage 3**: new dependency (OpenGR), evaluated on its own |
| `pointmatcher::register_point_sets` | ICP through libpointmatcher | MeshLab ICP, Open3D point-to-point and point-to-plane | **No**: a heavy dependency for a third ICP |
| `pca_estimate_normals` | Plane-fit normals | vcglib and Open3D, same method | **No** |
| `random_simplify_point_set` | Random deletion | *Sample Mesh Elements* and others | **No** |
| `compute_average_spacing`, `estimate_*_scale` | Spacing and scale of a cloud | Nothing as a value | **Framework**: the `@pointSpacing` token (below) |
| `read_*`/`write_*` (XYZ, PLY, LAS) | Point I/O | `io_vcg`, `io_las` | **No** |

Totals: 20 rows; 13 filters (6 in stage 1, 7 in stage 2), 2 in stage 3, 1 framework
addition, 4 not taken.

## Stage 1: new capabilities

| Filter | CGAL function | Parameters |
|---|---|---|
| *Smooth Point Cloud by Jet Fitting (CGAL)* | `jet_smooth_point_set` | neighbors k (CGAL suggests 24 for real data), polynomial degree (advanced) |
| *Smooth Point Cloud by Bilateral Projection (CGAL)* | `bilateral_smooth_point_set` | k (CGAL's example 120), sharpness angle in degrees (25), iterations (3) |
| *Compute Point Cloud Normals by Jet Fitting (CGAL)* | `jet_estimate_normals` | k (12) |
| *Compute Point Cloud Normals by Voronoi Covariance (CGAL)* | `vcm_estimate_normals` | offset radius, convolution radius (lengths, `@pointSpacing` multiples) |
| *Select Point Cloud Feature Edges by Voronoi Covariance (CGAL)* | `compute_vcm` + `vcm_is_on_feature_edge` | the two radii, threshold (CGAL's example 0.16) |
| *Sample Point Cloud by WLOP (CGAL)* | `wlop_simplify_and_regularize_point_set` | percentage kept, neighbor radius (length), uniform sampling (bool); a new layer |

Order: jet smoothing, jet normals, feature edges, WLOP, bilateral smoothing. Each with a
behavioural test on a noisy sampled shape of known geometry (a sphere and a cube with
Gaussian noise at a known fraction of the spacing): smoothing lowers the distance to the true
surface, normals agree with the true ones within a measured angle, the feature edges of the
cube are found and its faces are not, WLOP's output spacing is more uniform than its input's.

### Stage 1 as implemented (2026-12-03)

The six filters are in `filter_cgal`, sharing one body (`runPointSet`: live vertices as tagged
points, the CGAL call, the result written back by index). Measured by
`FilterTests::cgalPointSetProcessingStage1` on a unit sphere of 5000 points with radial noise of
0.01 (a fifth of the spacing) and a cube of 6000 points on its faces:

| Filter | Result |
|---|---|
| Jet smoothing (k 24) | mean distance from the sphere 0.0079 → 0.0032 |
| Jet normals (k 12) | 7.3° from the radial direction on average |
| Voronoi covariance normals | 1.6° |
| Feature edges (26.5°) | all 713 points within a spacing of an edge selected, none of 3411 farther than 4 spacings |
| WLOP (5%) | 250 points; nearest-neighbor spacing varies by 0.07 (std/mean) against 0.48 for a random 5%; closer to the sphere (0.0066 against 0.0079) |
| Bilateral smoothing (k 120, 30°, 3 iterations), noisy cube | mean distance from the faces 0.0156 → 0.0014; the corners kept (0.981) |

Times on a million points (Release, this Mac): jet smoothing 1.4 s, jet normals 1.0 s, WLOP
4.1 s, bilateral smoothing 37 s, Voronoi covariance normals and edges 42 s each (one thread: a
3D Delaunay triangulation of the cloud). They are in the filters' help.

What changed from the plan:

- **No CGAL callback.** In CGAL 6.2 the functions keep the callback as a reference to the
  temporary `get_parameter` returns by value (`jet_estimate_normals.h:209`); under
  `Parallel_tag` a polling thread of CGAL's reads it after it is gone, and the first test run
  crashed there. The parallel path also calls it only from that thread, where the document's
  progress cannot be called. Progress is reported between stages on the filter's thread, and
  bilateral smoothing can be canceled between iterations; the others cannot be interrupted.
  Worth reporting to CGAL (`std::cref` around the callback avoids the dangling reference).
- **TBB clashes with Qt's `emit`** (`oneapi/tbb/profiling.h` names a member `emit`): the plugin
  is compiled with `QT_NO_KEYWORDS`, as `io_usd` is for LightUSD's `slots`.
- **The feature-edge threshold is an angle.** `vcm_is_on_feature_edge` selects when the edge's
  external angle α satisfies α ≥ (2/√3)√t (`vcm_estimate_edges.h`), so the filter takes
  *Minimum Edge Angle* in degrees and passes t = ¾α²; CGAL's example threshold 0.16 is 26.5°.
- **Defaults.** WLOP's radius is CGAL's own default, 8 times the spacing, made visible
  (`@pointSpacing8x`); the Voronoi covariance radii are 5 and 3 times the spacing (offset and
  convolution), which gave the results above; bilateral smoothing takes the library's 30°.
- **Normals' sign.** CGAL's normals are unoriented: each new normal is turned to agree with the
  point's previous one where there was one, and the log counts the others and points to *Orient
  Point Cloud Normals*.

### `@pointSpacing` as implemented

`@pointSpacing` and its whole multiples (`@pointSpacing2x`, `@pointSpacing5x`, …) resolve in
`FilterDescriptorLoader`, only when a descriptor uses them. The value is cached on the layer
(`MeshEntry::pointSpacing`, with the `geometryRevision` it was computed at), because
`Document::filterInfos()` resolves every descriptor of every plugin whenever a menu or the
search is rebuilt: uncached, every refresh would build a kd-tree. On the 5000-point sphere it
resolves to 0.0486 (a square grid of that density spaces points 0.050 apart); the first
resolution on a million points takes 0.15 s, later ones nothing. The background worker (2) is
not built.

## Stage 2: second implementations and LIDAR

| Filter | CGAL function | Parameters |
|---|---|---|
| *Simplify Point Cloud by Hierarchy Clustering (CGAL)* | `hierarchy_simplify_point_set` | maximum cluster size, maximum surface variation (0 to 1/3) |
| *Refine Point Cloud near Edges (CGAL)* | `edge_aware_upsample_point_set` | target count, edge sensitivity (0 to 1), sharpness angle, neighbor radius |
| *Split Point Cloud into Clusters (CGAL)* | `cluster_point_set` | neighbor radius; the cluster as a named scalar, or separate layers |
| *Select Point Cloud Outliers by Neighbor Distance (CGAL)* | `remove_outliers` | k, percentage cap, distance threshold (length) |
| *Simplify Point Cloud by Grid (CGAL)* | `grid_simplify_point_set` | cell size (length), minimum points per cell |
| *Sample Point Cloud by Poisson Elimination (CGAL)* | `poisson_eliminate` | target count, progressive (bool) |
| *Orient Point Cloud Normals by Scanlines (CGAL)* | `scanline_orient_normals` | none beyond the attributes it reads |

**Upsampling is `Refine`** (decided 2026-12-03). The lexicon admits `Refine` narrowly, for
subdividing adaptively where the data decides which elements split; edge-aware upsampling
adds points where the data decides, so the entry widens to point clouds, and *upsample*,
*upsampling* and *densify* become search aliases of *refine*, so that a search for upsampling
finds every refinement filter. Applied to [Vocabulary](../vocabulary.md) when the filter lands.

**Scanline orientation needs one importer addition.** CGAL reads either a per-point scan
angle or a scanline id, or both, and needs the points in acquisition order. `io_las` already
keeps the scan angle (`scan_angle`, a named attribute since the named scalars landed) and the
file order, but not the scan direction flag, from whose changes CGAL's own LAS example derives
the scanline id. *Keep scan direction*, one more load option writing an int attribute
`scan_direction`, completes the input; the filter derives the scanlines and refuses, with a
message naming the load options, when neither attribute is there. Any filter that reorders
vertices before it (compaction after deletion does) breaks the order, and the help says so.

### Stage 2 as implemented (2026-12-04)

Seven filters in `filter_cgal`, and *Keep scan direction* in `io_las`. Measured by
`FilterTests::cgalPointSetProcessingStage2`:

| Filter | Result |
|---|---|
| Hierarchy clustering (size 10, variation 0.01), 12,000 points on a cube | 1,883 kept: 21.6% of the points within 0.1 of an edge, 14.4% of those on the faces; the new layer has the source's attributes and scalar name |
| Grid (2 spacings, 3 points per cell), the cube plus 300 points of noise in its volume | none of the noise kept |
| Poisson elimination (20%), 5000 points on a sphere | exactly 1000; spacing varies by 0.11 (std/mean of the nearest-neighbor distance) against 0.52 for a random fifth |
| Outliers (k 24, 10%, 4 spacings), 50 points scattered around a clean sphere | all 50 selected, none of the sphere's |
| Clusters (3 spacings), two spheres 3 apart | two, as the scalar `cluster` |
| Refinement (factor 2), 3000 points on a cube | 6000; the new points on the faces, 85% of them within 0.1 of an edge |
| Scanlines, a simulated airborne scan (ground, a roof, 60 alternating scanlines), normals randomly flipped | all 6000 face the scanner |

On 200,000 points every filter takes under a second, but refinement, 6.3 s to double them.

What changed from the plan:

- **Clusters are a scalar, not layers.** A filter either modifies the current layer or makes new
  ones, and `Compute` is the verb for writing an attribute: *Compute Point Cloud Clusters (CGAL)*
  writes the scalar `cluster`. Splitting a layer by a vertex scalar is a general filter of its own,
  which LAS classification wants too; not built.
- **The thinning filters keep the input's points with their attributes.** Hierarchy, grid and
  Poisson elimination make a new layer by duplicating the source (`Document::duplicateMesh`, which
  keeps named attributes and scalar names) and deleting the points not kept; `poisson_eliminate`
  returns positions, matched back to the input exactly. vcglib's `Append` copies only the
  attributes its destination already has, so a plain copy would have lost `classification` and the
  other LAS fields.
- **Derived layers keep the source's matrix.** WLOP (stage 1) did not: fixed with the others.
- **Refinement's new points** take every component but position and normal from the nearest input
  point, so a colored cloud stays colored. Their number is a size factor of the input
  (`sizeFactor`, 2 doubles it), not the planned target count.
- **Poisson elimination has no progressive option**: only the percentage to keep (`percentage`).
- **Scanline orientation does not refuse a layer with neither attribute**: CGAL then works from
  the point order alone, and the log says which inputs it used.
- **`io_las` keeps the scan direction flag** as the int attribute `scan_direction` (load option
  *Keep scan direction*, on by default), read and written back; the LAS test round-trips it.
- **Vocabulary:** `Refine` widened to point clouds, with `upsample`, `upsampling` and `densify` as
  search aliases (`FilterPresentation::searchAliases`).

## Stage 3

### Planes and structuring (implemented 2026-12-05)

- ***Compute Point Cloud Planes by Efficient RANSAC (CGAL)*** (Schnabel, Wahl and Klein, through
  `Shape_detection::Efficient_RANSAC` with the plane factory) writes each point's plane, numbered
  from 0, or -1 for none, as the scalar `plane`. Its lengths default to the point spacing (distance)
  and three times it (connection); the minimum plane is a percentage of the cloud; RANSAC draws from
  CGAL's default generator, which the filter seeds from `randomSeed`. The plane index is an integer
  label carried in a float scalar, as `cluster` is (stage 2); how MeshLab represents such labels is
  being decided separately, and both move with it.
- ***Sample Point Cloud by Plane Structuring (CGAL)*** (Lafarge and Alliez, `structure_point_set`)
  reads that scalar, refits each plane to its points by least squares (a plane of fewer than three
  points is left out) and writes the structured points to a new layer. The two filters are
  independent: structuring takes any `plane` scalar, not CGAL's shape objects. The vocabulary has no
  `Structure` verb, and the result is a new sampling, so the name is *Sample … by Plane Structuring*;
  the plan's *Detect Planes* became *Compute … Planes* for the same reason (no `Detect`).

Measured by `FilterTests::cgalPointSetProcessingStage3` on a box [-1, 1]³ of 12,000 points with
noise of 0.005 along the normals, beside a sphere of 2000 points: six planes, 11,946 of the box's
points under their face's label, none of the sphere's on a plane, and the same labels from the same
seed. Structuring puts the box's points within 0.0006 of its faces, 372 points exactly on its edges
and points exactly on 7 of its 8 corners: CGAL builds corners from triples of adjacent planes and
missed one, whose nearest point is 0.038 away, under the spacing (0.044). The sphere's 2000 points,
on no plane, are kept as they were. Structuring is in the smoke sweep's `expectedRefusals()`: no rung
carries a `plane` scalar.

### OpenGR (Super4PCS, 4PCS, 3PCS): implemented 2026-12-06

OpenGR ([STORM-IRIT/OpenGR](https://github.com/STORM-IRIT/OpenGR), Apache-2.0) is the library of
4PCS (Aiger, Mitra and Cohen-Or) and Super4PCS (Mellado, Aiger and Mitra), global registration with
no initial guess. It is the submodule `external/opengr` (pinned at `abfe0f4`, 2023-11-28), and its
own plugin, `filter_opengr`: only the header-only matching is built, with vcpkg's Eigen and without
OpenMP. It is called directly, not through CGAL's wrapper, which leaves out the choice of 4PCS, the
color check and the score.

- *Align Layer to Reference by Congruent Point Sets (OpenGR)* and *Align Sets by Congruent Point
  Sets (OpenGR)*, with *Method* Super4PCS (default), 4PCS or 3PCS (named *by Super4PCS*, with an
  *Original 4PCS* bool, until the 3PCS rename below). Which layers move and which are the reference is the policy the Open3D
  aligners already had, moved into a shared helper, `AlignmentLayers` (`src/plugins/alignmentlayers.h`),
  which `filter_open3d` now calls too; its 15 alignment tests pass unchanged.
- **Defaults measured** on two partly overlapping range maps (faccia000 thrown off its known fine
  pose by 60° and half its diagonal): at OpenGR's default 200 samples every run failed (5% to 87% of
  the diagonal off); at 1000 samples, overlap 0.5 and an accuracy of twice the point spacing (0.43% of
  the diagonal), five seeds out of five landed within 2 to 4%, in about 2 s, a coarse pose that ICP
  finishes. The filter defaults to these. `FilterTests::openGRAlignsRangeMaps`: Super4PCS 2.2% in
  2.9 s, 4PCS 4.1% in 5.2 s, the set form as the layer form.
- **The time limit is soft**: OpenGR checks it only between candidate bases, and one sweep run took
  130 s against 10. The help says so. Cancel takes effect at the same points: the plugin passes
  OpenGR a transform visitor, called after every base with the share of the search done, which
  drives the progress bar and throws when the user cancels (added 2026-12-06, after 3PCS).
- **The score** is the share of the *reference's* samples matched, so partial overlap caps it: a
  correct pose scored 0.275. No threshold is put on it.

### 3PCS (table approved and applied 2026-12-06)

OpenGR's `Match3pcs` is its documentation's worked example of extending the library (`doc/extend.md`),
covered by its own test (`tests/matching3pcs.cc`): a random triangle of the reference, and every
triple of moving samples whose three side lengths match it within the accuracy, found by brute force
(cubic in the samples per base), with no normal or color check (a TODO upstream). Measured with a
temporary hook, on the same range maps and setup as the 4PCS test:

| Samples | 3PCS, five seeds (error, share of the diagonal) | Time |
|---|---|---|
| 100 to 200 | 10% to 86% | under 0.1 s |
| 400 (three seeds) | 2.3% to 7.5% | 0.1 s |
| 1000 | 1.5% to 4.6% | 3 to 5 s |
| 2000 | 1.5% to 3.1% | 44 to 68 s |

At 1000 samples it does about as well as Super4PCS (2% to 4%, about 2 s): another implementation
worth shipping, cubic where Super4PCS is linear, and blind to normals and colors.

A third algorithm does not fit the bool *Original 4PCS*, and running 3PCS under a filter named *by
Super4PCS* would put the wrong method in the log and the action history. Proposed:

| Current id · name | Target id · name | Evidence | Verdict |
|---|---|---|---|
| `align_layer_to_reference_by_super4pcs_opengr` · *Align Layer to Reference by Super4PCS (OpenGR)* | `align_layer_to_reference_by_congruent_point_sets_opengr` · *Align Layer to Reference by Congruent Point Sets (OpenGR)* | `plugins/filter_opengr/filters.json`: the method becomes a parameter, and the name the family (4PCS is *4-Points Congruent Sets*) | id, name, pythonName |
| `align_sets_by_super4pcs_opengr` · *Align Sets by Super4PCS (OpenGR)* | `align_sets_by_congruent_point_sets_opengr` · *Align Sets by Congruent Point Sets (OpenGR)* | same file | id, name, pythonName |
| `original4pcs` · *Original 4PCS*, bool, false | `method` · *Method*, enum `super4pcs` (default), `4pcs`, `3pcs` | `openGRfilterplugin.cpp`: one matcher per value | id, type |
| `FilterTests::openGRAlignsRangeMaps`, `UPSTREAM.md`, this section, the README index | follow the ids, and the test runs all three methods | `tests/test_filters.cpp` | text |

Totals: 2 filters renamed, 1 parameter replaced by another; nothing removed. The pymeshlab2 names
change with no alias. The alternative that renames nothing, two more filters *by 3PCS (OpenGR)*,
leaves the *Original 4PCS* bool as it is and repeats eleven parameters in two more dialogs.

Further direct OpenGR filters remain possible: its tree also has a brute-force 4PCS functor.

## The `@pointSpacing` token

Most lengths above are a few times the point spacing in CGAL's own examples (radius 2 x
spacing, cell 2 x spacing). As a fraction of the diagonal, a default fits only clouds of
average density; tied to the spacing, it fits any. **Approved 2026-12-03.**

`@pointSpacing` resolves to the average distance from a point to its 6 nearest neighbors
(`compute_average_spacing`'s "one ring"), estimated from 10,000 points taken at a fixed stride (as built; the plan said drawn at random)
and queried against a vcglib `KdTree` of all of them. Measured on this Mac (Apple clang -O2,
single thread, points spread over a sphere):

| Points | Build the tree | 10,000 queries | Spacing from the sample against all | All queries |
|---|---|---|---|---|
| 1M | 0.12 s | 9 ms | within 0.7% | 0.7 s |
| 10M | 1.4 s | 14 ms | within 0.8% | 11.3 s |

Building the tree is the whole cost, about 0.14 s per million points. Proposed:

1. **On demand, cached.** The loader computes the token the first time a dialog needs it and
   keeps it on the layer, keyed by `geometryRevision`, so it is recomputed only after the
   points move. Below a few million points the first dialog waits a fraction of a second, and
   no other.
2. **In the background, for large clouds.** Your suggestion: after a load or a geometry
   change, a worker computes it for layers above a threshold (2M points proposed), so that a
   dialog finds it ready. Until it is, the dialog computes it as in (1). Whether this is worth
   a worker is measured after (1) lands: on 10M points (1) costs 1.4 s once per geometry
   change.

The token is spacing-relative by construction, not a percentage, so `absperc` parameters show
it as an absolute value; a help line says "default: 2 x the point spacing". vcglib, not CGAL,
computes it: the descriptor loader is in Core, which does not link CGAL.

## Conventions every filter follows

- Neighbor counts stay counts; radii and cell sizes are `absperc` lengths defaulting to
  multiples of `@pointSpacing`; angles in degrees.
- Filters that delete points produce a selection where MeshLab's others do (outliers), and a
  new layer where the result is a different sampling (WLOP, Poisson elimination); smoothing
  and normals modify the layer.
- Named scalars carry per-point results (cluster index), through `scalarOutputs`.
- A behavioural test per filter in `tests/test_filters.cpp`; smoke rows must run in seconds on
  the ladder, or the parameters that make them slow are named in the test as the reason.

## Open questions

1. Whether stage 3's plane detection belongs with this package or with a CGAL Shape Detection
   proposal of its own (it also detects spheres, cylinders, cones and tori). Settled by the
   code: it shipped here.
2. Whether the background spacing worker (2) is needed at all; decided on measurement. Not
   built: on 10M points the on-demand cost is 1.4 s once per geometry change.
