#pragma once

// The programs of Hoppe's Mesh Processing Library that MeshLab calls in process, as functions. They are
// defined in the vendored program files (upstream/progs/*), patched for it and compiled with HH_NO_MAIN; see
// UPSTREAM.md. They use libHh's types, so only files compiled as part of this plugin include this header.
//
// Each throws std::runtime_error on input it rejects: the plugin defines HH_THROW_ON_ASSERT, which turns
// libHh's fatal assertions into exceptions. Calls to one program are serialized, since its state is global.

#include "libHh/Array.h"
#include "libHh/GMesh.h"
#include "libHh/Geometry.h"

namespace hh {

// progs/Recon: "Surface reconstruction from unorganized points" (Hoppe et al. 1992). Fits a tangent plane to
// the neighborhood of each point, orients the planes consistently by propagation along a minimum spanning tree,
// and contours the signed distance to them. The result is in the coordinates of the points.
struct ReconOptions {
  float samplingd = 0.f;  // Sampling density plus noise (delta + rho in the paper), in the points' units.
  int gridsize = 0;       // Contouring cells along the longest side of the bounding box; 0 derives it.
  int maxkintp = 20;      // Most points in a tangent-plane neighborhood.
  int minkintp = 4;       // Fewest points in a tangent-plane neighborhood.
  int prop = 2;           // Orientation propagation: 0 naive, 1 Euclidean MST, 2 Riemannian MST (the paper's).
  int usenormals = 0;     // Data normals: 0 ignore, 1 orient by them, 2 skip propagation, 3 use them exactly.
};
// `normals` is parallel to `points`, or empty.
[[nodiscard]] GMesh recon_points(CArrayView<Point> points, CArrayView<Vector> normals, const ReconOptions& options);

// progs/Meshfit: "Mesh optimization" (Hoppe et al. 1993). Optimizes the connectivity and the positions of a
// triangle mesh to fit a set of points with few vertices, minimizing E = E_dist + E_spring + E_rep by edge
// collapses, splits and swaps between continuous fits. Returns the optimized mesh, in the points' coordinates.
struct MeshfitOptions {
  enum class Schedule {
    reconstruct,  // -reconstruct: a global fit, then the decreasing spring schedule (the paper's reconstruction).
    simplify,     // -simplify: the spring schedule alone.
    quick,        // -quicksimplify: a shorter schedule.
    zippy,        // -zippysimplify: stochastic operations without local fits, the fastest.
  };
  Schedule schedule = Schedule::reconstruct;
  float crep = 1e-5f;  // Representation energy per vertex, relative to the squared size of the bounding box.
  float spring = 0.f;  // Starting spring constant; 0 starts the schedule at its own (1e-2).
  uint32_t seed = 0;   // Of Random::G, which picks the edges the stochastic operations try.
};
struct MeshfitResult {
  GMesh mesh;
  float rms_distance = 0.f;  // From the points to the mesh, in the points' units.
  float max_distance = 0.f;
};
[[nodiscard]] MeshfitResult meshfit(GMesh&& mesh, CArrayView<Point> points, CArrayView<Vector> normals,
                                    const MeshfitOptions& options);

// progs/MeshReorder: "Optimization of mesh locality for transparent vertex caching" (Hoppe 1999). Reorders the
// faces of a triangle mesh so that a vertex cache of the given size misses as little as possible.
struct ReorderOptions {
  int cache_size = 16;     // Entries in the simulated vertex cache.
  bool lru = false;        // Least-recently-used cache rather than first-in first-out (the paper's).
  bool lookahead = false;  // The paper's lookahead simulation (meshify5) rather than its faster successor (meshify10).
};
struct ReorderResult {
  Array<int> face_ids;           // The input mesh's face ids in the new order.
  Array<int> corner_vertex_ids;  // Three per face in the new order: its vertices, starting at the corner entered.
  int misses_before = 0;         // Simulated cache misses over all corners, in the input order.
  int misses_after = 0;          // The same in the new order.
};
// `mesh` must be a triangle mesh with vertex ids 1..num_vertices() and face ids 1..num_faces().
[[nodiscard]] ReorderResult reorder_for_vertex_cache(GMesh&& mesh, const ReorderOptions& options);

}  // namespace hh
