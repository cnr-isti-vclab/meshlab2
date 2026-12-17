# Planar constrained Delaunay triangulation (replacing ear clipping)

Status: **proposal**, 2026-12-17. Nothing here is implemented.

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

Measured on 2026-12-17 against Triangle 1.6, with the benchmark in
`/private/tmp/claude-501/s/728084984490/scratchpad/tribench/` (scratchpad, may be gone; its
design is summarised under Verification):

| Input | vcg ear clipping | Triangle |
|---|---|---|
| 10k-vertex polygon | 0.72 s | 16 ms |
| 30k-vertex polygon | 6.4 s | 89 ms |
| 100k-vertex polygon | over 60 s | 0.76 s |
| 400 square holes | 7.8 s | 0.9 ms |
| 50 round holes (1856 points) | 9.8 s | 1 ms |
| 1600 square holes, or 200 round holes | over 60 s | 4 ms |

It is also the reason the isosurface filters could not use the planar caps (see
`planar-tessellator-does-not-scale` in the session memory: one Perlin-noise face with 178
loops took 278 s and was rejected).

Ear clipping exists to produce *some* triangulation, which the flips then throw away. The
proposal is to build the CDT directly, which removes the bridging and the all-pairs
validation along with the ears.

## Callers (measured with grep, 2026-12-17)

| Caller | Function | Typical input |
|---|---|---|
| `vcg/complex/algorithms/clip.h:475` (Trim Surface by Plane caps, `CapPlanarBoundary`) | `TessellatePlanarContours2(..., true)` + `RefinePlanarTriangulation2` | cut outlines, 10²–10⁵ points, a few loops |
| `plugins/filter_meshing/meshingfilterplugin.cpp:438` (planar section surface) | `TessellatePlanarContours2(..., true)` + refinement | same |
| `wrap/io_trimesh/import_off.h:530`, `import_ply.h:996`, `import_obj.h:496`, `complex/algorithms/polygon_support.h:116` | `TessellatePlanarPolygon3` | one polygon face, usually 4–20 points |
| `complex/algorithms/curve_on_manifold.h:1807` (CoMEmbed) | `FlipToConstrainedDelaunay` only | not affected by this proposal |

`delaunay = false` has no caller outside the tests.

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
   - A point equal to one already inserted is a repeated point: refuse it, as the contract
     requires today.
3. **Constraint recovery.**
   - For each contour edge (a, b) that is not already a triangulation edge, walk from a
     towards b, collecting the edges it crosses.
   - Remove them and retriangulate the two pseudo-polygons on either side as CDTs (Anglada
     1997, the method Triangle and the CDT library use). The cost is linear in the number
     of crossed edges, and consecutive contour points are usually already Delaunay
     neighbours, so this rarely costs anything.
   - Crossing an edge that is already constrained means two contours cross. A vertex
     lying exactly on (a, b) means a vertex touches an edge. Both are refused, as today.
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
2. **Builder and switch.** Add the builder, flood and refusals behind
   `TessellatePlanarContours2`, keeping ear clipping until parity is shown. Parity means:
   - the benchmark's exact checker accepts every output;
   - every refusal on invalid input is unchanged;
   - the MeshLab tests pass.

   Then switch over.
3. **Polygons and cleanup.** Route `TessellatePlanarPolygon2`/`3` through the builder and
   delete the ear clipping and the bridging.
   - `loadConcavePolygonFormatsPreserveFauxEdges` and the polygon import tests pin counts,
     not particular diagonals; this needs checking when the phase starts.
4. **Speed (optional).** Replace `FlipTriangulation`'s `unordered_map` edge index with a
   neighbour array (three ints per triangle), which both the builder and the refinement
   would use. Today the refinement is 10–30× slower than Triangle at the same point count.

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
  - unchanged refusals.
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

## Open questions

1. **Contract.** Keep refusing touching, repeated and crossing input, or accept it as
   Triangle does: merge duplicates, split segments where vertices touch them or where they
   cross? The CDT makes accepting it cheap. Grazing plane cuts sometimes produce outlines
   that touch at a vertex, and those caps fail today.
2. **`delaunay = false`.** Is a non-Delaunay output still wanted, or can the flag go once
   the output is always the CDT?
