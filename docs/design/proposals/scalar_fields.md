# Named Scalars

A layer holds one scalar per vertex, per face and per polyline edge, and nothing says what it
is. Beside it, about a dozen filters and the LAS reader leave *named* float attributes that
the user can see listed but cannot draw, chart, select by, save or reach from Python. This
proposal makes them one thing: **a layer holds any number of named scalars per element kind,
and one of each kind is current.** The current one is what every filter, the renderer and the
histogram already read, so almost none of them change.

Status: **all four stages implemented** (2026-12-02, 2026-12-03), as described in
[Data Model](../data_model.md#named-scalars) and [expressions.md](../../expressions.md#scalars-by-name)
and recorded in §7. Decision 2, integer labels, was refined on 2026-12-03 (§9) and is not
implemented.
The direction (option B of three) and the four decisions at the end were taken on 2026-12-02.

See also: [Data Model](../data_model.md) (the undo attribute layers, custom attributes),
[Adding a Filter](../adding_a_filter.md) (output codes, `requireVertexQuality`),
[Vocabulary](../vocabulary.md) (`scalar` user-facing, `quality` in code),
[Rendering](../rendering.md) (the scalar color sources), [expressions.md](../../expressions.md).

## 1. What there is today (measured 2026-12-02)

**The scalar.** `VCGVertex`, `VCGFace` and `VCGEdge` each carry one float, `Q()`. A filter
declares writing it with `VQ`, `FQ` or `EQ` in `outputModifies` and reading it with
`requireVertexQuality`, `requireFaceQuality` or `requireEdgeQuality`:

| | filters |
| --- | --- |
| declare writing the scalar (53 element codes: 38 `VQ`, 13 `FQ`, 2 `EQ`) | 49 |
| declare reading it | 24 |
| of which both (an edit in place, or a transfer) | 11 |
| **declare either** | **62** |

Code read for this proposal finds 21 more that write or read it without declaring it (§4.3,
§4.4), and two to verify. Undo stores the scalar cheaply, as an attribute layer of its own
(`MeshAttributeLayer::vertexScalars`, `faceScalars`, `edgeScalars`, moved by `scalarRevision`).
The renderer colors by it (`FillColorSource::PerVertexQuality` and its kin), the histogram
charts it, the PBR material reads it as occlusion, PLY saves it as `quality`, Python reads it
with `vertex_scalar_array()`. Nothing records its name, what wrote it, or its unit.

**Named attributes.** vcglib's named per-element attributes (`Allocator::AddPerVertexAttribute`
and kin). 17 filters declare leaving one (`VA`, `FA`, `EA`), 11 of them without writing the
scalar; the LAS reader leaves nine. The layer panel lists the float ones by name
(`collectCustomAttributes`, `layerwidget.cpp`). Expressions bind them by name
(`expressionfilterplugin.cpp`, `attributeNamesOfType`). Nothing else reads them: not the
renderer, the histogram, the select-by-scalar filters, PLY (whose vcglib reader and writer
support them, `PlyInfo::AddPerVertexFloatAttribute`, but MeshLab never asks), nor Python. They
travel inside the undo geometry copy, keyed by `materialRevision`, so a filter that leaves
one pays for a full copy of the mesh in history.

**Example.** *Compute Curvature (Discrete)* computes mean and Gaussian curvature into the
attributes `KH` and `KG`, copies the one the user chose into the scalar, and calls
`markMeshGeometryChanged`. The user is left with an unnamed scalar and two names they cannot
use except by writing `q = KH` into an expression.

## 2. The model

- **A layer holds named scalars per element kind** (vertex, face, edge): float arrays, each
  with a name that is a valid expression identifier (§6).
- **One per kind is current.** Its values are `Q()` and its name is on the layer
  (`MeshEntry::currentScalarNames`). The other scalars of that kind are vcglib named float
  attributes, as custom attributes are today. A name is stored once: the current one is
  never also an attribute, so a scalar costs one float per element, wherever it lives.
- **Readers do not change.** A filter that reads the scalar reads the current one, `Q()`,
  as now; `requireVertexQuality` keeps meaning "has a current vertex scalar", and
  `IOM_VERTQUALITY` keeps saying so.
- **Writers do not change either; the framework names what they wrote.** A filter declares
  the name of what it writes in its manifest (§3). After a successful run, for each kind the
  run wrote, the framework stores the previous current scalar under its own name (unless the
  run wrote that same name, which then replaces it) and makes the new one current, under the
  declared name. This is a post-run step like `keepPolygonsWhole` and the selection-scope
  guard, in `MeshFilterPluginManager::runFilter`.
- **Making another scalar current is a swap**: `Q()` goes into an attribute under the current
  name, the chosen attribute into `Q()`, and the attribute is removed. It is a filter,
  *Set Current Scalar*, so that it lands in undo and in the script history like every other
  change; *Rename Scalar* and *Remove Scalar* go with it (§5).
- **Undo:** the scalar attribute layer becomes "the current values, plus every named float
  scalar, plus the current names", captured relative to the geometry copy as now (an array
  equal to the copy's is not stored). A filter that leaves a named scalar then moves
  `scalarRevision`, not `materialRevision`, and no longer costs a mesh copy.
- **What a scalar knows about itself** stays small: its name, and the filter and parameters
  that wrote it, read from the undo step that did. A unit is not stored; a name like
  `geodesic_distance` says enough, and the color map range, today sampled per layer and
  element (`m_sampledQualityRanges`), is kept per name instead, so switching back to a scalar
  brings back its range.

Point attributes (`Point3f`: `BentNormal`, the custom point attributes), the principal
curvature directions (OCF components, not named attributes), color attributes and integer
attributes (decision 2) are outside this proposal.

## 3. The manifest field

```json
"scalarOutputs": { "vertex": "geodesic_distance" }
```

One entry per element kind the filter writes, matching its `VQ`, `FQ` and `EQ` codes. The value
is one of:

| value | meaning | used by |
| --- | --- | --- |
| a name | a new quantity, stored under that name and made current | 31 filters |
| `{ "parameter": "CurvatureType", "names": { "mean": "mean_curvature", ... } }` | the name follows an enum parameter; every option is listed | 10 of the 31 |
| `"@current"` | an edit in place: the current scalar keeps its name | 9 |
| `"@vertex"`, `"@face"` | a transfer: takes the name of that kind's current scalar | 2 |
| `"@source"` | a transfer from another layer: takes the name of that layer's current scalar | 1, and 8 that create layers (§4.4) |
| `"@scratch"` | the algorithm uses `Q()` as working storage: the framework saves the current scalar before the run and puts it back after | 2 |
| `"@parameter:name"` | the user names it, in the filter's `name` parameter | 3 |

A filter that also leaves secondary scalars which should not become current lists them in
`"scalarExtras"` (`KH`, `KG`, `outlierScore`, §4.5). A filter whose output name depends on
more than one parameter returns it at run time (`MeshFilterRunResult::scalarNames`), which
overrides the manifest. One filter needs this today (`transfer_vertex_attributes_from_another_layer`,
two booleans).

Tier 1 checks it (`tests/test_filter_descriptors.cpp`): every `VQ`/`FQ`/`EQ` has an entry, every
enum option a name, every name is a valid identifier and no expression variable.

## 4. Mapping tables

Evidence is the manifest (`plugins/*/filters.json`: `outputModifies`, `inputRequirements`,
the enum options) unless a source line is given. Names are proposals; decision 4 bears on the
ones shared across backends.

### 4.1 Declared writers: 49 filters

**New quantities (31).**

| filter | kind | what it writes | proposed name |
| --- | --- | --- | --- |
| `compute_vertex_scalar_from_camera` | V | view depth and/or facing (`depth`, `facing` booleans, `camerafilterplugin.cpp:335`) | `camera_view` |
| `compute_curvature_discrete` | V | by `CurvatureType`: mean, gaussian, rms, abs | `mean_curvature`, `gaussian_curvature`, `rms_curvature`, `absolute_curvature`; extras `KH`, `KG` renamed to the first two (§4.5) |
| `compute_face_scalar_from_geometry` | F | by `metric` | `area_max_side`, `normalized_radius_ratio`, `mean_ratio`, `area`, `polygonal_planarity_max`, `polygonal_planarity_relative` |
| `compute_uv_distortion` | F | by `metric` | `uv_angle_distortion`, `uv_area_distortion`, `uv_edge_distortion`, `uv_l2_stretch`, `uv_linf_stretch`, `uv_quasi_conformal_distortion`, `uv_scaling`, `texel_density` |
| `compute_obscurance` | V F | volumetric obscurance | `obscurance` |
| `compute_mesh_ambient_occlusion` | V F | ambient visibility, 0 to 1 | `ambient_occlusion` (`BentNormal` stays a point attribute) |
| `compute_point_cloud_ambient_occlusion` | V | ambient visibility against an occluder | `ambient_occlusion` (`BentNormal` stays) |
| `compute_shape_diameter_function` | V F | SDF | `shape_diameter` |
| `compute_geodesic_distance_from_border` | V | distance from the border | `border_distance` |
| `compute_geodesic_distance_from_point` | V | distance from a point | `geodesic_distance_from_point` |
| `compute_geodesic_distance_from_selection_vcglib` | V | distance from the selection | `geodesic_distance` |
| `compute_heat_geodesic_distance_from_selection_vcglib` | V | the same, heat method | `geodesic_distance` |
| `compute_exact_geodesic_distance_from_selection_libigl` | V | the same, exact | `geodesic_distance` |
| `compute_heat_geodesic_distance_from_selection_libigl` | V | the same, heat method | `geodesic_distance` |
| `compute_geodesic_distance_from_selection_trueform` | V | the same | `geodesic_distance` |
| `compute_chart_segmentation_geogram` | F | chart index (an integer) | `chart_index` |
| `compute_gaussian_curvature_libigl` | V | *integrated* Gaussian curvature, not pointwise | `integrated_gaussian_curvature` |
| `compute_principal_curvature_directions_libigl` | V | by `quality_mapping`: mean, gaussian, min, max | `mean_curvature`, `gaussian_curvature`, `min_curvature`, `max_curvature` |
| `compute_principal_curvature_directions_vcglib` | V | by `CurvColorMethod`: mean, gaussian, min, max, shape, curvedness, none | `mean_curvature`, `gaussian_curvature`, `min_curvature`, `max_curvature`, `shape_index`, `curvedness`; `none` writes nothing (today a constant 0, `meshingfilterplugin.cpp:1878`) |
| `compute_curvature_apss` | V | by `CurvatureType`: mean, gauss, k1, k2 (ordered by magnitude, `implicits.h:153`), approx_mean | `mean_curvature`, `gaussian_curvature`, `max_magnitude_curvature`, `min_magnitude_curvature`, `approximate_mean_curvature` |
| `compute_curvature_rimls` | V | by `CurvatureType`: mean, gauss, k1, k2 | as APSS, less the last |
| `compute_curvature_trueform` | V | by `measure`: mean, gaussian, min, max, shape_index | `mean_curvature`, `gaussian_curvature`, `min_curvature`, `max_curvature`, `shape_index` |
| `compute_generalized_winding_number_libigl` | V | winding number of another layer | `winding_number` |
| `compute_vertex_scalar_from_raster_coverage` | V | how many rasters see each vertex | `raster_coverage` |
| `compute_face_scalar_from_rasters` | F | by `measure`: count, bestResolution, bestAngle, textureToPhotoRatio | `raster_count`, `raster_best_resolution`, `raster_best_angle`, `texture_to_photo_ratio` |
| `parametrize_by_abstract_domain` | V F | F: the sub-domain index (`isoparamfilterplugin.cpp:804`); V: declared and masked (`:819`) but no write found in the plugin's own code | F `abstract_domain_index`; V to verify in `upstream/` |
| `compute_distance_from_reference_mesh` | V | distance to another layer | `distance_to_reference` |
| `colorize_vertices_by_disk_distance` | V | distance from point-cloud disks (`samplingfilterplugin.cpp:1445`) | `disk_distance` |
| `compute_signed_distance_to_mesh_trueform` | V | signed distance to another layer | `signed_distance_to_reference` |
| `compute_face_quality_trueform` | F | by `measure`: quality, min_angle, max_angle, aspect_ratio | `triangle_quality`, `min_angle`, `max_angle`, `aspect_ratio` |
| `compute_harmonic_scalar_field` | V | harmonic field | `harmonic_field` (its `harmonic` attribute, `unsharpfilterplugin.cpp:664`, is a `FieldScalar` that undo does not copy; to verify whether it should outlive the run) |

**Edits in place, `@current` (9):** `clamp_vertex_scalar`, `normalize_vertex_scalar`,
`normalize_face_scalar`, `clamp_vertex_scalar_gradient`, `smooth_vertex_scalar_by_hessian_energy_libigl`,
`smooth_vertex_scalar`, `smooth_face_scalar`, `smooth_edge_scalar`,
`sharpen_vertex_scalar_by_unsharp_mask`. Each also declares reading the scalar.

**Transfers (4):** `transfer_scalar_from_vertex_to_face` (`@vertex`),
`transfer_scalar_from_face_to_vertex` (`@face`), `transfer_vertex_scalar_by_smooth_interpolation`
(`@source`), `transfer_vertex_attributes_from_another_layer` (at run time: the source's name
under `QualityTransfer`, `transfer_distance` under `QualityDistance`).

**Scratch, `@scratch` (2):** `flip_edges_by_curvature` leaves the curvature its flip metric
needed (`curvedgeflip.h:257`; the selected-faces path already puts the border back,
`trioptimizefilterplugin.cpp:303`, 323); `flip_edges_by_planarity` leaves valences under
`planartype = topology` (`tri_edge_flip.h:479`). A remeshing filter should not replace the
user's scalar; the framework restores it, and the two stop declaring `VQ`.

**Named by the user, `@parameter:name` (3):** `compute_vertex_scalar_by_expression`,
`compute_face_scalar_by_expression`, `compute_edge_scalar_by_expression` gain a `name`
parameter, empty by default, meaning the current scalar (today's behaviour).

31 + 9 + 4 + 2 + 3 = **49**.

### 4.2 Declared readers only: 13 filters

Read the current scalar; **no change**: `colorize_vertices_by_scalar`, `colorize_faces_by_scalar`,
`colorize_edges_by_scalar`, `measure_vertex_scalar_statistics`, `measure_face_scalar_statistics`,
`measure_vertex_scalar_histogram`, `measure_face_scalar_histogram`, `select_vertices_by_scalar`,
`select_faces_by_scalar`, `remove_vertices_by_scalar`, `trim_surface_by_scalar_isovalue`,
`create_isosurface_from_vertex_scalar`, `create_reeb_graph_from_vertex_scalar`. The measure
filters name the scalar in what they report.

49 writers + 13 readers only = the **62** filters that declare either.

### 4.3 Undeclared, on the current layer: 6 filters and the expression binder

Descriptor errors whatever this proposal decides; fixed in its stage 2.

| filter | finding | evidence | fix |
| --- | --- | --- | --- |
| `sample_surface_by_voronoi_relaxation` | writes the current layer's vertex scalar by `scalarField`, and reads it under `distanceType = quality_weighted`; declares neither (`outputModifies` empty) | `voronoifilterplugin.cpp:181`, 314 | `VQ`, names `voronoi_seed_distance`, `voronoi_border_distance`, `voronoi_region_area` |
| `colorize_vertices_by_voronoi_regions` | writes the vertex scalar, declares only `VC` | `samplingfilterplugin.cpp:1419` | `VQ`, `voronoi_seed_distance` |
| `simplify_by_quadric_edge_collapse_vcglib` | reads the scalar as a weight under `QualityWeight` | `meshingfilterplugin.cpp:1123` | declare the read |
| `create_polyline_from_scalar_isocontour_trueform` | reads the vertex scalar (manifest description); no requirement declared | manifest | `requireVertexQuality` |
| `cut_along_scalar_isocontour_trueform` | the same | manifest | `requireVertexQuality` |
| `transfer_vertex_attributes_from_another_layer_to_texture` | reads the source's scalar under `AttributeEnum = vertex_quality` | manifest | none needed (another layer); the texture keeps no name |
| expression filters | bind `q`, `fq`, `eq` and every named attribute through one binder | `expressionfilterplugin.cpp:232`-293 | bind the current scalar under its name too, so `geodesic_distance` and `q` both work |

### 4.4 Undeclared, on layers the filter creates: 17 filters

Two of them, the isosurface and the Reeb graph, are also declared readers (§4.2); 15 are not
counted elsewhere, which with the 6 of §4.3 makes the 21 of §1.

Output codes describe the current layer only, so these are not errors; a created layer's
scalar just needs a name at creation.

| filter | what the new layer's scalar holds | evidence | name |
| --- | --- | --- | --- |
| `measure_hausdorff_distance` | distance of each sample | `samplingfilterplugin.cpp:252`, 371 | `hausdorff_distance` |
| `sample_mesh_elements`, `sample_surface_by_monte_carlo`, `sample_surface_by_stratified_triangles`, `sample_vertices_by_clustering`, `sample_surface_by_poisson_disk`, `simplify_point_cloud` (6) | the source's current scalar, interpolated (`BaseSampler`, `:93`) | `samplingfilterplugin.cpp:639`, 714, 754, 818, 840, 951 | `@source` |
| `reconstruct_surface_by_screened_poisson` | sample density | `poissonrecon_adapter.cpp:31`, `poissonrecon_backend.cpp:545` | `density` |
| `reconstruct_surface_by_alpha_shape` | facet circumradius | `cgalfilterplugin.cpp:344` | `circumradius` (face) |
| `create_isosurface_from_vertex_scalar` | the iso value, a constant | `poissonrecon_backend.cpp:1298` | stop writing it |
| `create_reeb_graph_from_vertex_scalar` | the source scalar at each node | `meshingfilterplugin.cpp:2311` | `@source` |
| `create_handle_and_tunnel_loops` | loop index per edge | `meshingfilterplugin.cpp:2396` | `loop_index` (edge) |
| `create_polyline_from_uv_seams` | seam discrepancy per edge | `meshingfilterplugin.cpp:2541` | `seam_discrepancy` (edge) |
| `mesh_union_geogram`, `mesh_intersection_geogram`, `mesh_difference_geogram`, `mesh_symmetric_difference_geogram` (4) | both inputs' scalars, carried across | `geogrambooleans.cpp:190`, 210 | `@source`; inputs with different names to verify |

`sample_volume` and `create_voronoi_scaffolding` color their new layers through
`PerVertexQualityRamp` (`voronoifilterplugin.cpp:438`, 456, 576): what they leave in the scalar is
to verify. `filter_plymc` writes `Q()` only on a temporary mesh (`plymcfilterplugin.cpp:178`):
no change.

### 4.5 Named attributes: what becomes of them

| producer | attributes | type | becomes |
| --- | --- | --- | --- |
| `compute_curvature_discrete` | `KH`, `KG` | float | scalars `mean_curvature`, `gaussian_curvature` (`scalarExtras`) |
| `select_outliers` | `outlierScore` | float | scalar `outlier_score` (`scalarExtras`: a selection filter does not change what is drawn) |
| `estimate_radius_from_density` | `radius` | float | scalar `radius`; `mlsfilterplugin.cpp:319` reads it back by that name |
| `compute_harmonic_scalar_field` | `harmonic` | `FieldScalar` | see 4.1 |
| `define_custom_vertex_scalar_attribute`, `_face_`, `_edge_` (3) | user-named | float | retired: *Compute … Scalar by Expression* with a `name` does the same |
| `define_custom_vertex_point_attribute`, `_face_`, `_edge_` (3) | user-named | `Point3f` | unchanged |
| `compute_mesh_ambient_occlusion`, `compute_point_cloud_ambient_occlusion` | `BentNormal` | `Point3f` | unchanged |
| 5 curvature-direction filters: libigl, vcglib, TextureSignalProcessing per face, and the two transfers | principal directions | OCF components | unchanged: not named attributes |
| LAS reader | `scan_angle`, `gps_time` | float | scalars, under the same names |
| LAS reader | `classification`, `return_number`, `number_of_returns`, `user_data`, `point_source_id`, `near_infrared`, `flags` | int | decision 2 |

The 17 attribute-declaring filters: discrete curvature, the 5 curvature-direction filters, the 2
ambient occlusions, the 6 define-custom, `estimate_radius_from_density`, `select_outliers` and
`compute_harmonic_scalar_field`: 1 + 5 + 2 + 6 + 3 = 17.

### 4.6 Everything else that touches the scalar

| consumer | today | change |
| --- | --- | --- |
| `MeshEntry` | `ioMask` bits say a scalar exists | `currentScalarNames` |
| undo (`MeshAttributeLayer`, `document_undo_types.h:196`) | current values only; named attributes in the geometry copy | named float scalars and current names join the scalar layer |
| `deepCopyMesh` (`document_internal.cpp:442`) | copies named float, `Point3f`, int attributes | unchanged |
| renderer (`FillColorSource::PerVertexQuality` and kin, the PBR material's scalar slot) | reads `Q()` | none; the color bar and the range are keyed by name |
| histogram, color map range | per layer and element (`m_sampledQualityRanges`) | per name; title is the name |
| layer panel (`collectCustomAttributes`, `layerwidget.cpp:327`) | lists float attribute names as `S[...]` | a *Scalars* row per kind, the current one marked; click runs *Set Current Scalar* |
| PLY (`io_vcg`) | `quality` ↔ `Q()` | `quality` ↔ the current scalar, named `quality` on load; other float properties ↔ named scalars, through vcglib's `PlyInfo::AddPerVertexFloatAttribute` and `AddPerFaceFloatAttribute`, both ways |
| LAS | intensity → `Q()` | named `intensity` |
| E57 | intensity → `Q()` (`e57importplugin.cpp:312`, 508) | named `intensity` |
| USD | writes `Q()` as `primvars:scalar` (`usdplugin.cpp:1202`) | writes every vertex scalar as `primvars:<name>` |
| Python (`pymesh.cpp:287`) | `vertex_scalar_array()` | `vertex_scalar_array(name="")`, `face_scalar_array`, `edge_scalar_array`, `scalar_names(element)`, `current_scalar_name(element)`; *Set Current Scalar* through `apply_filter` |
| memory accounting | named attributes counted in the geometry | each scalar a line |

## 5. New and retired filters

| filter | | category |
| --- | --- | --- |
| *Set Current Scalar* (`set_current_scalar`, `element`, `name`) | new | `Attribute/Scalar` |
| *Rename Scalar* (`rename_scalar`) | new; `Rename` is approved for labels, extended to scalars | `Attribute/Scalar` |
| *Remove Scalar* (`remove_scalar`) | new | `Attribute/Scalar` |
| *Define Custom Vertex/Face/Edge Scalar Attribute* | retired (3), into *Compute … Scalar by Expression* with `name`; Python names change outright, without aliases | — |

Three new, three retired.

## 6. Names

Lowercase `snake_case`, a valid expression identifier, and not an expression variable
(`q`, `fi`, `x`, …; [expressions.md](../../expressions.md)): a name is bound in expressions as
it is. One quantity has one name whichever filter computes it, so `geodesic_distance` from
vcglib replaces `geodesic_distance` from libigl (decision 4). A name says what the value is,
not which element holds it: the kind is already the row it sits in.

## 7. Staging

1. **Model and framework.** `currentScalarNames`, the post-run naming step and `@scratch`, the
   undo layer, *Set Current*, *Rename*, *Remove Scalar*, the panel row, the histogram title and
   per-name range, the tier-1 rule. Filters without `scalarOutputs` keep working: their output
   is named after the filter until stage 2 names it.
2. **Manifests.** `scalarOutputs` on the 49 writers, the 15 creating filters, and the fixes of
   §4.3.
3. **I/O and Python.** PLY both ways, LAS, E57, USD names; the Python accessors.
4. **Expressions.** The current scalar bound under its name, the `name` parameter, the three
   *Define Custom … Scalar Attribute* filters retired.

**Stage 1 as built** (2026-12-02), where it settles or departs from the text above:

- `@current` means "the framework leaves the names as the run left them". That covers an edit in
  place and also *Set Current*, *Rename* and *Remove Scalar*, which declare it on all three
  kinds because they set names themselves.
- A current scalar nobody named reads as `quality` (an empty `currentScalarNames` entry), so a
  loader or a filter that creates a layer needs no change.
- The two edge-flip filters declare `@scratch` and no longer `VQ`; the curvature flip's own
  restore of the selection border's scalar is gone, since the framework puts back all of it.
- The panel row is one row per scalar; a double-click, not a click, runs *Set Current
  Scalar*, as a click selects the layer.
- "The color map range per name" is the *fixed* range: the sampled one is recomputed from the
  values, which a swap brings back anyway. It is kept per view for the session.
- Not in stage 1: `@source`, `@parameter:name`, `scalarExtras` and the run-time
  `MeshFilterRunResult::scalarNames` (stages 2 and 4), the categorical flag of decision 2, and a
  check that a declared name is no expression variable.

**Stage 2, first part, as built** (2026-12-03): the 31 new quantities of §4.1 and
`colorize_vertices_by_voronoi_regions` of §4.3 name what they write, and tier 1 fails any
`VQ`, `FQ` or `EQ` without a name (`scalarWritersNameWhatTheyWrite`), but for a pending table
of the two transfers below. Where it settles or departs from §4:

- A parameter table can follow a bool, keyed `"true"` and `"false"`, and an option can map to
  `@current`, "writes nothing to this element". So `compute_distance_from_reference_mesh`
  (`SignedDist`) and `compute_signed_distance_to_mesh_trueform` (`unsigned`) give
  `signed_distance_to_reference` or `distance_to_reference` (decision 4: one quantity, one
  name), `colorize_vertices_by_voronoi_regions` (`backward`) gives `voronoi_seed_distance` or
  `voronoi_border_distance`, and `CurvColorMethod = none` no longer writes a constant 0 and
  leaves the scalar alone.
- APSS and RIMLS order `k1` and `k2` by magnitude, not by value (`implicits.h:153`), so they
  are `max_magnitude_curvature` and `min_magnitude_curvature`, not the `max_curvature` and
  `min_curvature` of the other backends.
- `scalarExtras` is not needed for the discrete curvature: the filter stores the curvature not
  chosen as `mean_curvature` or `gaussian_curvature` itself and drops VCGLib's `KH` and `KG`. A
  scalar the run stored under the previous scalar's name wins over the copy set aside.
- `compute_harmonic_scalar_field` solves into an unnamed, freed attribute: the `harmonic`
  attribute is gone, and the filter marks a scalar change, not a geometry one.
- `parametrize_by_abstract_domain` writes the domain index on vertices too
  (`iso_parametrization.h:1869`, `CopyParametrization`): both are `abstract_domain_index`.
- Left for the second part: `transfer_vertex_scalar_by_smooth_interpolation` (`@source`) and
  `transfer_vertex_attributes_from_another_layer` (two booleans), the pending table;
  `sample_surface_by_voronoi_relaxation`, which writes its source layer's scalar but, being a
  `NewMeshes` filter, may declare no output code (`checkCodes`), so it goes with the
  layer-creating filters of §4.4; the rest of §4.3 and §4.4, `outlierScore`, and
  `@parameter:name`.

**Stage 2, second part, as built** (2026-12-03): every scalar a filter writes or creates has a
name, and the pending table is gone. Where it settles or departs from §3 and §4:

- `@source` is not a manifest rule. A layer a filter *creates* has no scalar to keep, so the
  framework has nothing to do there: the filter names it right after `addMesh`, with
  `MeshScalars::nameCurrent` for its own quantity or `MeshScalars::carryNames` for its
  sources' values (several sources that disagree leave it unnamed, `quality`). A transfer onto
  the current layer declares `@result` and returns the name in
  `MeshFilterRunResult::scalarNames`.
- `@parameter:<id>` names the scalar after a string parameter; an empty value is `@current`,
  and the name is checked (an identifier, not a non-scalar attribute) before the run. The three
  expression filters have a `name` parameter now, ahead of stage 4.
- A `NewMeshes` filter may declare a scalar code it names (`checkCodes`), for
  `sample_surface_by_voronoi_relaxation`, which writes its source layer's scalar:
  `voronoi_seed_distance`, `voronoi_border_distance` or `voronoi_region_area`.
- The isosurface keeps writing the level, named after the source's scalar, as the TrueForm
  isocontours are, rather than writing nothing (§4.4).

| filter | name | evidence |
| --- | --- | --- |
| `transfer_vertex_attributes_from_another_layer` | `@result`: the source's name with `QualityTransfer`, else `transfer_distance` with `QualityDistance` | `samplingfilterplugin.cpp`, `QualityTransfer` written after the distance in `LocalRedetailSampler::AddVert` |
| `transfer_vertex_scalar_by_smooth_interpolation` | `@result`: the source's name | `poissonrecon_backend.cpp`, `runScalarTransferFilter` |
| `compute_vertex_scalar_by_expression`, `_face_`, `_edge_` (3) | `@parameter:name` | manifest |
| 5 of the 6 sampling filters of §4.4 (not the clustering, below) and the Poisson-disk Monte Carlo layer | the source's (`carryNames` in `addDerivedMesh`) | `BaseSampler` interpolates `Q()` |
| `measure_hausdorff_distance` (2 layers) | `hausdorff_distance` | `HausdorffSampler` |
| `reconstruct_surface_by_screened_poisson`, `reconstruct_surface_by_smooth_signed_distance` | `density` | `appendToMesh` writes the density; SSD was missing from §4.4 |
| `create_isosurface_from_vertex_scalar` | the source's | the level |
| `reconstruct_surface_by_alpha_shape` | `circumradius` (face) | `cgalfilterplugin.cpp` |
| `create_reeb_graph_from_vertex_scalar` | the source's | a node holds the function's value |
| `create_handle_and_tunnel_loops` | `loop_index` (edge) | `loops.edge[e].Q() = li + 1` |
| `create_polyline_from_uv_seams` | `seam_discrepancy` (edge) | `withValues` |
| `create_polyline_from_scalar_isocontour_trueform` | the source's vertex scalar, on edges | each edge holds its level |
| `create_polyline_from_boundary_rims_trueform` | `rim_index` (edge) | missing from §4.4 |
| the 4 Geogram booleans | the operands' (`carryNames`: unnamed when they disagree) | `transferAttributes` |
| `sample_volume`, `create_voronoi_scaffolding` | `distance_to_surface` on the volume samples, the source's on the surface samples | `voronoi_volume_sampling.h`: `Q() = fabs(d)`; `MeshSampler` interpolates and `ImportData` copies |
| `parametrize_by_cylindrical_projection`, `pack_texture_images`, `parametrize_surface_along_polyline_local_flattening`, `extract_selected_faces`, `extract_selected_vertices`, `split_into_connected_components`, `merge_visible_layers` | the source's (`carryNames`) | copies of the source's elements; missing from §4.4 |
| `select_outliers` | `outlier_score`, stored, not current; replaces the values when it is current | VCGLib's `outlierScore`, moved |

Found on the way, and fixed:

- `transfer_vertex_attributes_from_another_layer` stored the distance (`QualityDistance`) only
  when sampling vertices; on the default surface path the scalar kept its old values. Asking
  for the distance alone was also refused ("enable at least one attribute transfer option").
- `sample_vertices_by_clustering` and `simplify_by_vertex_clustering` copied the source's
  scalar bits into the new layer's mask, but VCGLib's clustering cells keep no scalar: the
  layer held zeros, which `carryNames` would have named after the source. The bits are
  cleared.

Left as they are: `sample_volume`'s Poisson-filtered seed layer, whose `Q()` is VCGLib's
working sum (`voronoi_volume_sampling.h:345`, 389), stays unnamed; the quadric simplification's
read under `QualityWeight` cannot be declared, since `requireVertexQuality` would refuse a
mesh without a scalar when the option is off; `SaveBarycentric`'s `NearestFaceIndex` and
`NearestVertexIndex` float attributes are scalars by type but are not snake_case and are not
in §4.5. The two TrueForm isocontour filters require a vertex scalar (§4.3).

**Stage 3 as built** (2026-12-03): files and Python reach every scalar by name, as
[Data Model](../data_model.md#named-scalars) describes. Where it settles or departs from §4.6:

- PLY names the current scalar in a header comment (`comment current_vertex_scalar <name>`),
  for which VCGLib's `PlyInfo` gained `comments`, written by `ExporterPLY`. Its values stay in
  `quality`, so other tools still read them. A stored scalar whose name VCGLib reads into a
  standard field, `quality` above all (a scalar the run kept under the default name), is
  written as `scalar_<name>`.
- PLY reads *every* numeric property VCGLib leaves alone, not only float ones: other tools'
  files carry a return count as `uchar`, a simulation's field as `double`, a segment label as
  `uint`. VCGLib's importer could not: it typed a user attribute by the file's type, so a
  descriptor reading `double` into a float attribute wrote 8 bytes from a 4-byte value. It now
  types it by the memory type, which plylib converts to.
- Stored edge scalars are not written to PLY (no edge properties in `PlyInfo`), nor face
  scalars to USD; USD is not read back. Decision 2 is left for later: the LAS integer fields
  are still integer attributes.
- The save mask governs only the current scalar; stored ones are always written, in every
  format.
- LAS and E57 find their fields by name, so the current scalar is written as intensity only
  when no scalar is called that. Before, making `gps_time` current to look at it wrote GPS time
  as intensity and left the GPS field out.

Found on the way, and fixed:

- `ExporterPLY::Save` takes the mesh non-const, so `PlyAttributeHelper` took its loading
  constructor and left the const handles the writer reads null: any save of a named attribute
  through `PlyInfo` dereferenced null, VCGLib's own `trimesh_attribute_ply` sample included
  (SIGSEGV at its save; it runs to the end with the fix).
- VCGLib's ASCII PLY writer printed named float attributes with `%f`, six decimals (2e-8 came
  back 0), and printed the float temporary for two `double` properties; they are written as the
  standard fields are, `%.*g` with the type's digits.
- E57 export failed (`ErrorValueOutOfBounds`) whenever no intensity was 0: libE57Format builds
  the field's prototype with the value 0 and refuses limits that exclude it. The limits are
  widened to hold 0.
- `document.h` declares its signals with `Q_SIGNALS`, so that `io_usd`, built with
  `QT_NO_KEYWORDS` for LightUSD, can include `meshscalars.h`.

**Stage 4 as built** (2026-12-03): an expression reads every scalar by its name, and the
three *Define Custom … Scalar Attribute* filters are gone. Where it settles or departs from §4.3,
§4.5 and §6:

- The binder defines the current scalar's name on the slot of `q`, `fq` or `eq`, in every
  expression filter of that element, not only the scalar ones; the stored scalars were already
  bound with the other attributes. During a run that replaces the scalar, `Q()` still holds the
  one set aside, so `geodesic_distance` reads the input, not the output being written.
- The list of expression variables moved from the plugin to `MeshScalars::isExpressionVariable`,
  and `isValidName` refuses them, so the rule holds wherever a name is given: a manifest's
  `scalarOutputs` (tier 1), a `@parameter` name and *Rename Scalar* before the run, a file's name
  on load. `nameFrom` appends `_` to a variable, so a PLY property `vi` loads as `vi_`. A tier-1
  test (`expressionVariablesCannotNameAScalar`) holds the list to the plugins' `DefineVar` calls.
- The plugin's list lacked the 18 edge variables (`elen`, `eq`, `es` …) and muParser's constants:
  an edge attribute called `elen` replaced the edge length in edge expressions, and an attribute
  called `_pi` made `DefineVar` throw, so every expression filter of that element failed on the
  layer with "an unknown error". Both are in the list now, and the binder also skips names
  longer than muParser's 100-character limit, which threw as well.
- Function names are not reserved: muParser reads a name followed by `(` as the function before
  it looks for a variable, so a scalar called `sum` leaves `sum(1, 2)` alone. `rnd` and
  `randInt`, which the plugin's list held, are names like any other now.
- *Define Custom … Point Attribute* refuses the current scalar's name too: `MeshScalars::store`
  replaces whatever attribute has the name it stores under, so the next swap would have erased
  the point attribute.
- Retiring the scalar filters changes what "define" did: the new scalar is made current, where
  the old filter left the current one alone. *Set Current Scalar* goes back to it.
- `perVertexVariablesReferenceMarkdown` and its three siblings, dead since the descriptors moved
  to JSON (`e17d1686`), are removed.

Each stage is tested in its tier: the descriptor rule in tier 1; the smoke sweep already undoes
and redoes every filter that changes the set of attribute names; behaviour (naming, swapping,
`@scratch` restoring, undo without a geometry copy) in `test_filters.cpp`.

## 8. Decisions (2026-12-02)

1. **Keep, not replace.** A filter that writes a new name keeps the previous current scalar
   under its own name; one that writes the same name replaces it. Keeping costs four bytes per
   element per scalar, 400 MB on a 100-million-point LAS file; replacing would lose work
   silently. *Remove Scalar* and the panel make the cost visible.
2. **Integer labels are scalars.** The seven integer LAS fields, `chart_index`, `loop_index` and
   `abstract_domain_index` become scalars, drawn with a categorical color map chosen by a flag
   on the scalar, rather than a kind of their own. Refined on 2026-12-03 in §9.
3. **The word is "scalar".** The named ones are "scalars", the one filters read "the current
   scalar"; no new term. `vocabulary.md` gains the sense.
4. **Shared names stay shared.** One quantity has one name whichever backend computes it; to
   compare two backends the user renames the first result before running the second. A
   framework-injected *Store As* parameter is not added for now.

## 9. Integer labels (decision 2, refined 2026-12-03)

Not implemented. Settled with the maintainer on 2026-12-03:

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

### 9.1 Where the flag comes from

| source | scalars | mechanism | evidence |
| --- | --- | --- | --- |
| LAS loader | `classification`, `point_source_id`, `user_data`, `flags` (categorical); `return_number`, `number_of_returns`, `near_infrared` (continuous) | the loader, as it names `intensity` | `lasplugin.cpp:46`-53, 308 (`int` attributes today) |
| `compute_chart_segmentation_geogram` | `chart_index` (face) | manifest | `scalarOutputs` |
| `parametrize_by_abstract_domain` | `abstract_domain_index` (vertex and face) | manifest | `scalarOutputs` |
| `create_handle_and_tunnel_loops` | `loop_index` (edge), on the layer it creates | `nameCurrent` with the flag | `meshingfilterplugin.cpp:2415` |
| `create_polyline_from_boundary_rims_trueform` | `rim_index` (edge), on the layer it creates | `nameCurrent` with the flag | `trueformfilterplugin.cpp:1404` |
| PLY written by MeshLab | any | header comment `categorical_vertex_scalar <name>` (face, edge), both ways | as the current scalar's name (stage 3) |
| another tool's file, an expression | any | *Convert Scalar* | — |

The manifest form: `"scalarOutputs": { "face": { "name": "chart_index", "categorical": true } }`.
`shape_index` (a curvature measure) and `voronoi_region_area` are continuous despite their names.

### 9.2 What each scalar reader does with a label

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

### 9.3 Where the flag must survive

| place | change |
| --- | --- |
| `MeshEntry` | the categorical names per element, beside `currentScalarNames` |
| *Rename*, *Set Current*, *Remove Scalar*, `Aside`, the naming step | the flag follows the name; a filter's new scalar takes its manifest's flag |
| layers a filter creates (`carryNames`) | copies keep the flag (extract, split, merge, the projection and packing filters); the six interpolating samplers and the booleans interpolate, so their copy is not a label: flag dropped, and the load says so. To check per filter when implementing |
| undo (`MeshSnapshot`) | the categorical names by value, like the current names |
| PLY | the header comment of 9.1, both ways |
| LAS | the four fields flagged on load; saved by name |
| renderer, color bar, histogram | a fixed palette indexed by value, no range; one bin per value |
| layer panel | the row marks a categorical scalar; context menu *Convert Scalar* |
| Python | `scalar_is_categorical(name, element)`; *Convert Scalar* through `apply_filter` |
| tier 1 | `scalarOutputs` objects with `categorical` checked like the other forms |

Open when implementing: the palette (a fixed qualitative one cycled by value, or LAS's own
classification colors for `classification`), and what the color bar shows for hundreds of
distinct values (`point_source_id`).

