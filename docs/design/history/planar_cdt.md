# Planar constrained Delaunay triangulation, implemented 2026-12-17 to 18

How the planar tessellators work now is in the header comments of vcglib's
`vcg/space/planar_polygon_tessellation.h`; no code cites this document. This is the
proposal they were built from, moved here on 2026-12-18 and kept as the record: the ear
clipper it replaced and its costs, the four phases and how each departed from the plan, the
measurements against Triangle 1.6, and what was left open.

Status: **done**. Every planar tessellator in `planar_polygon_tessellation.h` builds the
constrained Delaunay triangulation directly, no ear clipping is left, and phase 4 made the
builder and the refinement faster, the latter with neighbour arrays (see "Phase 4 as
built"), then with a bucket queue and boundary tags (2026-12-18, "Refinement queue and
boundary tags"). The gaps that remain against Triangle are listed under "Open"; the
difference in Steiner point counts was judged not to matter (Paolo, 2026-12-18).

## Why

vcglib's planar tessellators (`vcg/space/planar_polygon_tessellation.h`) triangulate by ear
clipping. Holes are first bridged into the outer loop, and an optional pass of Lawson flips
then turns the result into the constrained Delaunay triangulation (CDT). Every stage is
quadratic or worse:

| Stage | Cost |
|---|---|
| `IsSimpleContour`, `ContoursIntersect` (input validation, every pair of segments) | O(n²) |
| Contour nesting (each contour against every other) | O(c²·n) |
| `MergeHole` (every outline vertex against every hole vertex, each checked against every segment) | O(h·n²) |
| Ear search, each ear tested against every vertex | O(n²) |
| Flips from an ear-clipped fan to the CDT | O(n²) flips in the worst case |

Measured against Triangle 1.6 (Release, Apple M3 Max), with the benchmark in
`/private/tmp/claude-501/s/728084984490/scratchpad/tribench/` (scratchpad, may be gone; its
design is summarised under Verification). The ear-clipping column is the run of 2026-12-17
that started this proposal; the other two are a run of 2026-12-18 on the finished code:

| Input | vcg ear clipping (before) | vcg CDT (finished) | Triangle |
|---|---|---|---|
| 10k-vertex polygon | 0.72 s | 16 ms | 16 ms |
| 30k-vertex polygon | 6.4 s | 56 ms | 97 ms |
| 100k-vertex polygon | over 60 s | 0.22 s | 0.78 s |
| 400 square holes | 7.8 s | 0.8 ms | 0.9 ms |
| 50 round holes (1856 points) | 9.8 s | 0.7 ms | 1.0 ms |
| 1600 square holes | over 60 s | 3.6 ms | 3.5 ms |
| 200 round holes (6656 points) | over 60 s | 2.9 ms | 3.9 ms |
| circle of 10 000 cocircular points | 0.64 s | 25 ms | 6.4 ms |
| refine 30°, circle of 10 000 | 0.78 s | 55 ms | 24 ms |
| refine 30° + boundary, 200 round holes | over 30 s | 16 ms | 8.6 ms |
| refine 30° + boundary, star of 3000 points | 2.0 s | 0.16 s | 1.48 s |
| refine 30° + boundary, comb of 200 teeth | 2.8 s | 0.24 s | 0.23 s |
| refine 30° + boundary, sliver 1:1e6 | 8.8 s | 0.58 s | 0.75 s |

The refinement rows before are the ear-clipping tessellator followed by the refinement as it
was after its boundary-split fix of 2026-12-17; on the 200 holes the tessellation alone ran
past the timeout. The refinement adds more points than Triangle (about 1.3 times on the
circle and the holes, 1.4–2.7 times with boundary splitting on spiky input; see "Open").

It is also the reason the isosurface filters could not use the planar caps (see
`planar-tessellator-does-not-scale` in the session memory: one Perlin-noise face with 178
loops took 278 s and was rejected).

Ear clipping exists to produce *some* triangulation, which the flips then throw away. The
proposal is to build the CDT directly, which removes the bridging and the all-pairs
validation along with the ears.

## Callers (measured with grep, 2026-12-17)

| Caller | Function | Typical input |
|---|---|---|
| `vcg/complex/algorithms/clip.h:475` (Trim Surface by Plane caps, `CapPlanarBoundary`) | `TessellatePlanarContours2` + `RefinePlanarTriangulation2` | cut outlines, 10²–10⁵ points, a few loops |
| `plugins/filter_meshing/meshingfilterplugin.cpp:438` (planar section surface) | `TessellatePlanarContours2` + refinement | same |
| `wrap/io_trimesh/import_off.h:530`, `import_ply.h:996`, `import_obj.h:496`, `complex/algorithms/polygon_support.h:116` | `TessellatePlanarPolygon3` | one polygon face, usually 4–20 points |
| `complex/algorithms/curve_on_manifold.h:1807` (CoMEmbed) | `FlipToConstrainedDelaunay` only | not affected by this proposal |

`delaunay = false` had no caller outside the tests (dropped in phase 1).

## Proposed algorithm

All in `planar_polygon_tessellation.h`, behind the existing signatures.

1. **Exact incircle.** Add an adaptive `InCircle2D`, in the same style as the existing
   `Orient2D`: a floating-point filter, then an exact expansion when the filter cannot
   decide. About 60 lines. The current flips use the length-only test `cos C + cos D < 0`
   (made robust on 2026-12-17). That test stays for `FlipToConstrainedDelaunay`, whose
   CoMEmbed caller measures lengths in a different frame from its orientations. The builder
   works in a single frame and uses the exact test.
2. **Delaunay triangulation of the points.**
   - Insert the points one at a time, with Lawson flips. The insertion order is spatially
     coherent but randomized (BRIO: random rounds, each sorted along a Morton curve).
   - Locate each point by walking from the last inserted triangle.
   - Start from a large enclosing triangle. Its vertices do not change the result inside
     the region: they are outside every constraint and cannot be seen across one, so the
     final step discards them along with the outside triangles.
   - Reuse `FlipTriangulation` for the flips and the edge map.
   - A point equal to one already inserted is a repeated point: it is merged into that
     vertex, and every input index of it maps to the same triangulation vertex.
3. **Constraint recovery.**
   - For each contour edge (a, b) that is not already a triangulation edge, walk from a
     towards b, collecting the edges it crosses.
   - Remove them and retriangulate the two pseudo-polygons on either side as CDTs (Anglada
     1997, the method Triangle and the CDT library use). The cost is linear in the number
     of crossed edges, and consecutive contour points are usually already Delaunay
     neighbours, so this rarely costs anything.
   - A vertex lying exactly on (a, b) (exact `Orient2D` of 0, between the endpoints) means
     a vertex touches the edge: split (a, b) there and recover the two pieces.
   - Crossing an edge that is already constrained, away from a vertex, means two segments
     cross: refuse.
   - Each constrained edge remembers how many input segments lie on it. A segment given
     twice (a zero-area spike, or two contours sharing an edge) toggles parity twice, so
     even-odd treats it as no boundary at all.
4. **Inside and outside.** Flood the triangles from the enclosing triangle (outside), toggling
   parity at each constrained edge. This is the even-odd rule the function documents today,
   and it replaces the nesting computation, the per-triangle `PointInContour` check and the
   area check.
5. **Output.** Return the inside triangles, counterclockwise, indexing the flattened input
   points, exactly as today. `TessellatePlanarPolygon2` and `TessellatePlanarPolygon3`
   become one-contour calls into the same code. `TessellatePlanarPolygon3` keeps its
   non-planar fallback.

The expected cost is O(n log n) for the points plus linear time for the constraints and the
flood.

**Code size.** About 400 lines are removed: `TessellateWeaklySimpleContour`, `MergeHole`,
`BridgeIsVisible`, `IsSimpleContour`, `ContoursIntersect`, the ear clipping in
`TessellatePlanarPolygon2`, and the nesting code, along with whichever epsilon helpers
(`SamePoint`, `PointOnSegment`, `SegmentsIntersect`, `PointInContour`) end up with no
remaining use. About 350 are added: the exact incircle, the builder, the constraint
recovery and the flood. The net is roughly even, with every remaining decision made by an
exact predicate instead of an epsilon.

## Phases

1. **Exact incircle,** plus a test in `tests/test_document.cpp` on nearly cocircular points.
   *Done 2026-12-17, together with dropping `delaunay = false`.*
2. **Builder and switch.** Add the builder, the flood, the handling of touching input and
   the refusal of crossings behind
   `TessellatePlanarContours2`, keeping ear clipping until parity is shown. Parity means:
   - the benchmark's exact checker accepts every output;
   - repeated points, touching vertices and touching contours are triangulated, and
     crossings are still refused;
   - the MeshLab tests pass.

   Then switch over.

   *Done 2026-12-17; see "Phase 2 as built" below.*
3. **Polygons and cleanup.** Route `TessellatePlanarPolygon2`/`3` through the builder and
   delete the ear clipping and the bridging.
   - `loadConcavePolygonFormatsPreserveFauxEdges` and the polygon import tests pin counts,
     not particular diagonals; this needs checking when the phase starts.

   *Done 2026-12-17; see "Phase 3 as built" below.*
4. **Speed (optional).**
   - Replace `FlipTriangulation`'s `unordered_map` edge index with a neighbour array, as
     the builder now has, for the refinement. Today the refinement is 10–30× slower than
     Triangle at the same point count.
   - Make the builder cheaper on small polygons (5–20 vertices, now 1.5–6 µs each, 5–8×
     the ear clipper's): legalize by triangle and edge instead of looking edges up by their
     vertices, and keep the triangle arrays in one allocation.
   - Make the exact predicates allocation-free (fixed-size expansions), which is what
     cocircular input pays for (8 ms for a 1000-point circle, Triangle 1.3 ms).

   *Done 2026-12-17, the refinement's neighbour arrays on 2026-12-18; see "Phase 4 as built"
   and "Refinement queue and boundary tags" below.*

## Verification

- The benchmark compares vcg with Triangle on about 40 inputs:
  - polygons up to 1e5 points;
  - up to 1600 holes;
  - nearly collinear and cocircular inputs, combs, spirals, slivers and 0.5° wedges;
  - coordinate offsets up to 1e15 and scales of 1e±150;
  - invalid inputs.

  Each case runs in a forked child with a timeout. A GMP checker verifies every output:
  exact orientation, edge manifoldness, boundary on the input segments, exact area and exact
  incircle.
- Targets:
  - a 1e5-vertex polygon in under 1 s;
  - 1600 holes in under 50 ms;
  - outputs identical to the CDT (no exact-incircle violations apart from cocircular ties);
  - touching inputs triangulated and crossings refused.
- MeshLab: the `planar*` document tests, the `trimByPlane*`, `planeCaps*`, `planarSection*`
  and polygon-import tests, and the Buddha 500k plane-capping sweep (see
  `plane-capping-stress-case` in the session memory).

## Alternatives considered

- **earcut.hpp-style ear clipping** (z-order hash for the ear tests, holes eliminated by a
  ray cast to the nearest segment). A smaller change, but still O(n²) in the worst case,
  still needs the flips afterwards, and the O(n²) validation would need a sweep of its own.
- **Sweep-line CDT** (Domiter and Žalik 2008, as in poly2tri). Also O(n log n) with native
  holes. Its advancing front and basin filling are more intricate, and it shares nothing
  with the refinement.
- **Monotone decomposition, then flips.** An O(n log n) triangulation that still has to be
  flipped to the CDT, so more code for the same result.
- **An external library.** artem-ogre/CDT (MPL-2.0) is compatible but adds a dependency to
  a header-only library. Triangle is not GPL-compatible and stays reference only.

## Decisions (Paolo, 2026-12-17)

1. **Touching input is accepted.** Repeated points are merged. A vertex lying on another
   contour's segment, or on a non-adjacent segment of its own contour, splits that segment.
   Contours that touch at a vertex share it. The even-odd flood handles all of these.
   Segments that properly cross are still refused: accepting them would mean inventing
   intersection points, which was not asked for.
2. **`delaunay = false` is dropped.** Done in phase 1: `TessellatePlanarContours2` and
   `TessellatePlanarContours3` always return the constrained Delaunay triangulation. The 3D
   version measures angles in the plane of the contours, not in the axis projection.

## Phase 2 as built (2026-12-17)

`planar_polygon_detail::ConstrainedDelaunay2` (about 290 lines) and
`ConstrainedDelaunayContours` (about 60) replace the ear-clipped contour path. The ear
clipper behind the contours and its helpers are deleted: `EarClipContours`,
`TessellateWeaklySimpleContour`, `MergeHole`, `BridgeIsVisible`, `IsSimpleContour`,
`ContoursIntersect`, `SegmentsIntersect`, `OrientationSign` and `SamePoint`. The header is
nine lines shorter. `PointInContour` and `SignedDoubleArea` stay: `handle_tunnel_loops.h`
uses them.

Where it differs from the plan above:
- **Its own neighbour arrays, not `FlipTriangulation`.** The builder keeps three neighbours
  and three constraint counts per triangle, which phase 4 proposes for the refinement too.
- **Constraint recovery by flips (Sloan 1993), not pseudo-polygon retriangulation.** Each
  crossed edge whose quadrilateral is strictly convex is flipped, and queued again while
  its replacement still crosses. The new edges are then legalized with the segment already
  constrained. It is shorter than Anglada's method and has the same cost here, where few
  edges are crossed.
- **A power-of-two rescale of the input.** It is exact, and it keeps the incircle's
  fourth-power products from overflowing or underflowing. Without it the 1e±150 inputs took
  5–13 times longer and relied on the predicates working outside their assumptions.
- **`TessellatePlanarContours3`** builds in the axis projection, then runs the existing
  3D-metric flips, as the notes for phase 2 recommended.
- **Callers that index real vertices.** The tessellator merges coincident points into the
  first input index. `CapPlanarBoundary` (`clip.h`) therefore refuses to cap a group of
  loops in which two *distinct* mesh vertices lie at one point. That means two shells
  meeting there, and its per-outline fallback closes each shell on its own. Without this,
  two interpenetrating cubes, whose outlines happen to cross at vertices both have, were
  capped by even-odd and left 8 edges open. The planar section surface removes the
  unreferenced duplicates from its cap.

A crossing *at a shared vertex* is not refused. On the segments alone it cannot be told
from contours touching there, and even-odd gives the same region either way. Only the
traversal order of the contours would distinguish them.

Measured (Release, Apple M3 Max, the benchmark above):

| Input | ear clipping (before) | CDT builder | Triangle |
|---|---|---|---|
| 10k-vertex polygon | 0.72 s | 25 ms | 16 ms |
| 100k-vertex polygon | over 60 s | 0.33 s | 0.79 s |
| 400 square holes | 7.8 s | 2.5 ms | 0.9 ms |
| 1600 square holes | over 60 s | 9.7 ms | 3.7 ms |
| 200 round holes (6656 points) | over 60 s | 5.8 ms | 4 ms |
| circle of 1000 cocircular points | 7.9 ms | 8.2 ms | 1.3 ms |

- **Checks.** The exact checker accepts every output. In all, 35 cases are triangulated and
  2 refused: the bowtie, and the 1e15 offset, whose rounded input has 829 proper crossings
  (counted exactly). The invalid-input group (repeated point, hole touching at a vertex,
  vertex on a segment, zero-area spike) is now triangulated exactly.
- **Fuzzing.** 3000 random sets of grid cells, each cell a separate contour, some split
  along a diagonal or with a vertex in mid-side, some offset by 2^30. The result was exact
  union areas, no inverted or non-manifold triangles and no exact-incircle violations.
- **Remaining timeout.** The 10k-point star with boundary refinement (Triangle times out
  too).
- **Remaining slow case.** Cocircular input: every incircle falls through to the exact
  expansion, which allocates. That is phase 4 material.
- **Real-scan capping sweep.** 8 normals × 5 offsets on bunny70k, Shepard_1M and Ruth_1M,
  against the committed tessellator: identical closed counts (29, 38 and 34 of 40, the open
  ones running into the scans' own holes), no non-manifold edges added, and identical
  overlap. The sweep total on Ruth_1M went from 19.9 s to 14.3 s. The Buddha 500k model is
  no longer on disk.

## Phase 3 as built (2026-12-17)

`TessellatePlanarPolygon2` is the builder on one contour, with the polygon contract kept
strict. Importers and `polygon_support.h` turn every triangle corner into a face corner, and
mark faux edges by whether two corners are consecutive. So the result must be n−2 triangles
using all n corners. Anything else is refused, and `TessellatePlanarPolygon3` falls back to
its fan as before:
- a polygon passing twice through one point leaves a corner unused;
- a vertex on another edge splits that edge, giving n−1 triangles and a T-junction with the
  neighbouring face.

The input's winding is kept: the exact turn at the lowest vertex decides whether the
counterclockwise output is flipped. `PointInTriangle`, the last helper only the ear clipper
used, is gone.

**Quads take a direct path,** since they are most polygon faces and the general builder
costs 2 µs even on four points. The exact turn at each corner decides:
- all four the same way: convex, and the diagonal comes from the incircle filter alone;
  within rounding of cocircular (every rectangle) both diagonals are Delaunay, and the
  shorter one is taken, so grid quads never reach the exact expansion;
- one the other way: reflex, and the diagonal starts there;
- anything else (a zero, or two each way as in a bowtie): the general path.

On 2 million random quads with small integer coordinates (collinear, repeated, crossing and
cocircular cases in quantity), the direct path accepted and refused exactly what the general
path did, and chose the same diagonal except on 7923 exactly cocircular quads.

Per polygon, in `TessellatePlanarPolygon3`, Release, Apple M3 Max:

| Vertices | ear clipping (before) | now |
|---|---|---|
| 4 | 0.18 µs | 0.06 µs |
| 5 | 0.21 µs | 1.5 µs |
| 8 | 0.30–0.39 µs | 2.3 µs |
| 20 | 1.0 µs | 5.6 µs |
| 64 | 9.3 µs | 22 µs |
| 200 | 76 µs | 91 µs |

A mesh of a million quads imports faster than before. One of a million hexagons spends
about 1.5 s more triangulating (phase 4).

**A bug found on the way.** For input with no extent (all points one point), the enclosing
triangle was sized from the x coordinate alone. At x = 0 it collapsed onto the point, and the
point location walked forever. Since phase 2, a contour of four copies of one point hung
`TessellatePlanarContours2`. It is now sized from both coordinates, or 1 at the origin.

## Phase 4 as built (2026-12-17)

**Builder.**
- **Legalization by triangle.** After a point goes in, only the edges facing it can be
  illegal, and flipping one gives two triangles that have the point again. So the queue holds
  triangles, not vertex pairs, and nothing is looked up by walking a vertex's fan (de Berg et
  al., 9.3). Constraint recovery keeps the edge-based legalization.
- **One triangle array** (vertices, neighbours, constraint counts together) instead of three.
- **A core on flat input,** `ConstrainedDelaunayLoops(points, loop ends, ...)`, behind both
  the contour and the polygon entry points. The input is moved into the builder rather than
  copied. Without repeated points (the usual case) the merge maps are not built. The region
  is appended straight to the output. A polygon now costs 8 heap allocations, not 29.
- **An asymmetric enclosing triangle.** The old one was mirror-symmetric about the input's
  centre, so two input points at one height on either side of it were exactly cocircular with
  two enclosing vertices. That sent one incircle test per polygon face to the exact fallback.
- **Allocation-free exact predicates.** `Expansion<N>` is a fixed-capacity array on the stack,
  sized by the operations that make it (an incircle's sum is at most 1536 components, about
  40 KB of stack at worst). Zeros are still dropped, so few components are used.

**Strict polygons, a phase-3 bug.** `TessellatePlanarPolygon2` used to judge simplicity by
the result: n−2 triangles on all n corners. A polygon crossing itself through a vertex that
lies on two of its other edges passes that check. The builder splits both edges there, and by
coincidence the even-odd region still has n−2 triangles, covering the wrong area. A fuzz of
300 000 random small-integer polygons found 72 non-simple ones accepted, 21 with a wrong
region. The builder now records whether it split a segment, and
`ConstrainedDelaunayLoops(..., simple = true)` refuses repeated points and splits outright. With
crossings already refused, that accepts exactly the simple polygons. The fuzz now agrees with
a brute-force exact simplicity test on every case. The used-corner array went with it.

**Refinement: neighbour arrays.** `FlipTriangulation` used to find edges through a hash map
from directed edges to corners: first `std::unordered_map`, which allocated a node on every
edge written (65% of the refinement), then a flat open-addressing `EdgeMap`, whose random
probes were then the cost. Now each corner knows the corner across its edge and each vertex
one of its corners. A neighbour is one array read, and an edge (a, b) is found by turning
around a for at most 16 steps, then around b. Without that fallback, a vertex with thousands
of triangles (fan-like triangulations of cocircular points, as on a cylinder cut straight
across) made the circle of 10 000 points twice as slow as with the hash map.

- **Interface.** The generic `Set(t, a, b, c)` and `Add` are gone. Triangles change only
  through `Flip`, `SplitTriangle` and `SplitEdge`, which keep the adjacency and lay out
  triangles as `Set`/`Add` did. The journal logs every array write, so `Undo` restores the
  state exactly.
- **Hints.** Queued edges and queued bad triangles carry the corner where they were made, used
  while it still holds them, so most lookups are skipped.
- **Vertices where the region touches itself.** Touching contours give such vertices several
  fans of triangles that do not reach each other, and one stored corner would miss the other
  fans. They keep one corner per fan. Flips and splits never create or merge fans, so these
  vertices come only from the input. A test in `planarContoursAcceptTouchingInput` flips a
  diagonal that only that list reaches.
- **Output is bit-identical** to the hash-map version: on every benchmark case, on 108
  refinement and 3D-contour cases hashed in full (points, triangles, Steiner records), and
  in the test above. Every decision is the same, only made faster.
- **`EdgeMap` stays,** to build the adjacency once. (The refinement's boundary-edge maps went
  on 2026-12-18, below.)

Measured (Release, Apple M3 Max, the benchmark above, run alone; phase 3 → phase 4):

| Input | phase 3 | phase 4 | Triangle |
|---|---|---|---|
| 10k-vertex polygon | 23 ms | 17 ms | 17 ms |
| 100k-vertex polygon | 0.31 s | 0.22 s | 0.77 s |
| circle of 1000 cocircular points | 8.0 ms | 2.5 ms | 1.4 ms |
| circle of 10 000 cocircular points | 92 ms | 25 ms | 6.4 ms |
| 1600 square holes | 9.0 ms | 3.3 ms | 3.6 ms |
| 200 round holes (6656 points) | 4.3 ms | 3.0 ms | 3.6 ms |
| refine 30°, circle of 10 000 | 250 ms | 75 ms | 27 ms |
| refine 30° + boundary, star 3000 | 1.97 s | 0.50 s | 1.58 s |
| refine 30° + boundary, sliver 1:1e6 | 8.9 s | 2.1 s | 0.76 s |
| refine 30°, 200 round holes | 55 ms | 21 ms | 9.2 ms |

Per polygon, in `TessellatePlanarPolygon3`:

| Vertices | ear clipping | phase 3 | phase 4 |
|---|---|---|---|
| 4 | 0.18 µs | 0.06 µs | 0.06 µs |
| 5 | 0.21 µs | 1.5 µs | 0.61 µs |
| 8 | 0.30–0.39 µs | 2.3 µs | 0.95 µs |
| 20 | 1.0 µs | 5.6 µs | 2.6 µs |
| 64 | 9.3 µs | 22 µs | 9.1 µs |
| 200 | 76 µs | 91 µs | 47 µs |

Small polygons still cost about three times what ear clipping did. What remains is the
algorithm itself: inserting into an enclosing triangle, incircle tests, the flood. A million
hexagons now spend about 0.5 s more than before phase 3, down from 1.5 s.

**Checks.**
- The benchmark's exact checker accepts every output; statuses are unchanged.
- The refinement adds slightly different point counts on some inputs. It starts from a
  different but equally valid CDT where the input has cocircular ties, because the enclosing
  triangle moved.
- The contour fuzz is clean (3000 runs).
- 2 million random quads: the direct path agrees with the strict general path.
- The polygon fuzz agrees with the brute-force simplicity test (above).
- The capping sweep on bunny70k, Shepard_1M and Ruth_1M is identical to phase 3.

## Refinement queue and boundary tags (2026-12-18)

Three changes in `RefinePlanarTriangulation2`:
- **Boundary tags.** A boundary corner of `FlipTriangulation` stores `-1 - tag` in `opp` where
  it used to store `-1`, and flips and splits carry it along (both halves of a split boundary
  edge keep it). The refinement tags each boundary corner with its input segment. This
  replaces the hash map from boundary edges to segments, and every "is this a boundary edge"
  lookup: an edge is on the boundary when its corner has no neighbour, which the walk and the
  encroachment checks already hold.
- **A bucket queue** for the bad triangles, as Triangle has, instead of a heap: 1024 buckets,
  roughly linear in the smallest angle, first in first out within a bucket.
- **Reused buffers** for the star of a new vertex and the edges it encroaches on.

Tags and buffers leave the output bit-identical (the 108-case hash, and the touching-input
cases). The queue changes the order points go in, so it changes which points are added:

| Input | before | after | Triangle |
|---|---|---|---|
| refine 30°, circle of 10 000 | 71 ms, 24 552 points | 55 ms, 25 790 | 25 ms, 19 221 |
| refine 30°, circle of 1000 | 5.9 ms, 2274 points | 5.2 ms, 2634 | 2.9 ms, 1907 |
| refine 30°, 200 round holes | 22 ms, 14 234 points | 17 ms, 14 242 | 8.6 ms, 10 747 |
| refine 30° + boundary, star 3000 | 0.48 s | 0.19 s | 1.55 s |
| refine 30° + boundary, comb of 200 teeth | 0.89 s | 0.24 s | 0.25 s |
| refine 30° + boundary, sliver 1:1e6 | 2.2 s | 0.60 s | 0.79 s |
| all refinement cases of the benchmark | 7.2 s, 6 767 357 points | 2.7 s, 6 770 751 | |

(Release, Apple M3 Max, run alone. "Before" is the committed neighbour-array version, which
is faster than the phase-4 table above.)

- **Point counts.** Within a few percent on most inputs. Cocircular input is the exception:
  every triangle along the circle starts with the same quality, and the order the heap broke
  those ties in happened to suit it: the bucket queue adds up to 16% more points. Last in
  first out within a bucket did worse there (27 723 points on the 10 000 circle); the bucket
  count, from 64 to 4096, moves the counts by a few percent either way.
- **Checks.** Same statuses on every benchmark case (188 accepted, 12 refused, 2 timeouts), the
  exact checker accepting every output. The capping sweep with 30° refinement and boundary
  splitting on bunny70k, Shepard_1M and Ruth_1M gives the same closed counts, overlap and
  non-manifold edges. The MeshLab document tests and the capping, section and polygon filter
  tests pass.

## Open

Left open when the proposal closed on 2026-12-18:

- **More points than Triangle.** On inputs that need interior points the refinement adds
  about 1.3 times Triangle's (1.34 on the circle of 10 000, 1.33 on 200 holes); with boundary
  splitting on spiky input (stars, combs, the 1e6 offset) 1.4–2.7 times. Judged not a big
  issue and not investigated: candidates are how Triangle chooses between the off-center and
  the circumcenter, and how it splits encroached segments near small input angles.
- **Cost per point.** On interior refinement still about 1.5 times Triangle's (1.6 on the circle
  of 10 000, 1.45 on 200 holes); on long thin regions with boundary splitting it is now below
  Triangle's. What is left is the point location walk, `Find` when a queued triangle has moved,
  and `MaxCos` with its three square roots per test.
- **Small polygons** cost about three times what ear clipping did (0.6 µs against 0.2 µs for a
  pentagon): the algorithm itself, as phase 4 found.
- **Cocircular input** in the builder: the circle of 10 000 points takes 25 ms, Triangle 6.4 ms.
- **The 10 000-point star with boundary refinement** times out at 30 s, as Triangle does.
- **The Buddha 500k sweep** named under Verification could not be run (the model is no longer
  on disk); bunny70k, Shepard_1M, Ruth_1M and a Perlin-noise isosurface took its place.
