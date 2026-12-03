# CGAL Point Set Processing

Which algorithms of CGAL's [Point Set Processing](https://doc.cgal.org/latest/Point_set_processing_3/index.html)
package become MeshLab filters, in what order, under which names, and the framework support
they share. **Proposed 2026-12-03; plan and order approved the same day; nothing implemented.**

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
bilateral smoothing need. Stages 1 and 2 add no dependency. Every function takes CGAL's
`callback` named parameter (progress 0 to 1, `false` interrupts), so every filter reports
progress and can be canceled.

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

## Stage 3

*Detect Planes in Point Cloud (CGAL)* (`Efficient_RANSAC` from Shape Detection, planes as a
per-point index), then *Structure Point Cloud by Planes (CGAL)* on its output. OpenGR's
Super4PCS as *Align Layer to Reference by Super4PCS (OpenGR)*, after a dependency evaluation
(licence, vcpkg port, build friction).

## The `@pointSpacing` token

Most lengths above are a few times the point spacing in CGAL's own examples (radius 2 x
spacing, cell 2 x spacing). As a fraction of the diagonal, a default fits only clouds of
average density; tied to the spacing, it fits any. **Approved 2026-12-03.**

`@pointSpacing` resolves to the average distance from a point to its 6 nearest neighbors
(`compute_average_spacing`'s "one ring"), estimated from 10,000 points drawn at random and
queried against a vcglib `KdTree` of all of them. Measured on this Mac (Apple clang -O2,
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
   proposal of its own (it also detects spheres, cylinders, cones and tori).
2. Whether the background spacing worker (2) is needed at all; decided on measurement.
