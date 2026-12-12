# Integer Labels

Decision 2 of [Named Scalars](../history/scalar_fields.md#8-decisions-2026-12-02): an integer
label -- a LAS classification, a chart, a cluster -- is a scalar, drawn with a categorical color
map chosen by a flag on the scalar, rather than a kind of its own. Named scalars themselves
shipped on 2026-12-02 and 03 and are described in [Data Model](../data_model.md#named-scalars);
this is the part of that proposal that was not implemented, split out of it on 2026-12-11.

**Status: not implemented.** The design below was settled on 2026-12-03; its tables were
measured then and need re-measuring before work starts:

- **New label outputs** since: `cluster` and `plane` from the CGAL point-set filters (added to
  §2), and LAS's eighth integer field, `scan_direction` (0 or 1, read under *Keep scan
  direction* since 2026-12-04), which needs a verdict under decision 2 of §1.
- **New scalar readers** since §3 was counted, without a verdict:
  `refine_point_cloud_near_edges_cgal` and `remesh_by_intrinsic_delaunay_sampling_rematching`,
  both `@current`.
- **`NearestFaceIndex` and `NearestVertexIndex`**, which the sampling filters leave as float
  attributes (`samplingfilterplugin.cpp`), so that they show up as scalars, are index labels
  too, and are not snake_case.

Also left from Named Scalars, not about labels: its §4.6 planned memory accounting to show
each scalar on a line of its own; it still counts them together in `customAttributeBytes`
(`document_memory.cpp`).

See also: [Data Model](../data_model.md#named-scalars),
[Named Scalars](../history/scalar_fields.md) (the model this extends),
[CGAL Point Set Processing](../history/cgal_point_set_processing.md) (`cluster`, `plane`).

## 1. Decisions (2026-12-03)

Settled with the maintainer on 2026-12-03:

1. **Stored as float.** The LAS integer fields load as ordinary float scalars, not as a kind of
   their own. Every one is 16 bits or less and a float holds every integer to 2^24 exactly, so
   nothing is lost, at the 4 bytes per point the `int` attribute costs today. LAS saving finds
   each field by name, as it does intensity, and rounds and clamps into the field.
2. **Only labels are categorical.** `classification`, `point_source_id`, `user_data` and `flags`
   are labels; `return_number` and `number_of_returns` are small counts, ordinal, for which a ramp
   is right; `near_infrared` is a measured channel, continuous like intensity. Of the filters'
   outputs, `chart_index`, `abstract_domain_index`, `loop_index` and `rim_index` are labels.
3. **The flag comes from the manifest, the loader, and one filter.** A filter's manifest flags
   what it writes, a loader flags the fields it knows, and ***Convert Scalar*** (new,
   `filter_colorproc`: `element`, `name`, `to` = `categorical` or `continuous`) sets it either
   way. A filter, not a panel switch, because the flag decides which filters run: it must be an
   undo step, a script line and reachable from Python, as *Set Current*, *Rename* and *Remove
   Scalar* are. The layer panel's scalar row offers it in a context menu that runs the filter.
   It covers what the manifest and the loader cannot know: another tool's PLY, whose `uchar`
   property is as likely a count as a label; labels the user computes with an expression
   (`rint((z - zmin) / 0.5)`); and the cast of point 4.
4. **Refused by default.** A filter that reads the current scalar refuses a categorical one
   unless its manifest says it takes labels, and the message names the way out: "'classification'
   is categorical; *Convert Scalar* to continuous first." The other way out needs no code: *Compute
   … Scalar by Expression* with `classification` and a name makes a continuous copy, since an
   expression's output is not flagged. A per-run override parameter on each refusing filter is not
   added, for the reason decision 4 did not add *Store As*.

## 2. Where the flag comes from

| source | scalars | mechanism | evidence |
| --- | --- | --- | --- |
| LAS loader | `classification`, `point_source_id`, `user_data`, `flags` (categorical); `return_number`, `number_of_returns`, `near_infrared` (continuous) | the loader, as it names `intensity` | `kIntFields` in `lasplugin.cpp` (`int` attributes today) |
| `compute_chart_segmentation_geogram` | `chart_index` (face) | manifest | `scalarOutputs` |
| `parametrize_by_abstract_domain` | `abstract_domain_index` (vertex and face) | manifest | `scalarOutputs` |
| `create_handle_and_tunnel_loops` | `loop_index` (edge), on the layer it creates | `nameCurrent` with the flag | `meshingfilterplugin.cpp` |
| `create_polyline_from_boundary_rims_trueform` | `rim_index` (edge), on the layer it creates | `nameCurrent` with the flag | `trueformfilterplugin.cpp` |
| `compute_point_cloud_clusters_cgal` | `cluster` (vertex) | manifest | `scalarOutputs` (added 2026-12-04, after this table) |
| `compute_point_cloud_planes_by_efficient_ransac_cgal` | `plane` (vertex; -1 for none) | manifest | `scalarOutputs` (added 2026-12-05) |
| PLY written by MeshLab | any | header comment `categorical_vertex_scalar <name>` (face, edge), both ways | as the current scalar's name (stage 3) |
| another tool's file, an expression | any | *Convert Scalar* | — |

The manifest form: `"scalarOutputs": { "face": { "name": "chart_index", "categorical": true } }`.
`shape_index` (a curvature measure) and `voronoi_region_area` are continuous despite their names.

## 3. What each scalar reader does with a label

The 36 filters whose manifest requires a scalar (`requireVertexQuality`, `requireFaceQuality`,
`requireEdgeQuality`) or declares a rule in `scalarOutputs` other than a plain name, measured
2026-12-03:

| verdict | filters | why |
| --- | --- | --- |
| accept (3) | `set_current_scalar`, `rename_scalar`, `remove_scalar` | the flag follows the name |
| accept (3) | `compute_vertex_scalar_by_expression`, `_face_`, `_edge_` | read values as numbers; the output is not flagged |
| accept (3) | `select_vertices_by_scalar`, `select_faces_by_scalar`, `remove_vertices_by_scalar` | a range test, exact on integers: `[2, 2]` is class 2 |
| accept (3) | `colorize_vertices_by_scalar`, `colorize_faces_by_scalar`, `colorize_edges_by_scalar` | with the categorical palette instead of the ramp |
| accept (2) | `measure_vertex_scalar_histogram`, `measure_face_scalar_histogram` | one bin per value |
| accept (2) | `flip_edges_by_planarity`, `flip_edges_by_curvature` | `@scratch`: the scalar is put back untouched |
| refuse (9) | `clamp_vertex_scalar`, `clamp_vertex_scalar_gradient`, `normalize_vertex_scalar`, `normalize_face_scalar`, `smooth_vertex_scalar`, `smooth_face_scalar`, `smooth_edge_scalar`, `sharpen_vertex_scalar_by_unsharp_mask`, `smooth_vertex_scalar_by_hessian_energy_libigl` | arithmetic on values |
| refuse (2) | `transfer_scalar_from_vertex_to_face`, `transfer_scalar_from_face_to_vertex` | they average (`quality.h:273`) |
| refuse (5) | `trim_surface_by_scalar_isovalue`, `create_isosurface_from_vertex_scalar`, `create_polyline_from_scalar_isocontour_trueform`, `cut_along_scalar_isocontour_trueform`, `create_reeb_graph_from_vertex_scalar` | an isovalue interpolates between values |
| refuse (2) | `measure_vertex_scalar_statistics`, `measure_face_scalar_statistics` | a mean of labels means nothing; the histogram counts them |
| refuse (2) | `transfer_vertex_attributes_from_another_layer` (under `QualityTransfer`), `transfer_vertex_scalar_by_smooth_interpolation` | interpolate the *source* layer's scalar: the check is on that layer, in the filter |

16 accept + 20 refuse = 36. Three more read the scalar only under an option, which a manifest
cannot declare today, so they check in the filter: `simplify_by_quadric_edge_collapse_vcglib`
(`QualityWeight`), `sample_surface_by_voronoi_relaxation` (`quality_weighted`) and
`transfer_vertex_attributes_from_another_layer_to_texture` (`vertex_quality`): refuse, all three.

A manifest says it takes labels with `"inputRequirements": { "acceptCategoricalScalar": true }`;
without it, `requireVertexQuality` and its kin refuse a categorical current scalar.

## 4. Where the flag must survive

| place | change |
| --- | --- |
| `MeshEntry` | the categorical names per element, beside `currentScalarNames` |
| *Rename*, *Set Current*, *Remove Scalar*, `Aside`, the naming step | the flag follows the name; a filter's new scalar takes its manifest's flag |
| layers a filter creates (`carryNames`) | copies keep the flag (extract, split, merge, the projection and packing filters); the six interpolating samplers and the booleans interpolate, so their copy is not a label: flag dropped, and the load says so. To check per filter when implementing |
| undo (`MeshSnapshot`) | the categorical names by value, like the current names |
| PLY | the header comment of §2, both ways |
| LAS | the four fields flagged on load; saved by name |
| renderer, color bar, histogram | a fixed palette indexed by value, no range; one bin per value |
| layer panel | the row marks a categorical scalar; context menu *Convert Scalar* |
| Python | `scalar_is_categorical(name, element)`; *Convert Scalar* through `apply_filter` |
| tier 1 | `scalarOutputs` objects with `categorical` checked like the other forms |

Open when implementing: the palette (a fixed qualitative one cycled by value, or LAS's own
classification colors for `classification`), and what the color bar shows for hundreds of
distinct values (`point_source_id`).

