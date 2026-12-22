# Picking Edges for Cuts

*Proposal, 2026-12-22. Clicking one element (stage A) and Path mode (stage B) are done.
This is the design note that stage 2d of [Mesh Unfolding](mesh_unfolding.md) asks for before
code. The choices for the maintainer are under [Open decisions](#open-decisions).*

## Goal

Draw a cut on a surface by hand: a connected line of mesh edges, placed where the seam should
go, corrected edge by edge. The result is the face-edge selection, which *Cut Along Selected
Edges*, *Create Polyline from Selected Edges* and *Parametrize by Rigid Unfolding* already read.

The selection tool's edge mode reaches the edges of a surface since 2026-12-22, but by region: a
rectangle or a lasso takes every edge in an area. A seam is one edge wide, so a region always
takes its neighbors too.

## Gestures

**Decided 2026-12-22:** a click without a drag toggles one element, and does so alike for faces,
vertices and edges. It is the filter *Select by Screen Point* (`select_by_screen_point`), in the 3D
and UV views, described in [User Interface](../user_interface.md). It resolves the click by
projecting the layer, as the rectangle does, and not by a surface pick, which misses polyline edges
and does not work in the UV view.

*Path* mode, implemented the same day without crease attraction, is for edges only (`E`), in the 3D
view.

| Gesture | Effect |
| --- | --- |
| Click, in rectangle mode (done) | Toggles the face, vertex or edge under the pointer. |
| *Path* mode: click | Sets the start, at the nearest vertex. |
| *Path* mode: next click | Adds the shortest path of edges from the last point, and continues from there. |
| *Path* mode: `Ctrl` + click | The same path, subtracted. |
| `Backspace` | Drops the last point, so the next click starts elsewhere. What is already selected stays; undo removes it a segment at a time, and drops the last point too. |

*Path* is a third shape beside the rectangle and *Lasso* (`P`), as a button on the tool strip.
Its key is `L`, and it is enabled only with edges, on a surface, in the 3D view. The last point is not
a gesture in progress, which would disable the camera: a cut goes around the model, so the view has
to turn between clicks. `Esc` therefore exits the tool.

Each click that changes the selection is one filter run, so one undo step and one recorded script
call, like every other gesture of the tool.

## The path filter

*Select Edges by Shortest Path* (`select_edges_by_shortest_path`, `Selection/by Topology`), in
`filter_select`:

| Parameter | Meaning |
| --- | --- |
| `startPoint`, `endPoint` | Points in the layer's coordinates; each stands for its nearest vertex, as in *Create Polyline from Geodesic Path*. The tool passes the nearest corner of the face clicked, so on a thin part a click does not land on the other side. |
| `mode` | Replace, add or subtract, as in the screen-region filters. |
| `creaseAttraction`, not implemented | 0 to 0.9. How much cheaper a sharp edge is than a flat one. 0 is the plain shortest path. |

**The path can hug creases (left out for now).** Seams are best hidden along sharp edges, and a plain shortest path cuts
the corner across a face instead. An edge of length *l* and dihedral angle *d* costs
*l* · (1 − *a* · min(1, *d* / 60°)), where *a* is the attraction. Measured on a cube tessellated 32 × 32
per side, between two points on adjacent rims, 0.25 and 0.75 of a side from their common corner:

| Attraction | Edges | Length (sides) | Edges on the rim |
| --- | --- | --- | --- |
| 0 | 24 | 0.854 | 0 |
| 0.25 | 24 | 0.854 | 16 |
| 0.5 | 32 | 1.000 | 32 |
| 0.75, 0.9 | 32 | 1.000 | 32 |

So 0.5 is enough on that case. Without attraction the user gets the same line with one more click,
at the corner. The maintainer chose to build *Path* mode without it (2026-12-22); the parameter can be
added if paths on real models keep leaving the edges they should follow, since nothing depends on it.

### Reuse

- **Search:** vcglib's `Geodesic::PerVertexDijkstraCompute`, which takes the cost as a functor,
  records each vertex's parent and stops at a target. No vcglib change was needed.
- **Cost:** a functor that looks at the faces around the edge through VF adjacency, and gives
  the diagonals of polygon faces an unreachable cost; the search would otherwise walk along them.
- **Vertex scalar:** the search writes distances into it, so the filter saves and restores it, as
  *Create Polyline from Geodesic Path* does.
- **Picking:** `RenderWidget::requestSurfacePick`, as the Measuring Tool uses it. It returns a
  world point and the layer hit. A pick on another layer, or on nothing, is ignored.
- **Nearest vertex or face:** a scan over the layer (`src/core/nearestelement.h`, shared with the
  geodesic filters and the raster alignment tool).

*Create Polyline from Geodesic Path* stays: it makes a new layer and takes no account of creases.

### Cost

Standalone vcglib program, `-O2`, one thread, on spheres:

| Step | 82k faces | 1.3M faces |
| --- | --- | --- |
| VF adjacency | < 1 ms | 5 ms |
| Path to a target 0.2 radii away | 0.1 ms | 0.9 ms |
| Tree over the whole mesh | 7 ms | 130 ms |
| Nearest edge, by scan | 1 ms | 11 ms |

These use the plain length as cost: the crease functor will be slower, and is not measured. On the
82k sphere, the path between an edge's ends was that edge in all 845 edges tried.

## Live preview

With the tree from the last point computed once, the path to any vertex under the pointer is a
walk back along the parents, so it can follow the mouse. The tool draws it through
`depthCuedLines()`, which exists. The cost is the whole tree at every click (130 ms at 1.3M faces)
and a surface pick for every mouse move, as in the Measuring Tool.

The preview and the filter must agree, so they have to call the same path function. It would live
in a header both the tool and the plugin can include, or in vcglib beside `Geodesic`.

## Limits

- **Coincident vertices.** Points name vertices by position. Along a cut already opened, two
  vertices share one position and the nearest is arbitrary, so a path may start on the wrong side
  and fail as disconnected. Cuts should be picked before cutting.
- **Paths follow mesh edges**, so they zigzag on a coarse or irregular mesh. *Smooth Polyline on
  Surface* and *Embed Polyline in Surface* are the way to a straight line, at the price of new
  vertices.
- **UV view.** A surface pick works only in the 3D view, so *Path* does too. A plain click works in
  both.
- **Polylines.** The search runs over faces, so *Path* is there only on a surface. A plain click takes a polyline's edge.

## Following a crease

A double click that selects a whole crease was the third idea. I would not build it now: two clicks
in *Path* mode do the same, with the ends where the user wants them, and a
crease has no clear end on a scan or at a junction. *Select Crease Edges* already takes all of them
at once.

## Stages

| Stage | Deliverable | Acceptance |
| --- | --- | --- |
| A (done 2026-12-22) | Click to toggle one face, vertex or edge. | The front element only; nothing on the background; both sides of a surface edge; point clouds, polylines and the UV view (`screenPointTogglesTheElementUnderIt`). |
| B (done 2026-12-22) | The path filter and *Path* mode, without preview: the start point is marked. | Every face sharing an edge agrees. Polygon diagonals are never taken. The vertex scalar is unchanged. Disconnected points are refused. `shortestPathSelectsAChainOfEdges`. The clicks themselves need a hand check. |
| C | Live preview. | The previewed path is the one the click selects. Hand check for lag on a mesh of about a million faces. |
| D, if wanted | Crease attraction. | On the cube, the path follows the rim. Time at 1.3M faces, and a default chosen on real models. |

C is worth deciding after trying B.

## Open decisions

1. **Live preview** (stage C): worth its cost, after trying *Path* mode?
2. **Crease attraction** (stage D): only if real models show the need.
3. **Following a crease** by double click: leave it out, as argued above?
