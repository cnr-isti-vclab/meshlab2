# Annotations

*Proposal, 2026-12-18. Not implemented. Decisions taken with the maintainer are marked
**decided**; the rest is open.*

## Why

The Measuring Tool keeps its points inside the tool: `MeasureTool::deactivate()` clears them,
so `Esc` throws away every measurement, and the only way to keep one is *Export Layer*. More
generally, several things a user marks on a model -- a point, a path, a region, a measurement --
are information *about* a layer that should outlive the tool that made them, be undone and
redone like any edit, be saved with the project, and be usable by filters (*Smooth Polyline on
Surface*, *Embed Polyline in Surface*).

## Definition

An **annotation** is user-authored information about one layer, its **host**, that does not
change the host's mesh. It is

1. **anchored to its host**: its coordinates are the host's own (local) coordinates, so it moves
   with the host's matrix, and it is hidden and deleted with the host (**decided**). Detaching it,
   or moving it to another host, are later options (**decided**);
2. **document content**: undoable, recorded in scripts, saved with the project. Leaving a tool
   never loses it;
3. **made by tools, used by filters**: a polyline annotation is a polyline any polyline filter
   takes, with its host as the default surface.

## Kinds

| Kind | Geometry | First round | OCRA shape |
|---|---|---|---|
| Landmarks | named points on the host | yes (**decided**) | `ShapePoints` |
| Polyline | an open polyline, straight or traced on the surface | yes (**decided**) | `ShapePolyline` |
| Area | a closed polyline on the surface, the boundary of a region | considered (**decided**: "somewhat") | `ShapePolygon` |

### Control points and strands

A polyline or area is defined by its **control points**; everything between two consecutive ones
is a **strand**, derived from them and recomputed (locally, the strands next to a moved point) when
they change. Two independent choices set what a strand is:

| | On the surface (intrinsic) | Along the view (directional) |
|---|---|---|
| **Corner** | geodesic strands; a corner at the point | straight in the view plane, projected on the surface (the section by the plane through the eye) |
| **Smooth** | bending through the point (`CoM::SmoothProjectBending`) | a smooth curve in the view plane through the points, projected |

*Corner/smooth* is continuity **at a point**, so it is per control point. *Intrinsic/directional*
is how a **strand** is computed, so it is per annotation (**decided**; per strand later, if needed); a
directional annotation stores the view it was drawn from (eye, direction, perspective or
orthographic), so editing it from another viewpoint recomputes the same strands.

In the layer, a named float vertex scalar `control_point` holds it: **0 derived, 1 corner,
2 smooth**, so that a vertex added by a split, born with 0, is derived. A float scalar already
survives undo and PLY (stored *vertex* scalars are written; only edge ones are not), and
*Select by Vertex Scalar* and the expression filters work on it unchanged; it is the categorical
case [Integer Labels](integer_labels.md) is about.

**Done** for the intrinsic row: vcglib does not read the scalar. `CoM` takes control points as
`IsS()`, as before, and corners as a vertex bit the caller allocates with `NewBitFlag()`
(`SmoothProjectBending(poly, iterNum, cornerBit)`): a corner has no bending term, and a strand
between two corner-like points (corners, ends, junctions) gets tension terms instead of bending
ones, so it becomes a geodesic, not a minimum-bending curve, which on a curved surface differs.
With every control point a corner the result is the geodesic mode's. *Smooth Polyline on Surface*
reads the scalar (*Control points*: *From the control_point scalar*), sets the flags, frees the bit
and writes the scalar back from the result: carrying it through is not enough, since the final
trace (`RefineCurveByBaseMesh`) rebuilds the polyline, which drops named attributes and copies `Q()`
onto the crossing vertices.

### Gaps

Intrinsic strands need a path on the surface. Between disconnected components there is none (today
`CoM` throws "leaves the surface across a border"), and across a hole in one component the
geodesic goes around it, rarely what is meant. Directional strands cross gaps naturally: each
sample projects on its own, and samples that hit nothing mark the gap.

- A strand that cannot stay on the surface is split (**decided**: bridge by default): the pieces on
  it are computed as usual and the part across the gap is a straight **bridge**, flagged per edge, drawn dashed, counted straight in
  lengths and reported ("2.3 mm across a gap"). An annotation never fails because of a gap; it
  shows where it left the surface.
- A **gap tolerance** for intrinsic strands: the shortest-path search adds virtual edges between
  border vertices closer than it (a few mean edge lengths by default), so scan holes and nearby
  pieces are bridged rather than walked around. *Keep on surface* per annotation turns it off.
- Directional strands also work on point clouds; intrinsic ones do not.

A **measurement** is not a kind: it is a polyline (or two landmarks) whose lengths are shown, a
display flag of the layer. A single **point annotation** is a landmark set of one point.

An area is held by its boundary, not by a face selection: a selection is neither persistent nor
independent of the host's tessellation, while a boundary loop survives remeshing of the host and
can be turned into faces when needed (*Embed Polyline in Surface*, then a flood fill from the
inside, a later filter). OCRA's `ShapePolygon` is planar; ours lies on a curved surface, so an
export to OCRA keeps the vertices and loses planarity, which OCRA's 3D viewer would have to accept.

## Storage: annotation layers (**decided**)

An annotation is an ordinary layer -- an edge layer for polylines and areas, a point layer for
landmarks -- whose `MeshEntry` carries an annotation record:

| Field | Meaning |
|---|---|
| `hostMeshId` | the host layer's `meshId`; 0 for a detached annotation (a plain layer) |
| `kind` | `landmarks`, `polyline`, `area` |
| `label` | short name, shown in the layer tree and next to the geometry |
| `description` | free text |
| `class` | optional classification identifier (a vocabulary URI), as in OCRA |

Everything else is what a layer already has: geometry, undo states, PLY save, visibility, render
settings (vertex size, show lengths). The layer tree shows annotation layers nested under their
host.

Reusing layers is the reason for this choice: the alternative, an annotation list inside
`MeshEntry`, needs its own undo snapshots, its own project format and a conversion before any
filter can use it.

### Following the host

Coordinates are host-local, so an annotation's matrix must be its host's. Two ways:

- **a synced copy** (proposed): the annotation layer's `transform` is kept equal to the host's
  wherever the host's is set (`Document::setMeshTransform`, undo restore, project load). Every
  consumer of `MeshEntry::transform` -- render, picking, filters, project save -- keeps working
  unchanged, and an older MeshLab reading the project sees a correctly placed edge layer;
- a relative matrix (`world = host.transform * annotation.transform`): cleaner in principle, but
  every reader of `transform` would have to compose it.

Changes to the host's *vertices* need more than the matrix: *Apply Transform* (freezing the
matrix into the coordinates) applies the same matrix to the annotations' coordinates
(**decided**), and a
filter that deforms the host leaves annotations where they were, as it leaves any other layer
(re-projection is a filter, e.g. *Smooth Polyline on Surface* with zero iterations).

### Persistence

The project writes an annotation layer as any layer (`meshes/<name>.ply`), and its record as
attributes of its `MLMesh` element (`host`, `annotationKind`, `annotationLabel`, ...). An older
MeshLab ignores them and loads a plain layer. Landmark names need per-vertex strings, which PLY
does not carry: they go in the project beside the record, indexed by vertex.

## Tools and undo (**decided**: one undo node per tool session)

The Measuring Tool becomes the **Annotation Tool**:

- engaged on a layer, it edits that layer's annotation of the chosen kind, or creates one on the
  layer under the first click;
- inside the session it keeps its own step undo (Backspace), as now;
- **leaving the tool commits** the session -- `Esc` included -- as one undo node, through one
  filter that writes the annotation layer's geometry and record (so it is scripted and
  replayable like every tool commit); an explicit *Discard* control drops the session instead;
- an external document change (a filter, undo, a load) still cancels only the gesture in
  progress, per the tool lifecycle in [user_interface.md](../user_interface.md).

The commit filter is one filter, `set_annotation` (name to be checked against
[vocabulary.md](../vocabulary.md)): it creates or replaces an annotation layer from vertex
positions, edges, kind, host and record. The tool's per-gesture edits never touch the document.

### Measuring Tool → Annotation Tool

| Current (MeasureTool) | Target | Evidence | Verdict |
|---|---|---|---|
| points and segments held in the tool, cleared by `deactivate()` | the annotation layer, committed on exit | `measuretool.cpp` `deactivate()` calls `resetSession()` | change |
| Undo (Backspace), Clear (C) | same, inside the session | `controls()` | keep |
| Print (P), Save table (S) | same, reading the annotation layer | `printMeasurements`, `saveMeasurements` | keep |
| Export Layer (X) | gone: the annotation *is* a layer; *Detach* makes it a plain one | `exportMeasurements` | remove |
| Scale to Length (L) | same | `scaleToKnownLength` | keep |
| segments are independent pairs of points | a measurement layer is a polyline: pairs are 2-vertex components | `Measurement {a, b}` | keep the data, as edges |
| a segment may join two layers | an annotation has one host; a cross-layer measurement is a detached annotation | `m_pointLayers` | change |

## Relation to OCRA

OCRA (the web annotation application, `OCRA/doc/a00-annotation-model.md`,
`reference-frames.md`) is a different context -- multi-user, server-side, optimistic concurrency
-- and is not a blueprint. What is worth sharing, for exchanging annotations later:

| OCRA | MeshLab | Note |
|---|---|---|
| `annotationGeometry` + `annotationData` + `annotationLink` | one annotation layer | MeshLab joins the three; an exporter splits them, one geometry, one data, one link per layer |
| asset scope, coordinates in the asset's intrinsic space | host layer, host-local coordinates | the same rule: the mesh's model space |
| scene scope | a detached annotation (world coordinates) | |
| `ShapePoints` / `ShapePolyline` / `ShapePolygon` | landmarks / polyline / area | area is not planar here |
| `label`, `description`, `class` (+ `classDisplay`) | the same names | keep them, so an export is a copy |
| one geometry holding several shapes | one layer per annotation; several components in a layer | |
| weak/strong lifecycle, `version`, audit fields | not needed: single user, undo tree | |

## Phases

1. **Done**: selected vertices take a size (render setting `selection_point_size`), so the
   vertices of a polyline being edited can be seen and grabbed; corner and smooth control points
   in `CoM::SmoothProjectBending`, read from the `control_point` scalar by *Smooth Polyline on
   Surface*.
2. Annotation record on `MeshEntry`, host link with the synced matrix, nesting in the layer tree,
   project attributes; *Detach*.
3. The commit filter, and the Measuring Tool turned into the Annotation Tool (polyline and
   landmarks), committing on exit.
4. Shortest paths on the surface for polylines (a vcglib `CoM` function: Dijkstra over the edges,
   then straightened), and editing an existing polyline annotation (drag, insert, delete
   vertices; selected vertices as control points; Smooth from the tool strip).
5. Areas: closing a polyline, the region filter, display of the enclosed faces.
6. Export and import of OCRA annotation JSON.

## Decided 2026-12-18

- One layer per annotation, as OCRA has one geometry per annotation; many landmarks of one set
  are one annotation, a landmark set.
- *Apply Transform* on a host carries its annotations along.
- Landmark names show on hover to start with; other options (always, per layer) later.
- Gaps are bridged by default, a hole inside one component included; *Keep on surface* is the
  per-annotation alternative.
- Intrinsic or directional is chosen per annotation; corner or smooth per control point.
