#include "hoppefilterplugin.h"

#include "hoppebridge.h"

#include "attributecarry.h"
#include "document.h"
#include "meshfilterpluginmanager.h"
#include "vcgmesh.h"

#include <QMatrix4x4>
#include <QObject>

#include <exception>
#include <vector>

#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <wrap/io_trimesh/io_mask.h>

namespace {

constexpr QLatin1StringView kFilterReconstruct("reconstruct_surface_by_tangent_planes_hoppe");
constexpr QLatin1StringView kFilterReorder("reorder_faces_for_vertex_cache_hoppe");
constexpr QLatin1StringView kFilterOptimize("remesh_surface_by_mesh_optimization_hoppe");
using Mask = vcg::tri::io::Mask;
using Alloc = vcg::tri::Allocator<VCGMesh>;

MeshFilterRunResult fail(Document &doc, const QString &message)
{
    doc.finishFilterProgress(false, message);
    MeshFilterRunResult result;
    result.success = false;
    result.documentModified = false;
    result.errorMessage = message;
    return result;
}

MeshFilterRunResult reconstruct(const FilterParams &params, Document &doc)
{
    const int index = doc.currentMeshIndex();
    if (index < 0 || index >= doc.meshCount())
        return fail(doc, QObject::tr("No current mesh selected."));
    hoppe::ReconParams recon;
    recon.samplingDistance = float(params.getDouble(QStringLiteral("samplingDistance")));
    recon.gridSize = params.getInt(QStringLiteral("gridSize"), 0);
    recon.maxNeighbors = params.getInt(QStringLiteral("maxNeighbors"), 20);
    recon.minNeighbors = params.getInt(QStringLiteral("minNeighbors"), 4);
    recon.orientByNormals = params.getBool(QStringLiteral("orientByNormals"), false);
    if (recon.samplingDistance <= 0.f)
        return fail(doc, QObject::tr("The sampling distance must be greater than zero."));
    if (recon.minNeighbors > recon.maxNeighbors)
        return fail(doc, QObject::tr("Fewest Neighbors (%1) exceeds Most Neighbors (%2).")
                             .arg(recon.minNeighbors).arg(recon.maxNeighbors));

    // The points of the current layer, or of every visible one, as Screened Poisson takes them;
    // each layer's are brought into world space through its matrix, so the new layer needs none.
    std::vector<int> layers;
    if (params.getBool(QStringLiteral("visibleLayer"), false)) {
        for (int i = 0; i < doc.meshCount(); ++i)
            if (doc.mesh(i).visible)
                layers.push_back(i);
        if (layers.empty())
            return fail(doc, QObject::tr("Merge All Visible Layers is on, and no layer is visible."));
    } else {
        layers.push_back(index);
    }
    std::vector<float> points, normals;
    for (const int i : layers) {
        const Document::MeshEntry &layer = doc.mesh(i);
        if (recon.orientByNormals && !(layer.ioMask & Mask::IOM_VERTNORMAL))
            return fail(doc, QObject::tr("Orient by Normals needs per-vertex normals, and '%1' has none: compute "
                                         "them first, or turn the option off to orient by propagation.")
                                 .arg(layer.name));
        const QMatrix3x3 normalMatrix = layer.transform.normalMatrix();
        for (const VCGVertex &v : layer.mesh.vert) {
            if (v.IsD())
                continue;
            const QVector3D p = layer.transform.map(QVector3D(v.cP()[0], v.cP()[1], v.cP()[2]));
            points.insert(points.end(), {p.x(), p.y(), p.z()});
            if (recon.orientByNormals) {
                // Only the orientation counts, so the normal need not stay unit length.
                const float *m = normalMatrix.constData(); // column-major
                const float nx = v.cN()[0], ny = v.cN()[1], nz = v.cN()[2];
                normals.insert(normals.end(), {m[0] * nx + m[3] * ny + m[6] * nz,
                                               m[1] * nx + m[4] * ny + m[7] * nz,
                                               m[2] * nx + m[5] * ny + m[8] * nz});
            }
        }
    }
    if (points.size() < 6)
        return fail(doc, QObject::tr("The reconstruction needs at least two points."));

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Tangent Planes (Hoppe)"));
    hoppe::TriangleMesh out;
    try {
        out = hoppe::reconstructFromPoints(points, normals, recon);
    } catch (const std::exception &e) {
        return fail(doc, QObject::tr("The reconstruction stopped: %1").arg(QString::fromStdString(e.what())));
    }
    if (out.triangles.empty())
        return fail(doc, QObject::tr("Nothing was reconstructed: raise the sampling distance until the points "
                                     "within it connect into a surface."));

    VCGMesh result;
    auto vi = Alloc::AddVertices(result, out.positions.size() / 3);
    for (size_t i = 0; i < out.positions.size() / 3; ++i, ++vi)
        vi->P() = VCGMesh::CoordType(out.positions[3 * i], out.positions[3 * i + 1], out.positions[3 * i + 2]);
    auto fi = Alloc::AddFaces(result, out.triangles.size() / 3);
    for (size_t f = 0; f < out.triangles.size() / 3; ++f, ++fi)
        for (int k = 0; k < 3; ++k)
            fi->V(k) = &result.vert[size_t(out.triangles[3 * f + size_t(k)])];
    vcg::tri::UpdateBounding<VCGMesh>::Box(result);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(result);

    const int newIndex = doc.addMesh(result, {}, Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL);
    if (newIndex < 0)
        return fail(doc, QObject::tr("Failed to add the reconstructed mesh to the document."));
    doc.finishFilterProgress(true, QObject::tr("Reconstructed the surface."));

    MeshFilterRunResult run;
    run.success = true;
    run.documentModified = true;
    run.newMeshIndices << newIndex;
    run.infoMessages << QObject::tr("Reconstructed %1 faces and %2 vertices from %3 points.")
                            .arg(result.FN()).arg(result.VN()).arg(points.size() / 3);
    run.outputValues.insert(QStringLiteral("vertexCount"), result.VN());
    run.outputValues.insert(QStringLiteral("faceCount"), result.FN());
    return run;
}

MeshFilterRunResult optimize(const FilterParams &params, Document &doc)
{
    const int index = doc.currentMeshIndex();
    if (index < 0 || index >= doc.meshCount())
        return fail(doc, QObject::tr("No current mesh selected."));
    const int pointsIndex = params.getMesh(QStringLiteral("points"), index);
    if (pointsIndex < 0 || pointsIndex >= doc.meshCount())
        return fail(doc, QObject::tr("The layer of points does not exist."));
    Document::MeshEntry &entry = doc.mesh(index);
    const Document::MeshEntry &pointsEntry = doc.mesh(pointsIndex);
    VCGMesh &mesh = entry.mesh;
    if (mesh.FN() == 0)
        return fail(doc, QObject::tr("'%1' has no faces to optimize.").arg(entry.name));

    hoppe::MeshOptimizationParams optimization;
    const QString schedule = params.getString(QStringLiteral("schedule"));
    using S = hoppe::MeshOptimizationParams::Schedule;
    optimization.schedule = schedule == QLatin1String("simplify") ? S::Simplify
        : schedule == QLatin1String("quick")                      ? S::Quick
        : schedule == QLatin1String("zippy")                      ? S::Zippy
                                                                  : S::Reconstruct;
    optimization.representationEnergy = float(params.getDouble(QStringLiteral("representationEnergy")));
    if (!(optimization.representationEnergy >= 0.f))
        return fail(doc, QObject::tr("The representation energy must not be negative."));
    const RandomSeed seed = params.getRandomSeed();
    optimization.seed = seed.value;

    // The mesh: only the vertices its faces use, which are what the optimization moves.
    hoppe::TriangleMesh input;
    std::vector<int> vertexIndex(mesh.vert.size(), -1);
    for (const VCGFace &f : mesh.face) {
        if (f.IsD())
            continue;
        for (int k = 0; k < 3; ++k) {
            const size_t vi = size_t(vcg::tri::Index(mesh, f.cV(k)));
            if (vertexIndex[vi] < 0) {
                vertexIndex[vi] = int(input.positions.size() / 3);
                const auto &p = f.cV(k)->cP();
                input.positions.insert(input.positions.end(), {p[0], p[1], p[2]});
            }
            input.triangles.push_back(vertexIndex[vi]);
        }
    }
    // The points, brought into the frame of the mesh's layer when they come from another one.
    const QMatrix4x4 toMesh = entry.transform.inverted() * pointsEntry.transform;
    const QMatrix3x3 normalToMesh = toMesh.normalMatrix();
    const bool withNormals = pointsEntry.ioMask & Mask::IOM_VERTNORMAL;
    std::vector<float> points, normals;
    for (const VCGVertex &v : pointsEntry.mesh.vert) {
        if (v.IsD())
            continue;
        const QVector3D p = toMesh.map(QVector3D(v.cP()[0], v.cP()[1], v.cP()[2]));
        points.insert(points.end(), {p.x(), p.y(), p.z()});
        if (withNormals) {
            const float *m = normalToMesh.constData();   // Column-major.
            const auto &n = v.cN();
            normals.insert(normals.end(), {m[0] * n[0] + m[3] * n[1] + m[6] * n[2],
                                              m[1] * n[0] + m[4] * n[1] + m[7] * n[2],
                                              m[2] * n[0] + m[5] * n[1] + m[8] * n[2]});
        }
    }
    if (points.empty())
        return fail(doc, QObject::tr("'%1' has no points to fit.").arg(pointsEntry.name));

    doc.beginFilterProgress(QObject::tr("Remesh Surface by Mesh Optimization (Hoppe)"));
    hoppe::MeshOptimizationResult out;
    try {
        out = hoppe::optimizeMesh(input, points, normals, optimization);
    } catch (const std::exception &e) {
        return fail(doc, QObject::tr("The optimization stopped: %1").arg(QString::fromStdString(e.what())));
    }
    if (out.mesh.triangles.empty())
        return fail(doc, QObject::tr("The optimization left no faces: lower the representation energy."));

    // The optimized mesh replaces the layer's. Its connectivity is new and Meshfit keeps no record of where its
    // vertices came from, so colors, scalars and texture coordinates come back from the closest point of the old
    // surface.
    VCGMesh work;
    auto vi = Alloc::AddVertices(work, out.mesh.positions.size() / 3);
    for (size_t i = 0; i < out.mesh.positions.size() / 3; ++i, ++vi)
        vi->P() = VCGMesh::CoordType(out.mesh.positions[3 * i], out.mesh.positions[3 * i + 1],
                                     out.mesh.positions[3 * i + 2]);
    auto fi = Alloc::AddFaces(work, out.mesh.triangles.size() / 3);
    for (size_t f = 0; f < out.mesh.triangles.size() / 3; ++f, ++fi)
        for (int k = 0; k < 3; ++k)
            fi->V(k) = &work.vert[size_t(out.mesh.triangles[3 * f + size_t(k)])];
    const int verticesBefore = int(input.positions.size() / 3);
    const int facesBefore = int(input.triangles.size() / 3);
    replaceCarryingAttributes(mesh, work);
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
    entry.ioMask |= Mask::IOM_VERTCOORD | Mask::IOM_FACEINDEX | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;
    doc.markMeshGeometryChanged(index, QObject::tr("Optimized the mesh of '%1'").arg(entry.name));
    doc.finishFilterProgress(true, QObject::tr("Optimized the mesh."));

    MeshFilterRunResult run;
    run.success = true;
    run.documentModified = true;
    run.infoMessages << QObject::tr("Optimized %1 vertices and %2 faces into %3 vertices and %4 faces, fitting %5 points: "
                                    "distance rms %6, max %7.")
                            .arg(verticesBefore).arg(facesBefore).arg(mesh.VN()).arg(mesh.FN())
                            .arg(points.size() / 3).arg(out.rmsDistance).arg(out.maxDistance)
                     << seed.message();
    if (out.splitVertices > 0)
        run.infoMessages << QObject::tr("Split %1 vertices where two boundaries or two fans of faces met, as the "
                                        "method needs.").arg(out.splitVertices);
    run.outputValues.insert(QStringLiteral("vertexCount"), mesh.VN());
    run.outputValues.insert(QStringLiteral("faceCount"), mesh.FN());
    run.outputValues.insert(QStringLiteral("rmsDistance"), double(out.rmsDistance));
    run.outputValues.insert(QStringLiteral("maxDistance"), double(out.maxDistance));
    run.outputValues.insert(QStringLiteral("splitVertices"), out.splitVertices);
    return run;
}

// Puts the faces of `mesh` in the given order: order[k] is the index of the face that becomes face k. vcglib's
// reordering of the face vector, its optional components and its attributes moves elements only downward, as
// compaction does, so the faces are first appended again in the new order, each a full copy of its original
// (components, enabled optional components and named attributes), and the originals are then deleted and
// compacted away. The mesh must be compact.
void permuteFaces(VCGMesh &mesh, const std::vector<int> &order)
{
    const size_t n = mesh.face.size();
    Alloc::AddFaces(mesh, n);
    for (size_t k = 0; k < n; ++k) {
        const size_t from = size_t(order[k]);
        VCGFace &dst = mesh.face[n + k];
        VCGFace &src = mesh.face[from];
        dst.ImportData(src);
        for (int j = 0; j < 3; ++j)
            dst.V(j) = src.V(j);
        for (const auto &attribute : mesh.face_attr)
            attribute._handle->CopyValue(n + k, from, attribute._handle);
    }
    for (size_t i = 0; i < n; ++i)
        Alloc::DeleteFace(mesh, mesh.face[i]);
    Alloc::CompactFaceVector(mesh);
}

MeshFilterRunResult reorder(const FilterParams &params, Document &doc)
{
    const int index = doc.currentMeshIndex();
    if (index < 0 || index >= doc.meshCount())
        return fail(doc, QObject::tr("No current mesh selected."));
    Document::MeshEntry &entry = doc.mesh(index);
    VCGMesh &mesh = entry.mesh;
    if (mesh.FN() == 0)
        return fail(doc, QObject::tr("'%1' has no faces to reorder.").arg(entry.name));

    hoppe::ReorderParams reorderParams;
    reorderParams.cacheSize = params.getInt(QStringLiteral("cacheSize"), 16);
    reorderParams.lru = params.getBool(QStringLiteral("lruCache"), false);
    reorderParams.lookahead = params.getBool(QStringLiteral("lookahead"), false);

    doc.beginFilterProgress(QObject::tr("Reorder Faces for Vertex Cache (Hoppe)"));
    Alloc::CompactEveryVector(mesh);
    std::vector<int> triangles;
    triangles.reserve(mesh.face.size() * 3);
    for (const VCGFace &f : mesh.face)
        for (int k = 0; k < 3; ++k)
            triangles.push_back(int(vcg::tri::Index(mesh, f.cV(k))));
    const int vertexCount = int(mesh.vert.size());

    std::vector<int> order;
    int missesBefore = 0;
    try {
        missesBefore = hoppe::vertexCacheMisses(vertexCount, triangles, reorderParams.cacheSize, reorderParams.lru);
        order = hoppe::reorderForVertexCache(vertexCount, triangles, reorderParams);
    } catch (const std::exception &e) {
        return fail(doc, QObject::tr("The reordering stopped: %1").arg(QString::fromStdString(e.what())));
    }
    // The library returns each face once; anything else is a defect in it, not in the mesh.
    std::vector<char> seen(mesh.face.size(), 0);
    bool permutation = order.size() == mesh.face.size();
    for (size_t k = 0; permutation && k < order.size(); ++k) {
        permutation = order[k] >= 0 && size_t(order[k]) < seen.size() && !seen[size_t(order[k])];
        if (permutation)
            seen[size_t(order[k])] = 1;
    }
    if (!permutation)
        return fail(doc, QObject::tr("The reordering returned an order that is not a permutation of the faces; "
                                     "the mesh is left as it was."));

    permuteFaces(mesh, order);
    std::vector<int> reordered;
    reordered.reserve(triangles.size());
    for (const VCGFace &f : mesh.face)
        for (int k = 0; k < 3; ++k)
            reordered.push_back(int(vcg::tri::Index(mesh, f.cV(k))));
    const int missesAfter = hoppe::vertexCacheMisses(vertexCount, reordered, reorderParams.cacheSize, reorderParams.lru);

    doc.markMeshGeometryChanged(index, QObject::tr("Reordered the faces of '%1' for the vertex cache").arg(entry.name));
    doc.finishFilterProgress(true, QObject::tr("Reordered the faces."));

    const double faces = double(mesh.FN());
    MeshFilterRunResult run;
    run.success = true;
    run.documentModified = true;
    run.infoMessages << QObject::tr("Average cache misses per triangle (%1-entry %2 cache): %3 before, %4 after.")
                            .arg(reorderParams.cacheSize)
                            .arg(reorderParams.lru ? QStringLiteral("LRU") : QStringLiteral("FIFO"))
                            .arg(missesBefore / faces, 0, 'f', 3)
                            .arg(missesAfter / faces, 0, 'f', 3);
    run.outputValues.insert(QStringLiteral("missesBefore"), missesBefore);
    run.outputValues.insert(QStringLiteral("missesAfter"), missesAfter);
    run.outputValues.insert(QStringLiteral("acmrBefore"), missesBefore / faces);
    run.outputValues.insert(QStringLiteral("acmrAfter"), missesAfter / faces);
    return run;
}

} // namespace

QString HoppeFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.hoppe");
}

QString HoppeFilterPlugin::name() const
{
    return QStringLiteral("Mesh Processing Library (Hoppe)");
}

MeshFilterRunResult HoppeFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    if (filterId == kFilterReconstruct)
        return reconstruct(params, doc);
    if (filterId == kFilterReorder)
        return reorder(params, doc);
    if (filterId == kFilterOptimize)
        return optimize(params, doc);
    MeshFilterRunResult result;
    result.errorMessage = QObject::tr("Unknown filter: %1").arg(filterId);
    return result;
}

void registerHoppeFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<HoppeFilterPlugin>());
}
