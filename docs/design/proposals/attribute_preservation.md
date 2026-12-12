# Attribute Preservation in Filters That Change Connectivity

**Status: implemented 2026-12-12 (decisions and outcome at the end); the table below is the
measurement before it.** It settles
what a filter that changes a mesh's connectivity does to the attributes it did not compute, how a
descriptor says so, and which of the 54 in-place filters that declare `FV` need to change.

See also: [Adding a Filter](../adding_a_filter.md) (`outputModifies`, `scalarOutputs`),
[Data Model](../data_model.md#named-scalars).

## The question

`outputModifies` lists codes (`FV`, `VC`, `VQ`, `WT`, …) with no stated rule for an attribute a
filter neither computes nor keeps. The framework reads the codes as **"this filter writes this
data as its result"**:

| Codes | Consumer | Meaning it relies on |
|---|---|---|
| all | the panel's "Modifies:" line, the info dialog, `describe_filter` (MCP), the Python docs | a promise to the reader |
| `VQ` `FQ` `EQ` | scalar naming (`meshfilterpluginmanager.cpp`) | a new scalar is written to `Q()`: name it, set the old one aside |
| `VS` `FS` `ES` `FES` | the "Selection now contains …" report | the filter sets a selection |
| `FV` `FP` | the polygon-count refresh | connectivity changed |

Nothing says "carried along" or "thrown away", and the manifests disagree on how to read the
silence. Of the 54 in-place filters that declare `FV`, 39 declare nothing beyond `FV VG VN FN`;
*Remesh by Intrinsic Delaunay Sampling (ReMatching)* declared everything it carries and drops,
which put a carried scalar through the naming meant for a new one and stretched the panel's
"Modifies:" line to 204 characters.

## Proposed definitions

After a filter that changes connectivity, every attribute the layer had is in exactly one state:

| State | Meaning | Declared by |
|---|---|---|
| **Computed** | the filter's result | `outputModifies`, as today |
| **Kept** | surviving elements hold the values they had | nothing: the default |
| **Carried** | new elements get values derived from the input: copied or interpolated | nothing: the default |
| **Dropped** | the layer no longer has the attribute: flag cleared, OCF storage disabled, stored scalar removed | a new `outputDrops` |
| **Junk** | the layer still claims the attribute, but its values are not derived from the input | **forbidden** |

A filter that cannot carry an attribute drops it. The panel would read "Modifies: connectivity,
geometry, normals · Removes: texture coordinates"; a model reading `describe_filter` learns the
same.

Selections follow the same rule: kept on surviving elements, new elements unselected, unless the
filter computes a selection (`VS`, `FS`: *Close Holes* selecting the new faces) or drops it.

## Measurement

A scratch program linked against the plugins runs every one of the 54 filters with its defaults
on a layer whose every attribute is a known function of position, then compares each attribute
with that function at the elements' new positions. The attributes:

- vertex color (red = x) and scalar (= x), face color and scalar (from the centroid);
- a stored vertex and face scalar (`vstored` = −x, `fstored` = −y of the centroid);
- vertex texture coordinates, and wedge texture coordinates (from the corner's position);
- vertex and face selection (x > 0).

Three fixtures, tried in order until the filter changes connectivity or positions:

1. the smoke tier's dithered sphere (642 vertices);
2. a **dirty** sphere: a hole, an unreferenced vertex, ten duplicate vertices, five duplicate
   faces, a zero-area face, a separate tetrahedron, three flipped faces, a texture seam, a near
   seam (1e-5), and an equatorial loop of selected face edges;
3. the smoke tier's domed open grid.

Overrides, only where a default does nothing on a 642-vertex sphere: ReMatching 200 vertices,
*Cut Along Crease Edges* 5°, Gruber's ball pivoting radius 0.15, seam split on wedge UVs.

An attribute is classed **K** (mean error under 1% of its range), **C** (correlation with the
expected function above 0.9), **R** (reset: every value equal), **J** (junk: neither) or **D**
(dropped). Selection: **old** means the old elements kept theirs and the new ones are
unselected.

## Results

| Class | Count | Behaviour |
|---|---|---|
| A | 23 | every attribute kept: the filters delete, merge, flip or reorient elements |
| B | 3 | every attribute kept, carried or cleanly dropped |
| C | 7 | built-in attributes carried; stored scalars junk on new elements |
| D | 13 | at least one built-in attribute reset or junk while the layer still claims it |
| not measured | 8 | unchanged by every fixture at defaults, or refused all three |
| **total** | **54** | |

| Filter | Declared | Fixture | V color | V scalar | V stored | V UV | F color | F scalar | F stored | Wedge UV | V sel | F sel | Verdict |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `refine_by_user_expression` | FV VG VN | sphere | K | K | **J** | **J** | K | K | **J** | K | old | K | D — carry: new vertices get no texture coordinate or stored scalar; interpolate them as color and scalar already are |
| `remesh_isotropically_trueform` | VG FV VN FN | sphere | **R** | **R** | **R** | **J** | **R** | **R** | **R** | **J** | clear | clear | D — drop: no correspondence to the input; declare and clear every attribute |
| `simplify_by_error_bound_trueform` | VG FV VN FN | sphere | **R** | **R** | **R** | K | **R** | **R** | **R** | C | clear | clear | D — carry: wedge UVs survive, so a source map exists; colors and scalars should take it too |
| `simplify_by_decimation_trueform` | VG FV VN FN | sphere | **R** | **R** | **R** | **J** | **R** | **R** | **R** | **J** | clear | clear | D — carry, as above, or drop if TrueForm gives no map |
| `orient_faces_consistently_trueform` | FV VN FN | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `orient_faces_outward_trueform` | FV VN FN | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_duplicate_vertices_trueform` | VG FV VN FN | sphere | **R** | **R** | **R** | **J** | **R** | **R** | **R** | K | clear | clear | D — carry: a merge of coincident vertices has an exact map |
| `remesh_by_edge_flipping_trueform` | VG FV VN FN | sphere | **R** | **R** | **R** | K | **R** | **R** | **R** | C | clear | clear | D — carry the vertex attributes (vertices do not change); face attributes: carry or drop |
| `close_holes_trueform` | FV VG VN FS | dirty | K | K | K | **J** | K | K | K | K | K | old | D — carry: the one new vertex gets a junk texture coordinate |
| `remove_selected_vertices` | VG FV | sphere | K | K | K | K | K | K | K | K | clear | clear | A — nothing to change |
| `remove_all_faces` | FV | sphere | K | K | K | K | · | · | · | · | K | · | A — nothing to change |
| `remove_selected_faces` | FV | sphere | K | K | K | K | K | K | K | K | K | clear | A — nothing to change |
| `remove_selected_faces_and_vertices` | VG FV | sphere | K | K | K | K | K | K | K | K | clear | clear | A — nothing to change |
| `reconstruct_surface_by_ball_pivoting_vcglib` | FV VG VN | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_vertices_by_scalar` | VG FV | sphere | **R** | **R** | **R** | **R** | · | · | · | · | all | · | A — but its defaults delete 641 of 642 vertices (a separate defect); the survivor keeps its values |
| `remove_isolated_components_by_face_count` | FV VG | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_isolated_components_by_diameter` | FV VG | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_t_vertices` | FV VG | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `repair_mismatched_borders` | FV VG | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `merge_close_vertices` | VG FV | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `merge_close_wedge_uvs` | FV WT | — | | | | | | | | | | | not measured: unchanged at its defaults; **segfaults on the dirty fixture** |
| `remove_duplicate_faces` | FV | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_isolated_folded_faces_by_edge_flip` | FV VN FN | — | | | | | | | | | | | not measured: refuses any mesh with wedge texture coordinates (an honest refusal) |
| `repair_non_manifold_edges` | FV VG | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `repair_non_manifold_vertices_by_splitting` | VG FV | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_unreferenced_vertices` | VG FV | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_duplicate_vertices_vcglib` | VG FV | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remove_zero_area_faces` | FV VG | dirty | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `subdivide_by_loop` | FV VG VN FP | sphere | C | K | **J** | K | K | K | **J** | K | old | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `subdivide_by_butterfly` | FV VG VN FP | sphere | K | K | **J** | K | K | K | **J** | K | old | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `subdivide_by_midpoint` | FV VG VN FP | sphere | K | K | **J** | K | K | K | **J** | K | old | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `subdivide_by_ls3_loop` | FV VG VN FP | sphere | C | K | **J** | K | K | K | **J** | K | old | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `simplify_by_quadric_edge_collapse_vcglib` | FV VG VN | sphere | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `simplify_by_quadric_edge_collapse_with_texture_vcglib` | FV VG VN WT | sphere | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remesh_isotropically_vcglib` | FV VG VN | sphere | K | K | **J** | K | K | K | **J** | K | old | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `orient_faces_consistently_vcglib` | FV FN VN | — | | | | | | | | | | | not measured: unchanged on sphere and grid, refused on the dirty fixture |
| `close_holes` | FV VG VN | — | | | | | | | | | | | not measured: unchanged on sphere and grid, refused on the dirty fixture |
| `subdivide_by_catmull_clark` | FV FP VG VN | sphere | **R** | **R** | **R** | **J** | **R** | **R** | **R** | **R** | clear | clear | D — carry (as the triangle subdivisions do) or drop; today every value is reset |
| `convert_to_quads_by_4_8_subdivision` | FV FP VG VN | sphere | C | C | **J** | C | K | K | **J** | K | K | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `subdivide_by_doo_sabin` | FV FP VG VN | sphere | **R** | **R** | **R** | **J** | **R** | **R** | **R** | **R** | clear | clear | D — same as Catmull-Clark |
| `convert_to_pure_triangles` | FV FP | — | | | | | | | | | | | not measured: needs a polygonal mesh |
| `embed_polyline_in_surface` | VG FV FES | — | | | | | | | | | | | not measured: needs a polyline layer |
| `cut_along_selected_edges` | VG FV | — | | | | | | | | | | | not measured: the fixture's edge selection did not reach it |
| `split_vertices_by_attribute_seam` | VG FV VN VC VT | dirty | **J** | **J** | C | K | K | K | K | K | old | K | D — fix in vcglib: `AttributeSeam::ASExtract` rebuilds every vertex and copies only the masked attributes, so color and scalar are junk unless their mode is on |
| `trim_surface_by_plane` | FV VG | sphere | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `remesh_by_intrinsic_delaunay_sampling_rematching` | FV VG VN FN VC VQ FC FQ VS FS VT WT | sphere | K | K | K | D | C | C | C | D | clear | clear | B — rewrite its descriptor to the new convention: computes `FV VG VN FN`, drops `VT WT` |
| `remesh_by_centroidal_voronoi_tessellation_geogram` | FV VG VN FN | sphere | **R** | **R** | **R** | **J** | **R** | **R** | **R** | **J** | clear | clear | D — drop: no correspondence; today the color and scalar flags stay set over reset values |
| `trim_surface_by_scalar_isovalue` | FV VG | sphere | K | K | **R** | **J** | **R** | **R** | **R** | **J** | clear | clear | D — carry: every output face lies in a source face, yet face attributes and texture coordinates are reset |
| `cut_along_crease_edges` | VG FV VN FN | sphere | K | K | **J** | K | K | K | K | K | K | K | C — stored scalars are junk on new elements; built-in attributes are carried |
| `convert_per_wedge_uv_to_per_vertex_uv` | VT FV VG VN | dirty | K | K | C | K | K | K | K | K | K | K | B — nothing to change |
| `reconstruct_surface_by_ball_pivoting_gruber` | FV VG VN | sphere | K | K | K | K | **R** | **R** | **J** | **J** | K | clear | D — drop the face attributes and wedge UVs (the faces are new); vertex attributes are kept |
| `flip_edges_by_planarity` | FV VG VN FN | open | K | K | K | K | K | K | K | K | K | K | A — nothing to change |
| `flip_edges_by_curvature` | FV VN FN | — | | | | | | | | | | | not measured: unchanged on every fixture at its defaults |
| `simplify_marching_cubes_mesh_by_edge_collapse` | VG FV VN FN | dirty | C | C | C | C | C | C | C | C | K | K | B — nothing to change |

## Defects found along the way

- *Merge Close Wedge UVs* segfaults on the dirty fixture.
- *Split Vertices by Attribute Seam*: `vcg::tri::AttributeSeam::ASExtract` builds every vertex
  anew and copies only the attributes in the mask, so with the default modes (`none`) the whole
  mesh's vertex colors and scalars come back as junk. The fix belongs in vcglib: copy every
  component, then apply the mask.
- *Remove Vertices by Scalar* removes 641 of the sphere's 642 vertices at its defaults.
- Stored scalars (named per-vertex and per-face attributes) are never interpolated by vcglib's
  refinement and subdivision: every class C filter leaves default values on the new elements.

## Decisions (2026-12-12)

**Q1. Stored scalars on new elements: fixed in vcglib.** `VertexInterpolator` blends every
per-vertex `float` and `double` attribute with the built-in components, and `Allocator` gained
`CopyPerVertexAttributes` / `CopyPerFaceAttributes`, called next to `ImportData` wherever vcglib
duplicates an element (`RefineE`, `TrivialMidPointRefine`, `CreaseCut`, the 4-8 refinement, the
per-component vertex split in `clean.h`, which already did it inline).

**Q2. Class D: the recommendations, all as carry.** Where an algorithm returns a surface with no
record of where its elements came from, the new vcglib `AttributeTransfer::FromClosestSurface`
gives each element the attributes of the closest point of the surface it replaces, through
`replaceCarryingAttributes` (`src/core/attributecarry.h`): TrueForm's five remeshers (one call, in
`replaceLayerGeometry`), Catmull-Clark, Doo-Sabin, geogram's CVT and the surface trimmer. That
turns the two "drop: no correspondence" verdicts (geogram, TrueForm isotropic) into carries too:
a closest point is a correspondence. *Refine by User Expression* uses `VertexInterpolator`; the
seam split's cause is fixed in `AttributeSeam::SplitVertex`; Gruber's ball pivoting drops its
face attributes, its faces being new.

**Q3. `outputDrops`**, same codes as `outputModifies`, from `VC VQ VT VA VS FC FQ FA FS WT`,
applied by the framework after a successful run (`applyDeclaredDrops`). Two filters declare it:
ReMatching (`VT WT`, its descriptor rewritten from twelve codes to `FV VG VN FN`) and Gruber
(`FC FQ FA FS WT`).

**Q4. `FilterSmokeTests::keepsOrDropsAttributes`**, one row per in-place `FV` filter: 50 pass,
6 are listed in `attributeSweepExempt()` with the reason no fixture makes them act. *Merge Close
Wedge UVs* left the sweep: it never changes connectivity, and now declares `WT` alone. Besides the
averages the measurement used, the test fails on any single element more than 20% of the range
from its value; that found three more, which the averages had hidden:

- *Close Holes (TrueForm)* and *Reconstruct Surface by Ball Pivoting (vcglib)* append elements
  with no source. `AttributeTransfer::FromOlderElements` gives them the attributes of the closest
  point of the faces before them, deleted ones included (the faces a fill rebuilt, the initial
  faces the pivoting replaces, which it now deletes rather than clears).
- *Orient Faces Consistently / Outward (TrueForm)* matched faces by a running index that counted
  the degenerate faces TrueForm never saw, so every face after one got its successor's corners;
  and reordering a face's corners left its wedge texture coordinates behind.

The defects: the *Merge Close Wedge UVs* segfault was an unreferenced vertex in
`UpdateTexture::WedgeTexMergeClose` (fixed in vcglib). *Remove Vertices by Scalar*'s default is
still the maximum, which removes all but one vertex; it keeps every attribute on what survives,
so it passes the sweep, and the default is a separate decision.
