# Print&Fold: Foldable Prints around a Hollow Core (not pursued)

Status: **not pursued; withdrawn 2026-12-21.** Proposed, approved and taken through Stage 1 on
2026-12-21. Stage 1 found that a flat net of panels hinged at the core's edges overlaps
itself, and that removing the overlap would cost the model's shape at the seams (§ Stage 1
record, § Closing). After rereading the paper, the maintainer judged that it oversells its
results and withdrew the work the same day. The code was removed: the filter *Create
Foldable Print around Core (Print&Fold)*, the `Creation/Fabrication` subcategory, the test and
the smoke row, and vcglib's `core_split.h` with its sample `trimesh_core_split`. It can be
read at MeshLab commit d4bc010e and vcglib commit ece844c97. The FastWindingNumber fix that
this work prompted (vcglib b33de7852) is independent and stays. The rest of this document is
the plan as approved, followed by what Stage 1 found; nothing in it describes current code.
Paper read in full (`.reference/papers/Print&Fold Printing and Folding Shape-accurate 3D
Models.pdf`); no code is released with it, so this was a reimplementation from the text.

Kumar, Grimm, Xu, Rathi and Nisser,
[Print&Fold: Printing and Folding Shape-accurate 3D Models](https://doi.org/10.1145/3830398.3830680),
UIST 2026 (arXiv 2608.13279, CC-BY 4.0).

## What the paper does

The method cuts a closed mesh into panels that fold around a hollow core. The panels are
printed flat and folded by hand. Each panel is a rigid piece of the original solid, rotated
but never resampled, so the folded print has the input's surface at printer resolution. The
material saved is the core's volume, which would otherwise be infill. The paper reports
average savings of 41% in mass and 19% in print time on four models, with η = V_core / V_mesh
between 0.46 and 0.79.

1. **Box.** Find the largest planar face by clustering coplanar triangles, and rotate the
   model so that face is the bottom. Cut k = 64 horizontal slices and find the largest
   axis-aligned rectangle in each. Extend each rectangle vertically to make a candidate box,
   and keep the one with the best η. Then move the box's six faces one at a time, without a
   gradient, keeping the box inside the mesh.
2. **Segmentation.** Clip against the six face planes of the box and 8 bisector planes
   (the 12 box edges less the 4 bottom ones). This gives each face of the box a region, and
   each triangle goes to the region holding its centroid.
3. **Planarization.** Clip each panel at its box-face plane, keeping the outer side, then
   rotate it about the box edge until it is coplanar. The net is a fixed cube-net cross.
4. **Fabrication.**
   - Shell t = 0.8 mm "extruded inward".
   - Living hinges w_h = 0.2 mm wide and t_h = 0.4 mm thick, along 95% of each fold edge.
   - Edges chamfered to the dihedral angle.
   - Three peg-and-hole connectors: pegs 5×2.5 mm, 5 mm deep, with one 45° chamfered edge;
     holes +0.2 mm.
   - The result is exported as STL.
5. **Convex polyhedra (Appendix A).** A breadth-first spanning tree of the faces, rooted at
   the largest face. The panels are thickened to 3 mm and chamfered, and connectors go on
   the leaf faces to absorb accumulated angle error.

The paper's stated limits are three. η decides the savings: on the Benchy, η = 0.08. The
model needs one planar face, or panels collide while folding (its Fig. 5). Only the box is
tried as a core, and the paper names the Convex Skull Problem as the way to generalize it.

## The reformulation this plan rests on

**Assign each point to the core face it lies farthest outside.** For a convex core with
face planes n_i·x = c_i, write d_i(x) = n_i·x − c_i. A point of the mesh outside the core
belongs to panel i when d_i(x) = max_j d_j(x). The boundary between panels i and j is the
plane d_i = d_j:

- For adjacent faces of a box it is the paper's 45° bisector plane through their shared
  edge.
- For any convex core it bisects their dihedral angle. That is the chamfer that lets the
  two panels meet when folded.

Four things follow from it:

- **Chamfers come with the split.** Panel i is the mesh clipped by the half-spaces d_i ≥ 0
  and d_i − d_j ≥ 0, one for each j ≠ i. The walls this leaves on the planes d_i = d_j
  *are* the chamfers. When folded, the wall of panel i and the wall of panel j on the same
  plane are the same region, so they meet face to face. No separate chamfering step is
  needed.
- **The seams are exact.** The paper's centroid rule leaves seams as jagged as the
  triangles. Clipping splits faces at the plane, as *Trim Surface by Plane* already does,
  and the rule that cuts are exact (split at the plane, snap only at rounding level) is kept.
- **The planar-face requirement is about collisions, not the method.** The split and the
  net are defined for any closed mesh. Whether the panels collide while folding is a
  property to measure and report (Stage 4), not a precondition to refuse on. *Stage 1 showed
  that it decides far more than the folding motion: see its record.*
- **Any convex core works.** The box, the convex hull offset inward (Appendix A's case)
  and a future convex-skull core all use the same code. Only the net tree differs.

For a box, opposite faces never compete: d_top + d_bottom equals minus the box height, so
both cannot be positive. Only the 4 adjacent planes bind. For a general convex core, the
planes of non-adjacent faces can bind too. Clipping by a plane that misses the mesh changes
nothing (`ClipMeshWithPlane` returns false), so all the n − 1 planes can be passed.

### The shell thickness

Read literally, the paper extrudes a 0.8 mm shell inward from each panel's outer surface.
But it also prints the panels with 20% gyroid infill, and its mass savings, which track η,
fit **solid** panels, not 0.8 mm skins. The one panel that does need thickening is the
bottom one: the box's bottom face lies in the model's planar face, so that panel would have
zero thickness (its Fig. 5).

This plan makes t a **clearance**. The core must stay at least t inside the mesh: the
inscribed-box search enforces it, and a core given as a layer is checked against it. Every
panel then has at least t of material between its cap and the outer surface. The bottom
panel becomes a slab of thickness t, and no offset surface is ever built. An inward offset
of an organic surface folds over itself in tight concave spots, and is the one step here
that could not be made exact. This reading is to be confirmed by the test print (Stage 2).

## What MeshLab and vcglib already have

| Step | Existing | Where |
|---|---|---|
| Clip a closed mesh by a plane and close the cut | `ClipMeshWithPlane(m, plane, capCut, …)`, exact split, refined CDT cap, `PlanarCapReport` | `vcg/complex/algorithms/clip.h` |
| Re-close a planar boundary, several loops under the even-odd rule | `CapPlanarBoundary(m, plane, refinement, report)` | same |
| On-plane tolerance | `PlaneTolerance`, `PlaneDistance` | same |
| Slices for the box search | `IntersectionPlaneMesh` | `vcg/complex/algorithms/intersection.h` |
| Exact "box inside mesh with clearance" test | `IntersectionTriangleBox` against the box inflated by t, plus one point-inside test | `vcg/space/intersection3.h`, `vcg/complex/algorithms/inside.h` |
| Volumes for η and the saved-material figure | `Stat::ComputeMeshVolume` | `vcg/complex/algorithms/stat.h` |
| Collision check between two panels | `Clean::SelfIntersections` on the two appended | `vcg/complex/algorithms/clean.h` |
| Convex core from the mesh | `ConvexHull` | `vcg/complex/algorithms/convex_hull.h` |
| A box to place by hand | *Create Hexahedron*, then the Transform tool | `filter_create` |
| Repairing input that is not watertight | *Close Holes*, the Repair filters | several |
| Overlap-free nets of a polyhedron's faces | the exact overlap test and tabu search of *Parametrize by Rigid Unfolding* | `filter_unfolding`, its vcglib part |

What is new is four routines: the region clipping, the net transform, the cap-replacement
that puts pegs and pockets on a wall, and the box search.

**Connectors need no boolean.** A wall is a planar cap. To cut a pocket into it:

1. Remove the cap faces on that plane. After `ClipMeshWithPlane`, every face lying in the
   plane on the kept side is a cap face.
2. Append an open box (four sides and a bottom) whose rim lies on the plane.
3. Call `CapPlanarBoundary` again. The outline and the rim are tessellated together under
   the even-odd rule, which makes a ring.

A peg is the same with the open box facing out. The result is one closed manifold, with no
call into the TrueForm, geogram or libigl booleans. No plugin can call those across a
plugin boundary anyway.

## Proposed filters

Both go in **`filter_unfolding`**. The family is "unfold a surface for fabrication", and
the plugin already holds the papercraft nets; nothing here brings a dependency or vendored
code. The general geometry goes in vcglib (§ vcglib additions), so the filters stay thin
adapters.

### 1. Create Inscribed Box

| | |
|---|---|
| id / pythonName | `create_inscribed_box` |
| Category | `Creation/Primitives` |
| Input | current layer: closed, oriented, two-manifold triangle mesh |
| Output | a new layer `<source> (inscribed box)`: 8 vertices, 12 faces, in the source's frame, with its matrix |
| outputValues | `volumeRatio` (η), `boxSize` (3 values), `boxVolume`, `meshVolume`, `bottomPlaneArea` |

| Parameter | Type | Default | Meaning |
|---|---|---|---|
| `clearance` | double | 0.8 | Minimum distance between the box and the surface: the thinnest panel wall. Model units, taken as millimetres |
| `orientation` | enum | `Largest planar face` | `Largest planar face` (the paper) · `Principal axes` · `Layer axes` |
| `yawSteps` | int | 18 | Rotations about the bottom normal tried, over 90°. The paper fixes yaw without saying how; 1 reproduces it |
| `slices` | int | 64 | k, the paper's value |
| `sliceResolution` | int | 256 | Cells across the slice bounding square for the rectangle search |

How it works:

1. Find the largest planar face: grow regions of faces whose normals agree within 1° and
   whose vertices lie within `PlaneTolerance` of the region's plane, and keep the one with
   the largest area. Its plane is the bottom, and its normal fixes the frame.
2. For each yaw:
   1. Cut k slices between the bottom plus t and the top. Rasterize each slice's polygons
      with the even-odd rule, erode by ⌈t / cell⌉ cells, and build a summed-area table.
   2. In each slice, find the largest all-inside rectangle (histogram-stack algorithm,
      linear in the cells).
   3. Extend it up and down while the summed-area tables of the neighbouring slices say it
      is still fully inside. That gives k candidate boxes.
3. Keep the candidate with the best η and refine it face by face, as the paper does:
   - Try moving each face outward by δ, and keep the move while the box inflated by t
     meets no triangle of the mesh. A grid query then `IntersectionTriangleBox` makes this
     exact, not sampled. Halve δ when no face can move.
   - Stop at δ below one slice cell.
   - On a model whose planar face lies under the box, the bottom face also stays at
     least t above that plane, which makes the bottom panel the t-thick slab.

Cost: one exact containment test is one pass over the faces near the box's shell. The
refinement makes about 6 × 20 of them. On 1M faces this should take a few seconds. To be
measured.

### 2. Create Foldable Print around Core (Print&Fold)

| | |
|---|---|
| id / pythonName | `create_foldable_print_around_core` |
| Category | `Creation/Fabrication`, a **new subcategory** (decision 2) |
| Input | current layer: the model, closed, oriented, two-manifold. `coreMesh` (mesh, default `@otherMeshIndex`): a convex closed mesh inside it |
| Output | a new layer `<source> (foldable print)`: one connected component per panel, plus the hinges. Per-face scalar `panel` (the core face index, categorical once [Integer Labels](../proposals/integer_labels.md) lands). Matrix identity, flat on z = 0 |
| outputValues | `panels`, `printedVolume`, `savedVolumeFraction`, `netSize` (x, y, height), `hinges`, `connectors`, `flatCollisions`, `foldCollisions`, `capsLeftOpen` |

Parameters (the defaults are the paper's, in millimetres):

| Parameter | Type | Default | Meaning |
|---|---|---|---|
| `coreSource` | enum | `Layer` | `Layer` (`coreMesh`) · `Inward offset of convex hull`: the current layer's hull with every face plane moved in by `clearance`. This is Appendix A; it is exact only for a convex model, and the filter refuses when the offset core is not inside the model |
| `clearance` | double | 0.8 | Minimum material between the core and the surface. Checked for a layer core; refused below it, with the measured value in the message |
| `root` | enum | `Lowest face` | The panel that stays on the plate: `Lowest face` (most aligned with −Z, the paper's planar bottom) · `Largest face` (Appendix A) |
| `unfoldedFraction` | double [0, 1] | 1 | 1 is the flat print. 0 is the folded model, to check that the panels rebuild the input. Values in between give the fold animation one run at a time |
| `hingeWidth`, `hingeThickness`, `hingeLengthFraction` | double | 0.2, 0.4, 0.95 | Living hinge across each fold edge. Built only when `unfoldedFraction` = 1 |
| `connectors` | int | 3 | Peg-and-hole pairs, on the walls that are not fold edges |
| `pegWidth`, `pegLength`, `pegDepth` | double | 2.5, 5, 5 | Peg cross-section and depth |
| `holeTolerance` | double | 0.2 | Added to the hole on each side |

How it works (each step is the vcglib part named in its heading):

1. **Prepare** (filter). Copy both layers into world coordinates. Refuse with the reason
   when:
   - the model is not watertight, not two-manifold or not oriented outward (pointing to
     *Close Holes* and *Orient Faces Consistently*);
   - the core is not convex: some core vertex lies outside some face plane by more than
     `PlaneTolerance`;
   - the core is not inside the model with the clearance: the same inflated-triangle test
     as filter 1, per core face.

   Merge the core's coplanar triangles into faces. A *Create Hexahedron* layer gives 12
   triangles and so 6 faces.
2. **Split** (`CoreSplit::Panels`). For each core face i, copy the model and apply
   `ClipMeshWithPlane` with capping for d_i ≥ 0 and d_i − d_j ≥ 0, for every j ≠ i.
   - Keep `PlanarCapReport.open()` and refuse if any cap is left open.
   - Record for each wall its plane and its partner panel j.
   - Check that the volumes add up: Σ V(panel) = V(model) − V(core), to 1e-6 relative.
3. **Net** (`CoreSplit::NetTree`, `CoreSplit::Pose`).
   - Breadth-first spanning tree of the core's face adjacency from `root`, taking larger
     faces first. For a box this gives the paper's cross, with the top attached to the
     side it shares the longest edge with.
   - A child face rotates about the shared core edge by `unfoldedFraction` × (π − its
     dihedral angle), and the rotations compose along the path to the root, as in
     Appendix A.
   - Finally the root cap goes onto z = 0 with its outward side up.
4. **Hinges** (filter). In the flat pose, each tree edge gets a box `hingeWidth` across the
   edge line, `hingeThickness` high and `hingeLengthFraction` of the edge long, centred.
   It is appended as its own component overlapping both caps. Slicers merge overlapping
   bodies of one object; an exact union is left to the existing *Mesh Union* filters for
   anyone who wants one.
5. **Connectors** (`CoreSplit::AddPocket`, `CoreSplit::AddPeg`).
   - The candidates are the walls that are not tree edges: 7 for a box.
   - On each, find the point of the wall polygon (2D, in the plane's frame) farthest from
     its outline, with the rectangle's long side along the core edge. Accept it when:
     - the peg rectangle plus margin fits inside the wall;
     - the pocket, `pegDepth` + `holeTolerance` deep, inflated by `clearance`, meets no
       face of the partner panel other than that wall (`IntersectionTriangleBox`).
   - Take the best `connectors` walls by margin, one connector per wall, and record any
     shortfall in the log.
   - The peg goes on one panel (the tree's child side) and the pocket on the other. They
     are at the same 3D place, since in the folded pose the two walls coincide.
   - The peg's 45° chamfer goes on the edge that faces down in the flat pose, so it prints
     without support, as in the paper.
6. **Report** (filter).
   - `flatCollisions`: panel pairs intersecting in the flat pose (`Clean::SelfIntersections`
     on each pair appended, after a bounding-box check).
   - `foldCollisions`: the same at `unfoldedFraction` = 0.1, 0.2, … 0.9, with all hinges
     moving together, as the paper's animation does. This catches the sphere of Fig. 5.
   - Collisions are reported, not refused: Fig. 3 shows folds that work in practice.

## vcglib additions

Two headers. Each has a sample in the library's style: short documentation, not a test.
Each gets a commit message that justifies it on vcglib's own terms.

| Header | Contents | Lines (est.) |
|---|---|---|
| `vcg/complex/algorithms/inscribed_box.h` | `InscribedBox<MeshType>::Compute(m, params, cb)`: planar-face frame, slices, eroded raster, largest rectangle, vertical extension, exact face-by-face refinement | 250–300 |
| `vcg/complex/algorithms/core_split.h` | `CoreSplit<MeshType>`: `Panels` (region clipping, wall records), `NetTree`, `Pose` (the fold transforms at a fraction), `AddPocket` / `AddPeg` (cap replacement on a wall), `WallPolygon` (the 2D outline of a wall) | 250–300 |

The two MeshLab filters take about 250 lines together: descriptors, parameters, refusals,
hinges, report and log.

## Stages

Each stage is something you can try in MeshLab. It is verified as listed under Tests, and
it stops for your review before the next stage starts.

| Stage | Delivers | Code (est.) | Depends on |
|---|---|---|---|
| **1** | Filter 2 with a `Layer` core: split, net, `unfoldedFraction`, `flatCollisions`; no hinges, no connectors. With a *Create Hexahedron* box placed by hand this is already the whole method | vcglib 150, filter 120 | — |
| **2** | Hinges and connectors. Then **a test print** (yours): a 60 mm cube-core sphere with a planar bottom, and the bunny at 90 mm, as in the paper's Table 2. It checks the hinge profile, the peg fit and the clearance reading of t | vcglib 120, filter 60 | 1 |
| **3** | Filter 1, *Create Inscribed Box* | vcglib 280, filter 60 | — (any order with 1–2) |
| **4** | `foldCollisions` | filter 50 | 1 |
| **5** | `coreSource = Inward offset of convex hull` (Appendix A) | filter 40 | 1, 2 |
| later | A convex core better than a box (convex skull). An overlap-free net for cores with many faces through the rigid-unfolding search (Appendix A only reports collisions) | — | — |

The total is about 850–1,000 lines. Stage 1 alone is about 270 lines and is a usable tool.

## Tests

- **Descriptor tier:** automatic.
- **Smoke tier:** filter 1 runs on the sphere fixture, which has no planar face; the largest
  "planar face" is then one triangle, which is a valid frame. Filter 2 has no second layer
  on the fixture ladder and goes into `expectedRefusals()`: "needs a convex core layer",
  like `transfer_abstract_domain_from_another_layer`.
- **`test_filters.cpp`**, real numbers:
  1. **Exact box-in-box.** Model: a 10-unit cube (Create Hexahedron, scaled). Core: the
     same cube scaled by 0.6.
     - Six panels, each a frustum, each watertight.
     - Σ V(panel) = V(model) − V(core) to 1e-6.
     - Every wall's area equals its partner's.
     - `unfoldedFraction` = 0 gives back the model's surface: Hausdorff 0 on the union.
     - The flat pose has every cap on z = 0, and `flatCollisions` = 0.
  2. **Fig. 5.** A sphere and a sphere trimmed flat at the bottom, each with an inscribed
     cube core. `foldCollisions` > 0 on the sphere and 0 on the trimmed sphere: the paper's
     figure as an assertion.
  3. **Box search against known optima.**
     - On a cube of side s with clearance t: a box of side s − 2t, η to slice resolution.
     - On a unit sphere with clearance 0: the cube of side 2/√3, η = 0.3676, within the
       raster tolerance.
  4. **Connectors.** In the folded pose, every peg lies inside its pocket with
     `holeTolerance` all round: closest-point distances from the peg's vertices to the
     pocket's faces. Every panel stays watertight and manifold after the cap is replaced.
- **Measurement against the paper:** η on the bunny (`bunny70k`, holes closed; the paper
  reports 0.48 on its own bunny) and on the gargoyle fixture, and the printed-volume
  fraction for each. These are recorded here, not asserted.
- **Not checkable headlessly:** whether the hinges survive folding and whether the pegs
  hold. That is the Stage 2 print. The fold animation, as a GUI feature, is out of scope.

## Stage 1 record (2026-12-21)

**Implemented.** *Create Foldable Print around Core (Print&Fold)* in `filter_unfolding`
(`foldableprint.cpp`), with a layer core; the geometry in vcglib's new
`vcg/complex/algorithms/core_split.h` (`CoreSplit`: `CoreFromConvexMesh`, `Panel`, `NetTree`,
`Pose`, `CountIntersectingFaces`, `Clearance`) and its sample `trimesh_core_split`. The
`Fabrication` subcategory is in `filtercategories.cpp` and vocabulary.md §1. Output values
as in the help: `panels`, `core_faces`, `clearance`, `model_volume`, `core_volume`,
`printed_volume`, `saved_volume_fraction`, `net_size`, and `colliding_panel_pairs` when the
pose is not folded; the log names the colliding pairs and which of them are hinged.

**Verified** (`FilterTests::foldablePrintPanelsRebuildTheModel`, Release build):

- A 10-unit cube around a 6-unit core: 6 panels, measured clearance 2.000, printed volume
  784.0000 = 1000 − 216; folded back the panels fill the 10 × 10 × 10 box; flat, every cap
  on z = 0 and the net 2 units high. Every output closed (no border or non-manifold edge).
- A sphere (radius 10, 5,120 faces) and the same sphere trimmed flat at z = −6, around an
  off-centre 9-unit cube: printed volume equal to model less core to 1e-7 relative; random
  points of the model outside the core lie in exactly one panel (3,154 and 1,733 sampled, no
  gap, no double). This case caught bisector planes moved by an offset not scaled with
  their normals (`Plane3::SetDirection` normalizes the direction only).
- Refused with a message: a core nearer the surface than *Clearance*, a core crossing the
  surface, a core outside the model.
- 327,680 faces (sphere, 6-face core): 1.9 s for the whole filter.
- Descriptor tier 482/482; smoke `runsOrRefuses` and `survivesDegenerateInput` 813 passed
  (the filter refuses on the ladder, which has no second layer, as declared).

**Finding: thick panels hinged at a core edge cannot both lie flat.** Around a core edge
with interior dihedral angle θ (90° for a box), the space outside the core spans 360° − θ.
Laid flat, the two panels hinged there stand on one plane and share the 180° above it. At
every distance r from the hinge, the arcs of the circle of radius r that the two panels fill
must therefore add up to at most 180°; with the split by farthest face, each panel takes
(360° − θ)/2 = 135° wherever the model surrounds the edge at that distance. Unless the model
has no material at that radius outside both faces (the corner region of the hinge), the
flat net overlaps itself there, by up to 180° − θ of arc, whatever the split. No choice of
chamfer avoids it: it is a count of angles.

This is what the paper's planar-face requirement buys, for the root's hinges only: with the
core's bottom flush with the model's flat face, there is no material below the bottom plane,
so the side panels have the whole 180°. Measured on the flat-bottomed sphere with the core
0.01 above the flat face (overlap volumes by sampling the flat net):

| Pair | Hinged | Overlap (units³) |
|---|---|---|
| bottom with each side | yes | 0.001 each (the 0.01 slab) |
| top with the side it hangs from | yes | 126 (of the top panel's 686) |
| neighbouring sides, at the root's corners | no | 1.8 to 2.0 each |

The cube-in-cube and both sphere cases overlap at all five hinges and the four corner pairs.
The paper does not show how its top panel lies flat; its "edges are chamfered if required
for faces to fold" may remove material there, at the cost of shape at that seam.

Options for Stage 2, to decide before it starts:

1. **Separate pieces where a hinge would overlap.** A panel whose hinge fails is printed as
   its own piece, held by connectors only (the Stage 2 pegs). The shape stays exact; the
   print becomes several pieces (for a box, usually root and sides as one, the top apart).
2. **Trim the overlap** from the child panel at each failing hinge: one piece, but the model
   loses material along that seam, visible on the surface.
3. **A thin-shell variant**: panels as the outer surface thickened inward by t rather than
   solid down to the core. A shell fills little arc at any radius, so most hinges stop
   overlapping; the hollow is then the whole inside, not the core, and the core only sets the
   split and the hinge axes. More material saved, weaker panels, and an inward offset of the
   surface to build (the step § The shell thickness avoided).

The corner overlaps between neighbouring sides (about 2 units³ here) need the same choice,
or a small trim at the corners, whichever is chosen.

## Closing (2026-12-21)

After the Stage 1 record, the maintainer asked for a single-piece print with living hinges,
as in the paper. Three more readings were measured on the same flat-bottomed sphere (radius
10, trimmed at z = −6, 9-unit cube core, root at the bottom). Overlap volumes of the flat net
were measured by sampling, in units³:

| Panels | Core above the flat face | bottom–side (hinged) | top–side (hinged) | side–side corners |
|---|---|---|---|---|
| solid (Stage 1) | 0 | 0 | 170 | 1.85 |
| solid | 0.8 | 6.4 | 132 | 7.5 |
| solid, chamfered at the hinges | 0.8 | 0 | 126 | 6.8 |
| 0.8 skin of the whole panel boundary | 0.8 | 6.4 | 25.5 | 4.8 |
| the same, chamfered | 0.8 | 0 | 19.0 | 4.1 |
| 0.8 skin of the outer surface and own cap only, chamfered | 0.8 | 0 | 11.5 | 2.8 |
| the same | 0 | 0 | 13.0 | 1.4 |

The first row and the Stage 1 record's 126 (core 0.01 above) come from two different
sampling programs and were not reconciled. Every row says the same thing: the top hinge
overlaps.

"Chamfered" removes from the child panel, at its hinge, the wedge {d_c ≤ t, d_p + d_c ≥ 0}:
the material within t of the child's face on the parent's side of their bisector. That is the
paper's "edges are chamfered".

What the numbers say:

- **The bottom hinges are solved.** Either the core sits on the flat face, or the chamfer is
  used.
- **Thickening the bottom panel inward cannot print.** In the flat pose the inside of the core
  is below the bed, so the plate would have to be printed under it.
- **The paper's thin shells help, but do not remove the overlap.** Read literally, the paper
  extrudes "a uniform shell thickness t … inward from the outer surface". That cuts the overlap
  at the top hinge tenfold against solid panels (§ The shell thickness, decision 4). But a skin
  that follows the model around a hinge still crosses the 90° wedge that does not fit.
- **The remaining overlap is a count of angles.** It is outer surface along the top seam and
  the corner seams. A single piece would have to trim that material from the visible surface,
  or print those panels apart.

The paper shows neither: not how its top panel lies flat, nor any trim along its seams. That,
with the reported savings that only solid panels would explain, is why the method was judged
oversold and the work withdrawn.

Scratch programs used for these measurements (`overlap.cpp`, `shell.cpp`) were not kept.

## Decisions approved on 2026-12-21

1. **Plan and staging** as above, starting with Stage 1 (box placed by hand).
2. **A `Fabrication` subcategory under `Creation`** for filter 2. None of `Primitives`,
   `Reconstruction` or `Sampling` fits a set of print pieces. It would change
   `filtercategories.{h,cpp}` and vocabulary.md §1. The alternative is
   `Creation/Primitives`, which is a stretch.
3. **Names.**
   - *Create Inscribed Box*.
   - *Create Foldable Print around Core (Print&Fold)*: the paper's name as the bracketed
     algorithm, as for *(Surface Flows)*.
   - Layer tags `inscribed box` and `foldable print`.
4. **t as clearance, not an offset shell** (§ The shell thickness). The test print
   confirms it or overturns it.
5. **Units.** The fabrication parameters are absolute, in model units taken as millimetres.
   They are not bounding-box fractions, because a hinge is 0.4 mm whatever the model's
   size. The help says to scale the model to its print size first, and the filter reports
   `netSize`.

## Open questions

- **Hinge profile.** With the paper's numbers (0.2 mm wide, 0.4 mm thick), a bridge centred
  on the fold line overlaps each 45° wall only in a triangle about 0.1 mm across. Either the
  paper trims the panels back from the line, or its hinge is wider than "width" suggests.
  Proposed default: as described, with `hingeWidth` exposed. The print decides.
- **Peg insertion path.** The last panel to close arrives on an arc about its own hinge,
  not along the wall normal. The 45° chamfer and the 5 mm depth suggest the paper relies on
  compliance. The plan records the angle between the arc's tangent at closing and the wall
  normal for each connector, in the log, so that the print can be read against it.
- **Which side the top panel hangs from.** The paper does not say. The plan picks the
  longest shared edge; an option only if the print shows a reason.
