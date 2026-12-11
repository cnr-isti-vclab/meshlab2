#include "rematchingfilterplugin.h"

#include "document.h"
#include "filterparam.h"
#include "meshscalars.h"
#include "meshfilterpluginmanager.h"
#include "vcgmesh.h"

#include "remesh.hpp"

#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/topology.h>
#include <wrap/io_trimesh/io_mask.h>

#include <QElapsedTimer>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr QLatin1StringView kRemesh("remesh_by_intrinsic_delaunay_sampling_rematching");

using Mask = vcg::tri::io::Mask;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult result;
    result.errorMessage = message;
    return result;
}

// Thrown from the progress report when the user cancels. The upstream core has no way to stop,
// but reports progress between its stages and every few samples, and holds only standard
// containers, so it unwinds cleanly.
struct Canceled {};

void report(double fraction, void *data)
{
    vcg::CallBackPos *cb = *static_cast<vcg::CallBackPos **>(data);
    if (cb && !cb(int(100 * fraction), "Remeshing"))
        throw Canceled{};
}

MeshFilterRunResult remesh(const FilterParams &params, Document &doc)
{
    const int index = doc.currentMeshIndex();
    if (index < 0 || index >= doc.meshCount())
        return fail(QObject::tr("No current mesh."));
    Document::MeshEntry &entry = doc.mesh(index);
    VCGMesh &m = entry.mesh;

    // The live vertices and faces, compacted. Each face carries its own index as its row, so
    // that every output triangle names the input face it was made from.
    std::vector<int64_t> vertexIndex(m.vert.size(), -1);
    std::vector<double> vertices;
    std::vector<size_t> liveVertices;
    for (size_t i = 0; i < m.vert.size(); ++i) {
        if (m.vert[i].IsD())
            continue;
        vertexIndex[i] = int64_t(liveVertices.size());
        liveVertices.push_back(i);
        for (int c = 0; c < 3; ++c)
            vertices.push_back(m.vert[i].cP()[c]);
    }
    std::vector<int64_t> faces, rows;
    std::vector<size_t> liveFaces;
    for (size_t i = 0; i < m.face.size(); ++i) {
        const VCGFace &f = m.face[i];
        if (f.IsD())
            continue;
        rows.push_back(int64_t(liveFaces.size()));
        liveFaces.push_back(i);
        for (int c = 0; c < 3; ++c)
            faces.push_back(vertexIndex[vcg::tri::Index(m, f.cV(c))]);
    }
    if (liveFaces.empty())
        return fail(QObject::tr("The mesh has no faces."));

    rm::Params p;
    p.num_samples = std::max(3, params.getInt(QStringLiteral("targetVertexCount")));
    p.resample = params.getBool(QStringLiteral("uniformResampling"));
    p.clean_small_components = params.getBool(QStringLiteral("removeSmallParts"));
    p.area_fraction = params.getDouble(QStringLiteral("smallPartArea"));
    p.isophotic_weight = std::clamp(params.getDouble(QStringLiteral("isophoticWeight")), 0.0, 1.0);
    p.max_flat_union_iterations = std::max(0, params.getInt(QStringLiteral("maxRefinementIterations")));
    const RandomSeed seed = params.getRandomSeed();
    p.seed = seed.value;
    p.progress = report;
    vcg::CallBackPos *cb = doc.progressCallback();
    p.user_data = &cb;

    QElapsedTimer timer;
    timer.start();
    rm::Result r;
    try {
        r = rm::remesh(vertices.data(), int64_t(liveVertices.size()), faces.data(), int64_t(liveFaces.size()),
                       rows.data(), 1, p);
    } catch (const Canceled &) {
        return fail(QObject::tr("Operation canceled."));
    } catch (const std::exception &e) {
        return fail(QObject::tr("ReMatching failed: %1").arg(QString::fromLocal8Bit(e.what())));
    }
    const double seconds = timer.elapsed() / 1000.0;
    const int64_t outVertices = int64_t(r.vertices.size() / 3), outFaces = int64_t(r.faces.size() / 3);
    if (outFaces == 0)
        return fail(QObject::tr("The remeshing produced no faces: is the mesh made only of slivers or "
                                "parts smaller than the small-part threshold?"));

    // The attributes that can follow: every output vertex is a blend of at most three input
    // vertices (its recipe), and every output triangle comes from one input face. Colors and
    // every scalar, the current one and the stored ones, are read here, by element index.
    using MeshScalars::Element;
    const int inputVertices = m.VN(), inputFaces = m.FN();
    const bool vertexColor = entry.ioMask & Mask::IOM_VERTCOLOR, faceColor = entry.ioMask & Mask::IOM_FACECOLOR;
    std::vector<vcg::Color4b> vertexColors, faceColors;
    if (vertexColor)
        for (const VCGVertex &v : m.vert)
            vertexColors.push_back(v.cC());
    if (faceColor)
        for (const VCGFace &f : m.face)
            faceColors.push_back(f.cC());
    struct Scalar {
        Element element;
        std::string name; // empty for the current scalar, in Q()
        std::vector<float> values;
    };
    std::vector<Scalar> scalars;
    for (const Element element : { Element::Vertex, Element::Face }) {
        if (MeshScalars::hasCurrent(entry, element))
            scalars.push_back({ element, {}, MeshScalars::currentValues(m, element) });
        for (const QString &name : MeshScalars::storedNames(m, element))
            scalars.push_back({ element, name.toStdString(), MeshScalars::storedValues(m, element, name.toStdString()) });
    }

    // Texture coordinates and curvature directions cannot: a corner's coordinates belong to its
    // source face, and the output vertex is not on that face in general. The layer keeps its
    // textures, which Clear() would drop, so that they can be transferred back.
    const bool hadTexCoords = (entry.ioMask & (Mask::IOM_WEDGTEXCOORD | Mask::IOM_VERTTEXCOORD)) != 0;
    const std::vector<std::string> textures = m.textures;
    m.Clear();
    m.textures = textures;
    if (m.vert.IsTexCoordEnabled())
        m.vert.DisableTexCoord();
    if (m.face.IsWedgeTexCoordEnabled())
        m.face.DisableWedgeTexCoord();
    if (m.vert.IsCurvatureDirEnabled())
        m.vert.DisableCurvatureDir();
    if (m.face.IsCurvatureDirEnabled())
        m.face.DisableCurvatureDir();
    entry.ioMask &= ~(Mask::IOM_WEDGTEXCOORD | Mask::IOM_VERTTEXCOORD);

    // An output vertex's value of a per-vertex quantity, given by the input element index.
    const auto blend = [&r, &liveVertices](int64_t v, const auto &value) {
        double sum = 0;
        for (int k = 0; k < 3; ++k)
            if (const double w = r.recipe_w[3 * v + k]; w != 0)
                sum += w * value(liveVertices[size_t(r.recipe_idx[3 * v + k])]);
        return sum;
    };
    vcg::tri::Allocator<VCGMesh>::AddVertices(m, size_t(outVertices));
    for (int64_t v = 0; v < outVertices; ++v) {
        VCGVertex &out = m.vert[size_t(v)];
        out.P() = vcg::Point3f(float(r.vertices[3 * v]), float(r.vertices[3 * v + 1]), float(r.vertices[3 * v + 2]));
        if (vertexColor)
            for (int c = 0; c < 4; ++c)
                out.C()[c] = (unsigned char)std::clamp(
                    std::lround(blend(v, [&vertexColors, c](size_t i) { return double(vertexColors[i][c]); })), 0L, 255L);
    }
    auto fi = vcg::tri::Allocator<VCGMesh>::AddFaces(m, size_t(outFaces));
    for (int64_t f = 0; f < outFaces; ++f, ++fi) {
        for (int c = 0; c < 3; ++c)
            fi->V(c) = &m.vert[size_t(r.faces[3 * f + c])];
        if (faceColor)
            fi->C() = faceColors[liveFaces[size_t(r.corner_rows[f])]];
    }
    for (const Scalar &scalar : scalars) {
        std::vector<float> values;
        if (scalar.element == Element::Vertex)
            for (int64_t v = 0; v < outVertices; ++v)
                values.push_back(float(blend(v, [&scalar](size_t i) { return double(scalar.values[i]); })));
        else
            for (int64_t f = 0; f < outFaces; ++f)
                values.push_back(scalar.values[liveFaces[size_t(r.corner_rows[f])]]);
        if (scalar.name.empty())
            MeshScalars::setCurrentValues(m, scalar.element, values);
        else
            MeshScalars::store(m, scalar.element, scalar.name, values);
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(m);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(m);
    if (m.face.IsFFAdjacencyEnabled())
        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(m);
    if (m.vert.IsVFAdjacencyEnabled() && m.face.IsVFAdjacencyEnabled())
        vcg::tri::UpdateTopology<VCGMesh>::VertexFace(m);
    entry.ioMask |= Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;
    doc.markMeshGeometryChanged(index, QObject::tr("Remeshed '%1'").arg(entry.name));

    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages
        << QObject::tr("Remeshed %1 vertices and %2 faces into %3 vertices and %4 faces in %5 s.")
               .arg(inputVertices).arg(inputFaces).arg(outVertices).arg(outFaces).arg(seconds, 0, 'f', 2)
        << QObject::tr("%1 samples: %2 from the farthest-point sampling, the rest added by %3 refinement passes.")
               .arg(r.num_samples).arg(std::min<int64_t>(p.num_samples, r.num_samples)).arg(r.iterations);
    if (p.max_flat_union_iterations > 0 && r.iterations >= p.max_flat_union_iterations)
        result.infoMessages << QObject::tr("The refinement stopped at its limit of %1 passes: some cells may still "
                                           "not be disks, so the topology may differ from the input's.")
                                   .arg(p.max_flat_union_iterations);
    if (hadTexCoords)
        result.infoMessages << QObject::tr("Texture coordinates were removed: transfer the texture back from a "
                                           "copy of the original layer.");
    result.infoMessages << seed.message();
    result.outputValues["vertexCount"] = qlonglong(outVertices);
    result.outputValues["faceCount"] = qlonglong(outFaces);
    result.outputValues["sampleCount"] = qlonglong(r.num_samples);
    result.outputValues["refinementIterations"] = qlonglong(r.iterations);
    result.outputValues["seconds"] = seconds;
    return result;
}

} // namespace

QString ReMatchingFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.rematching");
}

QString ReMatchingFilterPlugin::name() const
{
    return QObject::tr("ReMatching Filters");
}

MeshFilterRunResult ReMatchingFilterPlugin::runFilter(const QString &filterId, const FilterParams &params, Document &doc) const
{
    if (filterId == QString::fromLatin1(kRemesh))
        return remesh(params, doc);
    return fail(QObject::tr("Unknown filter id: %1").arg(filterId));
}

void registerReMatchingFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<ReMatchingFilterPlugin>());
}
