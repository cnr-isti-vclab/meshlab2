#pragma once

// The plugin's one door into Hoppe's Mesh Processing Library. hoppebridge.cpp is the only MeshLab file that
// includes libHh (whose Hh.h defines macros such as assertx and for_int that must not meet vcglib or Qt), and
// this interface uses only the standard library. Every function throws std::runtime_error, carrying libHh's
// message, on input the library rejects.

#include <vector>

namespace hoppe {

// A triangle mesh as flat arrays: three floats per vertex, three 0-based vertex indices per face.
struct TriangleMesh {
    std::vector<float> positions;
    std::vector<int> triangles;
};

struct ReconParams {
    float samplingDistance = 0.f;  // delta + rho in the paper, in the points' units; must be > 0.
    int gridSize = 0;              // Contouring cells along the bounding box's longest side; 0 derives it.
    int maxNeighbors = 20;         // Most points in a tangent-plane neighborhood.
    int minNeighbors = 4;          // Fewest points in a tangent-plane neighborhood.
    bool orientByNormals = false;  // Orient the tangent planes by the points' normals instead of propagation.
};

// Surface reconstruction from unorganized points (Hoppe et al. 1992). `normals` is parallel to `points` (three
// floats each) or empty; it is read only when orientByNormals is set.
TriangleMesh reconstructFromPoints(const std::vector<float> &points, const std::vector<float> &normals,
    const ReconParams &params);

struct MeshOptimizationParams {
    enum class Schedule { Reconstruct, Simplify, Quick, Zippy };
    Schedule schedule = Schedule::Reconstruct;
    float representationEnergy = 1e-5f;  // c_rep, relative to the squared size of the bounding box.
    unsigned seed = 0;
};
struct MeshOptimizationResult {
    TriangleMesh mesh;
    float rmsDistance = 0.f;  // From the points to the optimized mesh, in the points' units.
    float maxDistance = 0.f;
    int splitVertices = 0;    // Input vertices split first, being shared by two fans of faces.
};

// Mesh optimization (Hoppe et al. 1993): the connectivity and the positions of `mesh` optimized to fit `points`
// (three floats each) with few vertices. `normals` is parallel to `points` or empty. The mesh must be an oriented
// 2-manifold, possibly with boundary.
MeshOptimizationResult optimizeMesh(const TriangleMesh &mesh, const std::vector<float> &points,
    const std::vector<float> &normals, const MeshOptimizationParams &params);

struct ReorderParams {
    int cacheSize = 16;
    bool lru = false;        // Least-recently-used cache instead of first-in first-out (the paper's).
    bool lookahead = false;  // The paper's lookahead simulation instead of its faster successor.
};

// Transparent vertex caching (Hoppe 1999): the order in which to draw the faces of a triangle mesh so that a
// vertex cache misses least. Returns the 0-based face indices of `mesh` in the new order. The mesh must be an
// oriented 2-manifold, possibly with boundary.
std::vector<int> reorderForVertexCache(int vertexCount, const std::vector<int> &triangles,
    const ReorderParams &params);

// How many times a simulated vertex cache misses while the triangles are drawn in the given order, each face's
// corners in their own order.
int vertexCacheMisses(int vertexCount, const std::vector<int> &triangles, int cacheSize, bool lru);

} // namespace hoppe
