#include "hoppebridge.h"

#include "hoppeentries.h"

#include "libHh/Map.h"
#include "libHh/VertexCache.h"

#include <stdexcept>
#include <string>

namespace hoppe {

namespace {

// A GMesh's triangles as flat arrays, its vertices numbered in id order.
TriangleMesh toTriangleMesh(const hh::GMesh &mesh)
{
    TriangleMesh out;
    hh::Map<hh::Vertex, int> index;
    for (hh::Vertex v : mesh.ordered_vertices()) {
        index.enter(v, int(out.positions.size() / 3));
        const hh::Point &p = mesh.point(v);
        out.positions.insert(out.positions.end(), {p[0], p[1], p[2]});
    }
    for (hh::Face f : mesh.ordered_faces()) {
        if (mesh.num_vertices(f) != 3)
            throw std::runtime_error("the library produced a face that is not a triangle");
        for (hh::Vertex v : mesh.vertices(f))
            out.triangles.push_back(index.get(v));
    }
    return out;
}

// Triangles as a GMesh whose vertex and face ids are their 0-based indices plus one, as MeshReorder expects; the
// vertices at `positions` (three floats each) when given.
hh::GMesh toGMesh(int vertexCount, const std::vector<int> &triangles, const std::vector<float> &positions = {})
{
    hh::GMesh mesh;
    for (int i = 0; i < vertexCount; ++i) {
        const hh::Vertex v = mesh.create_vertex();
        if (!positions.empty())
            mesh.set_point(v, hh::Point(positions[3 * size_t(i)], positions[3 * size_t(i) + 1],
                                  positions[3 * size_t(i) + 2]));
    }
    for (size_t f = 0; f < triangles.size() / 3; ++f) {
        hh::Vec3<hh::Vertex> va;
        for (int k = 0; k < 3; ++k) {
            const int vi = triangles[3 * f + size_t(k)];
            if (vi < 0 || vi >= vertexCount)
                throw std::runtime_error("a face refers to a vertex that does not exist");
            va[k] = mesh.id_vertex(vi + 1);
        }
        if (!mesh.legal_create_face(va))
            throw std::runtime_error("face " + std::to_string(f) + " makes the mesh non-manifold, or duplicates or "
                                     "flips a neighbor: the method needs an oriented 2-manifold");
        mesh.create_face(va);
    }
    return mesh;
}

} // namespace

TriangleMesh reconstructFromPoints(const std::vector<float> &points, const std::vector<float> &normals,
    const ReconParams &params)
{
    hh::Array<hh::Point> co(int(points.size() / 3));
    for (int i = 0; i < co.num(); ++i)
        co[i] = hh::Point(points[3 * size_t(i)], points[3 * size_t(i) + 1], points[3 * size_t(i) + 2]);
    hh::Array<hh::Vector> nor;
    if (params.orientByNormals) {
        if (normals.size() != points.size())
            throw std::runtime_error("orienting by normals needs a normal for every point");
        nor.init(co.num());
        for (int i = 0; i < nor.num(); ++i)
            nor[i] = hh::Vector(normals[3 * size_t(i)], normals[3 * size_t(i) + 1], normals[3 * size_t(i) + 2]);
    }
    hh::ReconOptions options;
    options.samplingd = params.samplingDistance;
    options.gridsize = params.gridSize;
    options.maxkintp = params.maxNeighbors;
    options.minkintp = params.minNeighbors;
    options.usenormals = params.orientByNormals ? 2 : 0;
    return toTriangleMesh(hh::recon_points(co, nor, options));
}

MeshOptimizationResult optimizeMesh(const TriangleMesh &mesh, const std::vector<float> &points,
    const std::vector<float> &normals, const MeshOptimizationParams &params)
{
    hh::Array<hh::Point> co(int(points.size() / 3));
    for (int i = 0; i < co.num(); ++i)
        co[i] = hh::Point(points[3 * size_t(i)], points[3 * size_t(i) + 1], points[3 * size_t(i) + 2]);
    hh::Array<hh::Vector> nor;
    if (normals.size() == points.size()) {
        nor.init(co.num());
        for (int i = 0; i < nor.num(); ++i)
            nor[i] = hh::Vector(normals[3 * size_t(i)], normals[3 * size_t(i) + 1], normals[3 * size_t(i) + 2]);
    }
    hh::MeshfitOptions options;
    using S = MeshOptimizationParams::Schedule;
    options.schedule = params.schedule == S::Simplify ? hh::MeshfitOptions::Schedule::simplify
        : params.schedule == S::Quick                 ? hh::MeshfitOptions::Schedule::quick
        : params.schedule == S::Zippy                 ? hh::MeshfitOptions::Schedule::zippy
                                                      : hh::MeshfitOptions::Schedule::reconstruct;
    options.crep = params.representationEnergy;
    options.seed = params.seed;
    hh::GMesh input = toGMesh(int(mesh.positions.size() / 3), mesh.triangles, mesh.positions);
    // Meshfit stops on a vertex shared by two boundary loops or two fans of faces, which tangent-plane
    // reconstruction leaves where the surface meets the edge of the data. Hoppe's pipeline splits them first
    // (Filtermesh -fixvertices, in demos/recon/recon_process): one copy of the vertex per fan.
    std::vector<hh::Vertex> notNice;
    for (const hh::Vertex v : input.vertices())
        if (!input.is_nice(v))
            notNice.push_back(v);
    for (const hh::Vertex v : notNice)
        input.fix_vertex(v);
    hh::MeshfitResult fitted = hh::meshfit(std::move(input), co, nor, options);
    MeshOptimizationResult result;
    result.splitVertices = int(notNice.size());
    result.mesh = toTriangleMesh(fitted.mesh);
    result.rmsDistance = fitted.rms_distance;
    result.maxDistance = fitted.max_distance;
    return result;
}

std::vector<int> reorderForVertexCache(int vertexCount, const std::vector<int> &triangles,
    const ReorderParams &params)
{
    hh::ReorderOptions options;
    options.cache_size = params.cacheSize;
    options.lru = params.lru;
    options.lookahead = params.lookahead;
    const hh::ReorderResult result = hh::reorder_for_vertex_cache(toGMesh(vertexCount, triangles), options);
    std::vector<int> order(size_t(result.face_ids.num()));
    for (int i = 0; i < result.face_ids.num(); ++i)
        order[size_t(i)] = result.face_ids[i] - 1;
    return order;
}

int vertexCacheMisses(int vertexCount, const std::vector<int> &triangles, int cacheSize, bool lru)
{
    auto cache = hh::VertexCache::make(lru ? hh::VertexCache::EType::lru : hh::VertexCache::EType::fifo,
        vertexCount + 1, cacheSize);
    int misses = 0;
    for (const int vi : triangles)
        misses += !cache->access_hits(vi + 1);
    return misses;
}

} // namespace hoppe
