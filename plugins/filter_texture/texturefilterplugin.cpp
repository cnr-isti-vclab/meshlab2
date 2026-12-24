#include "texturefilterplugin.h"

#include "document.h"
#include "meshfilterpluginmanager.h"
#include "meshscalars.h"
#include "meshioplugin.h"
#include "src/core/pushpull.h"
#include "rastering.h"
#include "textureassociationutils.h"
#include "textureresampling.h"
#include "texture_packer.hpp"
#include "uvlayer.h"
#include "uvlayoutsvg.h"
#include "lengthunit.h"
#include <vcg/complex/append.h>
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/attribute_seam.h>
#include <vcg/complex/algorithms/parametrization/local_flattening.h>
#include <vcg/complex/algorithms/parametrization/voronoi_atlas.h>
#include <vcg/complex/algorithms/point_sampling.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/flag.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/selection.h>
#include <vcg/complex/algorithms/update/topology.h>
#include <vcg/complex/algorithms/update/texture.h>
#include <vcg/space/triangle2_packer.h>
#include <wrap/io_trimesh/io_mask.h>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QMatrix4x4>
#include <QVector4D>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <memory>
#include <optional>

namespace {
constexpr QLatin1StringView kFilterVoronoiAtlas("parametrize_by_voronoi_atlas_vcglib");
constexpr QLatin1StringView kFilterLocalFlattening("parametrize_surface_along_polyline_local_flattening");
constexpr QLatin1StringView kFilterWedgeToVertex("convert_per_wedge_uv_to_per_vertex_uv");
constexpr QLatin1StringView kFilterVertexToWedge("convert_per_vertex_uv_to_per_wedge_uv");
constexpr QLatin1StringView kFilterPlanarMapping("parametrize_by_flat_plane");
constexpr QLatin1StringView kFilterTriangleMapping("parametrize_by_trivial_per_triangle_layout");
constexpr QLatin1StringView kFilterSetDummyTexture("set_dummy_texture");
constexpr QLatin1StringView kFilterSetTextureFromFile("set_texture_from_file");
constexpr QLatin1StringView kFilterRemoveTextures("remove_textures");
constexpr QLatin1StringView kFilterRenameTexture("rename_texture");
constexpr QLatin1StringView kFilterColorToTexture("transfer_color_from_vertex_to_texture");
constexpr QLatin1StringView kFilterTextureToVertexColor("transfer_texture_color_from_another_layer_to_vertex");
constexpr QLatin1StringView kFilterTransferToTexture("transfer_vertex_attributes_from_another_layer_to_texture");
constexpr QLatin1StringView kFilterTextureToTexture("transfer_texture_from_another_layer");
constexpr QLatin1StringView kFilterObjectToTangentNormal("convert_object_space_normal_map_to_tangent_space");
constexpr QLatin1StringView kFilterPackTextures("pack_texture_images");
constexpr QLatin1StringView kFilterExportUvFlatPatternSvg("export_uv_flat_pattern_to_svg");

using Mask = vcg::tri::io::Mask;
namespace Tex = TextureAssociationUtils;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult r;
    r.success = false;
    r.documentModified = false;
    r.errorMessage = message;
    return r;
}

// Overwriting keeps each slot's texture name and replaces its image. The file it came from is
// left alone and stays the texture's path, so the texture shows changed; saving the mesh
// writes the new image beside it under a free name.
QStringList overwriteTextureNames(const Document::MeshEntry &entry, int slotCount)
{
    QStringList out;
    if (Document::meshImageCount(entry) < slotCount)
        return out;
    for (int i = 0; i < slotCount; ++i)
        out.push_back(Document::meshTextureDisplayName(entry, i));
    return out;
}

void keepOverwrittenTexturePaths(const Document::MeshEntry &entry, std::vector<MeshIOTextureAsset> &assets)
{
    for (int i = 0; i < int(assets.size()); ++i)
        assets[size_t(i)].sourcePath = Document::meshTextureSourcePath(entry, i);
}

// Each face's texture index, before a bake renumbers them.
std::vector<int> faceTextureIndices(const VCGMesh &mesh)
{
    std::vector<int> indices(mesh.face.size(), -1);
    for (size_t i = 0; i < mesh.face.size(); ++i)
        if (!mesh.face[i].IsD())
            indices[i] = mesh.face[i].cWT(0).N();
    return indices;
}

// After a bake appended its images as new slots: each new slot is the material its faces had,
// the baked image its base color, so that the material's other maps and factors stay with them.
void inheritMaterials(Document::MeshEntry &entry, int firstNewSlot, const std::vector<int> &before)
{
    std::vector<MeshIOMaterialSlot> &materials = entry.materialSet.entries;
    std::vector<bool> done(materials.size(), false);
    for (size_t i = 0; i < entry.mesh.face.size() && i < before.size(); ++i) {
        const VCGFace &f = entry.mesh.face[i];
        const int now = f.IsD() ? -1 : int(f.cWT(0).N()), was = before[i];
        if (now < firstNewSlot || now >= int(materials.size()) || done[size_t(now)] || was < 0 || was >= firstNewSlot)
            continue;
        const MeshIOMaterialTextureRef baked = materials[size_t(now)].baseColorTexture;
        materials[size_t(now)] = materials[size_t(was)];
        materials[size_t(now)].baseColorTexture = baked;
        done[size_t(now)] = true;
    }
}

template<class Scalar>
vcg::Point3<Scalar> qMatrixMapPoint(const QMatrix4x4 &matrix, const vcg::Point3<Scalar> &point)
{
    const QVector4D mapped = matrix * QVector4D(point[0], point[1], point[2], 1.0f);
    return vcg::Point3<Scalar>(Scalar(mapped.x()), Scalar(mapped.y()), Scalar(mapped.z()));
}

template<class Scalar>
vcg::Point3<Scalar> qMatrixMapDirection(const QMatrix4x4 &matrix, const vcg::Point3<Scalar> &direction)
{
    const QVector4D mapped = matrix * QVector4D(direction[0], direction[1], direction[2], 0.0f);
    return vcg::Point3<Scalar>(Scalar(mapped.x()), Scalar(mapped.y()), Scalar(mapped.z()));
}

std::unique_ptr<VCGMesh> makeWorldMesh(const Document::MeshEntry &entry, bool recomputeNormals = false)
{
    auto mesh = std::make_unique<VCGMesh>();
    if (vcg::tri::HasPerWedgeTexCoord(entry.mesh))
        mesh->face.EnableWedgeTexCoord();
    vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(*mesh, entry.mesh);
    const QMatrix4x4 transform = entry.transform;
    for (VCGVertex &vertex : mesh->vert) {
        vertex.P() = qMatrixMapPoint(transform, vertex.cP());
        if (!recomputeNormals)
            vertex.N() = qMatrixMapDirection(transform, vertex.cN());
    }
    if (mesh->FN() > 0 && recomputeNormals)
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(*mesh);
    vcg::tri::UpdateBounding<VCGMesh>::Box(*mesh);
    return mesh;
}

void extractVertexForWedgeTexcoord(
    const VCGMesh &srcMesh,
    const VCGFace &face,
    int whichWedge,
    const VCGMesh &dstMesh,
    VCGVertex &vertex)
{
    (void) srcMesh;
    (void) dstMesh;
    vertex.ImportData(*face.cV(whichWedge));
    vertex.T() = face.cWT(whichWedge);
}

bool compareVertexTexcoord(const VCGMesh &mesh, const VCGVertex &a, const VCGVertex &b)
{
    (void) mesh;
    return a.cT() == b.cT();
}

int longestEdgeIndex(const VCGFace &face)
{
    const VCGMesh::CoordType &p0 = face.cP(0);
    const VCGMesh::CoordType &p1 = face.cP(1);
    const VCGMesh::CoordType &p2 = face.cP(2);
    const double d01 = vcg::SquaredDistance(p0, p1);
    const double d12 = vcg::SquaredDistance(p1, p2);
    const double d20 = vcg::SquaredDistance(p2, p0);
    if (d01 > d12)
        return d01 > d20 ? 0 : 2;
    return d12 > d20 ? 1 : 2;
}

using TexTriangle2 = vcg::Triangle2<VCGFace::TexCoordType::ScalarType>;

void buildTrianglesCache(
    std::vector<TexTriangle2> &triangles,
    int maxLevels,
    float border,
    float quadSize,
    int index = -1)
{
    TexTriangle2 &t0 = triangles[size_t(2 * index + 2)];
    TexTriangle2 &t1 = triangles[size_t(2 * index + 3)];
    if (index == -1) {
        t0.P(1).X() = quadSize - (0.5f + float(M_SQRT1_2)) * border;
        t0.P(0).X() = 0.5f * border;
        t0.P(1).Y() = 1.0f - t0.P(0).X();
        t0.P(0).Y() = 1.0f - t0.P(1).X();
        t0.P(2).X() = t0.P(0).X();
        t0.P(2).Y() = t0.P(1).Y();

        t1.P(1).X() = (0.5f + float(M_SQRT1_2)) * border;
        t1.P(0).X() = quadSize - 0.5f * border;
        t1.P(1).Y() = 1.0f - t1.P(0).X();
        t1.P(0).Y() = 1.0f - t1.P(1).X();
        t1.P(2).X() = t1.P(0).X();
        t1.P(2).Y() = t1.P(1).Y();
    } else {
        TexTriangle2 &t = triangles[size_t(index)];
        TexTriangle2::CoordType midPoint = (t.P(0) + t.P(1)) / 2;
        TexTriangle2::CoordType vec10 = (t.P(0) - t.P(1)).Normalize() * (border / 2.0f);
        t0.P(1) = t.P(0);
        t1.P(0) = t.P(1);
        t0.P(2) = midPoint + vec10;
        t1.P(2) = midPoint - vec10;
        t0.P(0) = t.P(2) + ((t.P(0) - t.P(2)).Normalize() * border / float(M_SQRT2));
        t1.P(1) = t.P(2) + ((t.P(1) - t.P(2)).Normalize() * border / float(M_SQRT2));
    }
    if (--maxLevels <= 0)
        return;
    buildTrianglesCache(triangles, maxLevels, border, quadSize, 2 * index + 2);
    buildTrianglesCache(triangles, maxLevels, border, quadSize, 2 * index + 3);
}

template<class T>
T logBase2(T num)
{
    return T(std::log(num) / std::log(T(2)));
}

enum class TransferAttributeMode
{
    VertexColor,
    VertexNormal,
    VertexQuality,
    TextureColor,
    SignedDistance
};

std::optional<TransferAttributeMode> transferModeFromId(const QString &id)
{
    if (id == QStringLiteral("vertex_color"))
        return TransferAttributeMode::VertexColor;
    if (id == QStringLiteral("vertex_normal"))
        return TransferAttributeMode::VertexNormal;
    if (id == QStringLiteral("vertex_quality"))
        return TransferAttributeMode::VertexQuality;
    if (id == QStringLiteral("texture_color"))
        return TransferAttributeMode::TextureColor;
    if (id == QStringLiteral("signed_distance"))
        return TransferAttributeMode::SignedDistance;
    return std::nullopt;
}

vcg::Point3f decodeNormalMapPixel(QRgb px)
{
    vcg::Point3f n(
        (float(qRed(px)) / 255.0f) * 2.0f - 1.0f,
        (float(qGreen(px)) / 255.0f) * 2.0f - 1.0f,
        (float(qBlue(px)) / 255.0f) * 2.0f - 1.0f);
    const float len = n.Norm();
    if (!(len > 1e-12f))
        return vcg::Point3f(0.0f, 0.0f, 1.0f);
    return n / len;
}

QRgb encodeNormalMapPixel(const vcg::Point3f &n)
{
    vcg::Point3f nn = n;
    const float len = nn.Norm();
    if (!(len > 1e-12f))
        nn = vcg::Point3f(0.0f, 0.0f, 1.0f);
    else
        nn /= len;

    const int r = std::clamp(int(std::lround((nn.X() * 0.5f + 0.5f) * 255.0f)), 0, 255);
    const int g = std::clamp(int(std::lround((nn.Y() * 0.5f + 0.5f) * 255.0f)), 0, 255);
    const int b = std::clamp(int(std::lround((nn.Z() * 0.5f + 0.5f) * 255.0f)), 0, 255);
    return qRgba(r, g, b, 255);
}

vcg::Point3f fallbackTangentForNormal(const vcg::Point3f &normal)
{
    vcg::Point3f axis = (std::abs(normal.Z()) < 0.999f)
        ? vcg::Point3f(0.0f, 0.0f, 1.0f)
        : vcg::Point3f(0.0f, 1.0f, 0.0f);
    vcg::Point3f tangent = axis ^ normal;
    if (tangent.Norm() <= 1e-12f)
        tangent = vcg::Point3f(1.0f, 0.0f, 0.0f);
    else
        tangent.Normalize();
    return tangent;
}

class ObjectToTangentNormalSampler
{
public:
    ObjectToTangentNormalSampler(
        const QImage &sourceImage,
        QImage &targetImage,
        bool invertX,
        bool invertY,
        bool invertZ)
        : m_sourceImage(sourceImage)
        , m_targetImage(targetImage)
        , m_invertX(invertX)
        , m_invertY(invertY)
        , m_invertZ(invertZ)
    {
    }

    void InitCallback(vcg::CallBackPos *cb, int faceNo, int start = 0, int offset = 100)
    {
        m_cb = cb;
        m_faceNo = std::max(faceNo, 1);
        m_start = start;
        m_offset = offset;
        m_faceCnt = 0;
        m_currFace = nullptr;
    }

    void AddTextureSample(const VCGFace &f, const VCGMesh::CoordType &bary, const vcg::Point2i &tp, float edgeDist = 0.0f)
    {
        (void) edgeDist;
        const int tx = tp.X();
        const int ty = m_targetImage.height() - 1 - tp.Y();
        if (!validPixelCoord(m_targetImage, tx, ty))
            return;

        const float u = bary[0] * f.cWT(0).U() + bary[1] * f.cWT(1).U() + bary[2] * f.cWT(2).U();
        const float v = bary[0] * f.cWT(0).V() + bary[1] * f.cWT(1).V() + bary[2] * f.cWT(2).V();

        const int sx = ((int)std::floor(u * m_sourceImage.width())) % m_sourceImage.width();
        const int sy = ((int)std::floor((1.0f - v) * m_sourceImage.height())) % m_sourceImage.height();
        const int wrappedSx = (sx + m_sourceImage.width()) % m_sourceImage.width();
        const int wrappedSy = (sy + m_sourceImage.height()) % m_sourceImage.height();
        const vcg::Point3f objectNormal = decodeNormalMapPixel(m_sourceImage.pixel(wrappedSx, wrappedSy));

        vcg::Point3f shadingNormal =
            f.cV(0)->cN() * bary[0]
            + f.cV(1)->cN() * bary[1]
            + f.cV(2)->cN() * bary[2];
        if (!(shadingNormal.Norm() > 1e-12f))
            shadingNormal = vcg::NormalizedTriangleNormal(f);
        shadingNormal.Normalize();

        // The face's tangent frame, from the shared code (vcg::tri::TextureResampling): tangent
        // along increasing u, bitangent along increasing v, so green is +Y up the texture, as
        // glTF and USD's UsdPreviewSurface define a normal map and as the renderer reads one.
        // Invert Y gives the other (DirectX) convention.
        const vcg::Point2f uv[3] = { f.cWT(0).P(), f.cWT(1).P(), f.cWT(2).P() };
        vcg::Point3f tangent, bitangent;
        if (!vcg::tri::TextureResampling<VCGMesh>::TangentFrame(f, uv, shadingNormal, tangent, bitangent)) {
            tangent = fallbackTangentForNormal(shadingNormal);
            bitangent = shadingNormal ^ tangent;
            if (bitangent.Norm() > 1e-12f)
                bitangent.Normalize();
        }

        vcg::Point3f tangentNormal(
            objectNormal * tangent,
            objectNormal * bitangent,
            objectNormal * shadingNormal);
        if (!(tangentNormal.Norm() > 1e-12f))
            tangentNormal = vcg::Point3f(0.0f, 0.0f, 1.0f);
        else
            tangentNormal.Normalize();

        if (m_invertX)
            tangentNormal.X() = -tangentNormal.X();
        if (m_invertY)
            tangentNormal.Y() = -tangentNormal.Y();
        if (m_invertZ)
            tangentNormal.Z() = -tangentNormal.Z();

        m_targetImage.setPixel(tx, ty, encodeNormalMapPixel(tangentNormal));

        if (m_cb) {
            if (&f != m_currFace) {
                m_currFace = &f;
                ++m_faceCnt;
            }
            m_cb(m_start + m_faceCnt * m_offset / m_faceNo, "Converting normal map...");
        }
    }

private:
    const QImage &m_sourceImage;
    QImage &m_targetImage;
    vcg::CallBackPos *m_cb = nullptr;
    const VCGFace *m_currFace = nullptr;
    int m_faceNo = 1;
    int m_faceCnt = 0;
    int m_start = 0;
    int m_offset = 100;
    bool m_invertX = false;
    bool m_invertY = false;
    bool m_invertZ = false;
};

} // namespace

QString TextureFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.texture");
}

QString TextureFilterPlugin::name() const
{
    return QObject::tr("Texture Filters");
}

MeshFilterRunResult TextureFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    auto &entry = doc.mesh(meshIndex);
    auto &mesh = entry.mesh;

    if (filterId == QString::fromLatin1(kFilterVoronoiAtlas)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh must have faces."));

        const int regionNum = params.getInt(QStringLiteral("regionNum"));
        const bool overlap = params.getBool(QStringLiteral("overlapFlag"));
        if (regionNum <= 0)
            return fail(QObject::tr("Approx. Region Num must be positive."));

        doc.beginFilterProgress(QObject::tr("Parametrize by Voronoi Atlas (vcglib)"));

        VCGMesh baseMesh;
        vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(baseMesh, mesh);
        baseMesh.face.EnableFFAdjacency();
        baseMesh.vert.EnableVFAdjacency();
        baseMesh.face.EnableVFAdjacency();
        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(baseMesh);
        const int nonManifoldVertices = vcg::tri::Clean<VCGMesh>::CountNonManifoldVertexFF(baseMesh, false);
        const int nonManifoldEdges = vcg::tri::Clean<VCGMesh>::CountNonManifoldEdgeFF(baseMesh, false);
        if (nonManifoldVertices > 0 || nonManifoldEdges > 0) {
            const QString message =
                QObject::tr("Mesh is not manifold (%1 non-manifold vertices, %2 non-manifold edges).")
                    .arg(nonManifoldVertices)
                    .arg(nonManifoldEdges);
            doc.finishFilterProgress(false, message);
            return fail(message);
        }

        VCGMesh paraMesh;
        paraMesh.face.EnableWedgeTexCoord();
        vcg::tri::VoronoiAtlas<VCGMesh>::VoronoiAtlasParam pp;
        pp.sampleNum = regionNum;
        pp.overlap = overlap;
        const RandomSeed seed = params.getRandomSeed();
        pp.randomSeed = seed.value;
        // The per-region coloring is a debugging aid: it is written onto the working mesh
        // and then appended into the atlas, so it would replace whatever per-vertex color
        // the layer arrived with.
        pp.colorizeRegions = false;
        pp.cb = doc.progressCallback() ? doc.progressCallback() : vcg::DummyCallBackPos;

        vcg::tri::VoronoiAtlas<VCGMesh>::Build(baseMesh, paraMesh, pp);
        // Build selects each region's faces in order to extract them, and Append carries
        // the flags across, so the atlas arrives with everything selected.
        vcg::tri::UpdateSelection<VCGMesh>::Clear(paraMesh);
        if (!overlap)
            vcg::tri::Clean<VCGMesh>::RemoveDuplicateVertex(paraMesh);
        vcg::tri::Clean<VCGMesh>::RemoveUnreferencedVertex(paraMesh);
        vcg::tri::Allocator<VCGMesh>::CompactEveryVector(paraMesh);
        vcg::tri::UpdateBounding<VCGMesh>::Box(paraMesh);
        if (paraMesh.FN() > 0)
            vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(paraMesh);

        if (paraMesh.FN() <= 0) {
            // Every Voronoi region failed to unwrap. On a coarse mesh a region can cover
            // the whole closed surface, which is not homeomorphic to a disk and so cannot
            // be flattened; subdividing first gives the partition something to work with.
            const QString message = QObject::tr(
                "No region could be unwrapped, so the atlas is empty. This usually means the "
                "mesh is too coarse for the requested number of regions: subdivide it, or ask "
                "for fewer regions.");
            doc.finishFilterProgress(false, message);
            return fail(message);
        }

        // Vertex color is declared only when the source layer actually had some; the
        // atlas now inherits it rather than inventing it.
        const int ioMask = Mask::IOM_WEDGTEXCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL
            | (entry.ioMask & Mask::IOM_VERTCOLOR);
        const int newIndex = doc.addMesh(paraMesh, {}, ioMask);
        if (newIndex >= 0)
            doc.mesh(newIndex).transform = doc.mesh(meshIndex).transform;  // the same surface, in the same frame
        doc.finishFilterProgress(true, QObject::tr("Generated Voronoi atlas mesh."));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.newMeshIndices = { newIndex };
        result.infoMessages = {
            QObject::tr("Generated Voronoi atlas with %1 regions after %2 iterations.")
                .arg(pp.vas.regionNum)
                .arg(pp.vas.iterNum),
            seed.message()
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterLocalFlattening)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh must have faces."));
        const int pi = params.getMesh(QStringLiteral("polyline"));
        if (pi < 0 || pi >= doc.meshCount() || pi == meshIndex)
            return fail(QObject::tr("Choose a polyline layer other than the surface."));
        const auto &polyEntry = doc.mesh(pi);
        if (polyEntry.mesh.EN() == 0)
            return fail(QObject::tr("Layer '%1' has no edges.").arg(polyEntry.name));

        // Work on copies, both in the surface's own frame: the two layers stay as they are.
        VCGMesh poly;
        vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(poly, polyEntry.mesh);
        bool invertible = true;
        const QMatrix4x4 toSurface = entry.transform.inverted(&invertible) * polyEntry.transform;
        if (!invertible)
            return fail(QObject::tr("The surface's matrix cannot be inverted."));
        for (VCGVertex &v : poly.vert) {
            const QVector3D q = toSurface.map(QVector3D(v.P()[0], v.P()[1], v.P()[2]));
            v.P() = vcg::Point3f(q.x(), q.y(), q.z());
        }
        // a curve drawn as separate pieces, or closed by repeating its first point, shares
        // nothing until coincident vertices are merged
        vcg::tri::Clean<VCGMesh>::RemoveDuplicateVertex(poly);
        VCGMesh work;
        vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(work, mesh);
        work.face.EnableFFAdjacency();
        work.vert.EnableVFAdjacency();
        work.face.EnableVFAdjacency();
        work.face.EnableMark();
        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(work);
        vcg::tri::UpdateTopology<VCGMesh>::VertexFace(work);
        vcg::tri::UpdateNormal<VCGMesh>::PerFaceNormalized(work);

        VCGMesh patch;
        patch.vert.EnableTexCoord();
        patch.face.EnableWedgeTexCoord();
        patch.face.EnableCurvatureDir();
        patch.face.EnableFFAdjacency();
        patch.face.EnableMark();
        vcg::tri::LocalFlattening<VCGMesh>::Param par;
        par.halfWidth = float(params.getDouble(QStringLiteral("halfWidth")));
        par.stiffness = float(params.getDouble(QStringLiteral("stiffness")));
        par.gridStep = float(params.getDouble(QStringLiteral("gridStep")));
        par.smoothSigma = float(params.getDouble(QStringLiteral("smoothSigma")));
        par.cb = doc.progressCallback();
        doc.beginFilterProgress(QObject::tr("Parametrize Surface along Polyline (Local Flattening)"));
        vcg::tri::LocalFlattening<VCGMesh>::Stats st;
        try {
            st = vcg::tri::LocalFlattening<VCGMesh>::Flatten(work, poly, patch, par);
        } catch (const std::exception &e) {
            const QString message = QString::fromUtf8(e.what()).remove(QStringLiteral("LocalFlattening: "));
            doc.finishFilterProgress(false, message);
            return fail(message);
        }
        // Into the unit square, as texture tools read UVs: the long side of the rectangle becomes 1,
        // both axes scaled alike, so lengths stay proportional; uv_scale converts them back.
        const float uvScale = std::max(2 * par.halfWidth, st.length);
        for (VCGVertex &v : patch.vert)
            v.T().P() = vcg::Point2f((v.T().U() + par.halfWidth) / uvScale, v.T().V() / uvScale);
        vcg::tri::UpdateTexture<VCGMesh>::WedgeTexFromVertexTex(patch);
        patch.face.DisableCurvatureDir();  // the cross field is scaffolding, not a result
        patch.face.DisableMark();
        patch.face.DisableFFAdjacency();
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(patch);

        const int ioMask = Mask::IOM_VERTTEXCOORD | Mask::IOM_WEDGTEXCOORD | Mask::IOM_VERTNORMAL
            | Mask::IOM_FACENORMAL | (entry.ioMask & (Mask::IOM_VERTCOLOR | Mask::IOM_VERTQUALITY))
            | (par.gridStep > 0 ? Mask::IOM_BITPOLYGONAL : 0);  // the grid's quads, as faux diagonals
        const int newIndex = doc.addMesh(patch, {}, ioMask);
        if (newIndex >= 0) {
            doc.mesh(newIndex).transform = entry.transform;  // a piece of the same surface, in its frame
            MeshScalars::carryNames(doc.mesh(newIndex), { &entry });
        }
        doc.finishFilterProgress(true, QObject::tr("Flattened the patch."));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.newMeshIndices = { newIndex };
        result.infoMessages = {
            QObject::tr("Flattened a %1 by %2 patch along '%3' (%4 faces).")
                .arg(2 * par.halfWidth).arg(st.length).arg(polyEntry.name).arg(patch.FN()),
            QObject::tr("UVs fill the unit square along the longer side: one UV unit is %1 on the surface.").arg(uvScale),
            QObject::tr("Length distortion: ratios of surface to UV edge lengths %1 to %2, "
                        "average deviation %3%.")
                .arg(st.minRatio, 0, 'f', 4).arg(st.maxRatio, 0, 'f', 4).arg(100 * st.avgError, 0, 'f', 2)
        };
        // A face folded in UV marks a fold of the surface itself (a triangle turned back onto its
        // neighbour, as scans have) or a region too curved for its width: say so, and where to look.
        const int folded = vcg::tri::Distortion<VCGMesh, true>::FoldedNum(patch);
        if (folded > 0)
            result.infoMessages << QObject::tr(
                "Warning: %1 faces are folded in UV. A face folded onto its neighbour in the surface "
                "cannot be flattened (Select Ill-Shaped Faces finds them); in a strongly curved region a "
                "smaller half-width helps.").arg(folded);
        result.outputValues["folded_faces"] = folded;
        result.outputValues["uv_scale"] = uvScale;
        result.outputValues["width"] = 2 * par.halfWidth;
        result.outputValues["length"] = st.length;
        result.outputValues["min_length_ratio"] = st.minRatio;
        result.outputValues["max_length_ratio"] = st.maxRatio;
        result.outputValues["average_length_error"] = st.avgError;
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterExportUvFlatPatternSvg)) {
        const QString path = params.getFileSave(QStringLiteral("output_file")).trimmed();
        if (path.isEmpty())
            return fail(QObject::tr("No SVG output file selected."));
        UvLayoutSvg::Options options;
        options.trueSize = params.getEnum(QStringLiteral("size")) == QStringLiteral("true_size");
        const QString unitId = params.getEnum(QStringLiteral("mesh_unit"));
        LengthUnit unit = unitId == QStringLiteral("document") ? doc.unit() : LengthUnits::fromScriptId(unitId);
        QStringList notes;
        if (options.trueSize && unit == LengthUnit::Unknown) {
            unit = LengthUnit::Millimeter;
            notes << QObject::tr("The document unit is not set: the coordinates were taken as millimetres.");
        }
        options.mmPerUnit = LengthUnits::metersPer(unit) * 1000.0;
        options.ratio = params.getDouble(QStringLiteral("scale_ratio"));
        options.pageMm = QSizeF(params.getDouble(QStringLiteral("page_width")), params.getDouble(QStringLiteral("page_height")));
        options.marginMm = params.getDouble(QStringLiteral("margin"));
        options.spacingMm = params.getDouble(QStringLiteral("spacing"));
        options.tabMm = params.getDouble(QStringLiteral("tab_depth"));
        options.labelMm = params.getDouble(QStringLiteral("label_size"));
        options.minFoldDeg = params.getDouble(QStringLiteral("min_fold_angle"));

        UvLayerUtils::UvLayer layer;
        QString error = UvLayerUtils::buildUvLayer(entry, 0, 0, layer, false, true);
        UvLayoutSvg::Report report;
        if (error.isEmpty())
            error = UvLayoutSvg::write(layer.mesh, path, options, report);
        if (!error.isEmpty())
            return fail(error);

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = false;
        result.infoMessages = notes;
        result.infoMessages << QObject::tr("Exported %1 piece(s) with %2 seam pair(s) on %3 page(s): %4.")
            .arg(report.pieces).arg(report.seamPairs).arg(report.files.size()).arg(report.files.join(QStringLiteral(", ")));
        if (report.missingTabs > 0)
            result.infoMessages << QObject::tr("%1 seam pair(s) have no glue tab: none fitted on either side.").arg(report.missingTabs);
        if (report.skippedFaces > 0)
            result.infoMessages << QObject::tr("%1 face(s) without UV area or 3D size were not drawn.").arg(report.skippedFaces);
        if (options.trueSize && report.maxStretch > 0.01)
            result.infoMessages << QObject::tr("The layout is not isometric: edges depart up to %1% from their piece's scale, "
                                               "so the pieces will not fold back exactly into the mesh.")
                                       .arg(report.maxStretch * 100, 0, 'f', 1);
        result.outputValues["files"] = report.files;
        result.outputValues["pages"] = qlonglong(report.files.size());
        result.outputValues["pieces"] = qlonglong(report.pieces);
        result.outputValues["seam_pairs"] = qlonglong(report.seamPairs);
        result.outputValues["missing_tabs"] = qlonglong(report.missingTabs);
        result.outputValues["max_stretch"] = report.maxStretch;
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterWedgeToVertex)) {
        if (mesh.VN() <= 0 || mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh must have vertices and faces."));
        if ((entry.ioMask & Mask::IOM_WEDGTEXCOORD) == 0)
            return fail(QObject::tr("Current mesh does not have per-wedge texture coordinates."));

        const int originalVertexCount = mesh.VN();
        const bool ok = vcg::tri::AttributeSeam::SplitVertex(
            mesh,
            extractVertexForWedgeTexcoord,
            compareVertexTexcoord);
        if (!ok)
            return fail(QObject::tr("Failed converting per-wedge UVs to per-vertex UVs."));

        vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
        entry.ioMask |= Mask::IOM_VERTTEXCOORD;

        const bool vertexCountChanged = (mesh.VN() != originalVertexCount);
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Converted per-wedge UVs to per-vertex UVs on '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            vertexCountChanged
                ? QObject::tr("Converted UVs and split vertices where wedge coordinates disagreed.")
                : QObject::tr("Converted UVs without splitting vertices.")
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterVertexToWedge)) {
        if (mesh.VN() <= 0 || mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh must have vertices and faces."));
        if ((entry.ioMask & Mask::IOM_VERTTEXCOORD) == 0)
            return fail(QObject::tr("Current mesh does not have per-vertex texture coordinates."));

        vcg::tri::UpdateTexture<VCGMesh>::WedgeTexFromVertexTex(mesh);
        entry.ioMask |= Mask::IOM_WEDGTEXCOORD;
        // Per-wedge UVs live in the mesh; writing them is a geometry change (undo
        // interns geometry by geometryRevision), so bump geometry, not material.
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Converted per-vertex UVs to per-wedge UVs on '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Converted per-vertex UVs to per-wedge UVs.")
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterPlanarMapping)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh must have faces."));

        const QString projectionId = params.getEnum(QStringLiteral("projectionPlane"));
        int projectionPlane = -1;
        if (projectionId == QStringLiteral("xy"))
            projectionPlane = 0;
        else if (projectionId == QStringLiteral("xz"))
            projectionPlane = 1;
        else if (projectionId == QStringLiteral("yz"))
            projectionPlane = 2;
        if (projectionPlane < 0)
            return fail(QObject::tr("Unsupported projection plane '%1'.").arg(projectionId));

        const bool preserveAspect = params.getBool(QStringLiteral("aspectRatio"));
        const float sideGutter = float(params.getDouble(QStringLiteral("sideGutter")));
        if (sideGutter < 0.0f || sideGutter > 0.5f)
            return fail(QObject::tr("Side Gutter must be in the range [0.0, 0.5]."));

        const VCGMesh::CoordType planeVectors[3][2] = {
            { VCGMesh::CoordType(1, 0, 0), VCGMesh::CoordType(0, 1, 0) },
            { VCGMesh::CoordType(0, 0, 1), VCGMesh::CoordType(1, 0, 0) },
            { VCGMesh::CoordType(0, 1, 0), VCGMesh::CoordType(0, 0, 1) }
        };

        std::unique_ptr<VCGMesh> worldMesh = makeWorldMesh(entry, false);
        vcg::tri::UpdateTexture<VCGMesh>::WedgeTexFromPlane(
            *worldMesh,
            planeVectors[projectionPlane][0],
            planeVectors[projectionPlane][1],
            preserveAspect,
            sideGutter);

        for (size_t i = 0; i < mesh.face.size() && i < worldMesh->face.size(); ++i) {
            for (int k = 0; k < 3; ++k)
                mesh.face[i].WT(k) = worldMesh->face[i].WT(k);
        }

        entry.ioMask |= Mask::IOM_WEDGTEXCOORD;
        // Writing per-wedge UVs into the mesh is a geometry change (see above).
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Computed planar UV parametrization for '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Generated flat-plane UVs on the %1 projection plane.")
                .arg(projectionId.toUpper())
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterTriangleMapping)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh must have faces."));

        int sideDim = params.getInt(QStringLiteral("sidedim"));
        const int textDim = params.getInt(QStringLiteral("textdim"));
        const int pixelBorder = params.getInt(QStringLiteral("border"));
        const QString methodId = params.getEnum(QStringLiteral("method"));
        const bool advanced = (methodId == QStringLiteral("space_optimizing"));
        const bool isometric = (methodId == QStringLiteral("isometric"));
        if (!advanced && !isometric && methodId != QStringLiteral("basic"))
            return fail(QObject::tr("Unsupported parametrization method '%1'.").arg(methodId));

        if (textDim <= 0)
            return fail(QObject::tr("Texture Dimension has an incorrect value."));
        if (pixelBorder < 0)
            return fail(QObject::tr("Inter-Triangle border has an incorrect value."));
        if (sideDim < 0)
            return fail(QObject::tr("Quads per line has an incorrect value."));

        vcg::CallBackPos *cb = doc.progressCallback();
        // The layer's textures follow the new coordinates, into images of Texture Dimension.
        const TextureResampling::ParametrizationChange textures =
            TextureResampling::beginParametrizationChange(entry, params.getBool(QStringLiteral("resampleTextures"), true));

        if (isometric) {
            // Each face is its own chart, laid flat with its true edge lengths; the packer then
            // rotates the charts and scales all of them by one factor, so no face is distorted.
            if (pixelBorder >= textDim)
                return fail(QObject::tr("Inter-Triangle border is too much."));
            using Packer = vcg::Triangle2Packer<float>;
            std::vector<Packer::Triangle2x> tris;
            std::vector<VCGFace *> faces;
            tris.reserve(size_t(mesh.FN()));
            faces.reserve(size_t(mesh.FN()));
            for (VCGFace &f : mesh.face) {
                if (f.IsD())
                    continue;
                const vcg::Point3f e1 = f.cP(1) - f.cP(0), e2 = f.cP(2) - f.cP(0);
                const float len = e1.Norm();
                const float x = len > 0 ? (e1 * e2) / len : 0.0f;
                const float y = len > 0 ? (e1 ^ e2).Norm() / len : 0.0f;
                tris.push_back({ vcg::Point2f(0, 0), vcg::Point2f(len, 0), vcg::Point2f(x, y) });
                faces.push_back(&f);
            }
            std::vector<vcg::Similarity2f> transforms;
            if (Packer::Pack(tris, float(textDim), float(pixelBorder), transforms, cb) <= 0)
                return fail(QObject::tr("Every face is degenerate to a point: there is nothing to lay out."));
            for (size_t i = 0; i < faces.size(); ++i)
                for (int k = 0; k < 3; ++k) {
                    const vcg::Point2f uv = transforms[i] * tris[i][size_t(k)] / float(textDim);
                    faces[i]->WT(k) = VCGFace::TexCoordType(uv.X(), uv.Y());
                    faces[i]->WT(k).N() = 0;
                }
        } else if (advanced) {
            const float border = float(pixelBorder) / float(textDim);
            double maxArea = -1.0;
            double minArea = DBL_MAX;
            std::vector<double> areas(mesh.face.size(), -1.0);
            int faceCount = 0;
            for (size_t i = 0; i < mesh.face.size(); ++i) {
                double area = vcg::DoubleArea(mesh.face[i]);
                if (area == 0.0)
                    area = DBL_MIN;
                maxArea = std::max(maxArea, area);
                minArea = std::min(minArea, area);
                areas[i] = area;
                ++faceCount;
            }
            if (faceCount == 0)
                return fail(QObject::tr("Current mesh must have at least one face."));

            const int bucketSize = int(std::ceil(logBase2(maxArea) - logBase2(minArea) + DBL_EPSILON));
            std::vector<std::vector<size_t>> buckets{size_t(bucketSize)};
            for (size_t i = 0; i < areas.size(); ++i) {
                if (areas[i] < 0.0)
                    continue;
                const int slot = int(std::ceil(logBase2(maxArea) - logBase2(areas[i]) + DBL_EPSILON)) - 1;
                if (slot < 0 || slot >= bucketSize)
                    continue;
                buckets[size_t(slot)].push_back(i);
            }

            int dim = 0;
            int halfeningLevels = 0;
            double qn = 0.0;
            double divisor = 2.0;
            int rest = faceCount;
            int oneFactor = 1;
            int sqrt2Factor = 1;
            bool enough = false;
            while (halfeningLevels < bucketSize) {
                int tmp = int(std::ceil(std::sqrt(qn + rest / divisor)));
                bool newEnough = true;
                if (sideDim != 0) {
                    newEnough = sideDim >= tmp;
                    tmp = sideDim;
                }
                if (newEnough
                    && 1.0 / tmp < (sqrt2Factor / double(M_SQRT2) + oneFactor) * border
                        + (oneFactor != sqrt2Factor
                               ? oneFactor * double(M_SQRT2) * 2.0 / textDim
                               : oneFactor * 2.0 / textDim)) {
                    break;
                }

                enough = newEnough;
                rest -= int(buckets[size_t(halfeningLevels)].size());
                qn += buckets[size_t(halfeningLevels)].size() / divisor;
                divisor *= 2.0;
                if (halfeningLevels % 2)
                    oneFactor *= 2;
                else
                    sqrt2Factor *= 2;
                dim = tmp;
                ++halfeningLevels;
            }

            if (!enough && halfeningLevels == bucketSize) {
                return fail(
                    QObject::tr("Quads per line aren't enough to obtain a correct parametrization. Try setting at least %1.")
                        .arg(int(std::ceil(std::sqrt(qn)))));
            }
            if (halfeningLevels == 0 || !enough)
                return fail(QObject::tr("Inter-Triangle border is too much."));

            std::vector<TexTriangle2> cache(size_t((1 << (halfeningLevels + 1)) - 2));
            buildTrianglesCache(cache, halfeningLevels, border, 1.0f / dim);

            TexTriangle2::CoordType origin;
            TexTriangle2::CoordType tmp;
            int bucketIndex = 0;
            int faceCounter = 0;
            auto it = buckets[0].begin();
            int currentLevel = 1;
            for (int i = 0; i < dim && faceCounter < faceCount; ++i) {
                origin.Y() = -float(i) / dim;
                for (int j = 0; j < dim && faceCounter < faceCount; ++j) {
                    origin.X() = float(j) / dim;
                    for (int pos = (1 << currentLevel) - 2;
                         pos < (1 << (currentLevel + 1)) - 2 && faceCounter < faceCount;
                         ++pos, ++faceCounter) {
                        while (it == buckets[size_t(bucketIndex)].end()) {
                            if (++bucketIndex < halfeningLevels) {
                                ++currentLevel;
                                pos = 2 * pos + 2;
                            }
                            it = buckets[size_t(bucketIndex)].begin();
                        }
                        const size_t faceIndex = *it;
                        int longestEdge = longestEdgeIndex(mesh.face[faceIndex]);
                        TexTriangle2 &triangle = cache[size_t(pos)];
                        tmp = triangle.P(0) + origin;
                        mesh.face[faceIndex].WT(longestEdge) = VCGFace::TexCoordType(tmp.X(), tmp.Y());
                        mesh.face[faceIndex].WT(longestEdge).N() = 0;
                        longestEdge = (longestEdge + 1) % 3;
                        tmp = triangle.P(1) + origin;
                        mesh.face[faceIndex].WT(longestEdge) = VCGFace::TexCoordType(tmp.X(), tmp.Y());
                        mesh.face[faceIndex].WT(longestEdge).N() = 0;
                        longestEdge = (longestEdge + 1) % 3;
                        tmp = triangle.P(2) + origin;
                        mesh.face[faceIndex].WT(longestEdge) = VCGFace::TexCoordType(tmp.X(), tmp.Y());
                        mesh.face[faceIndex].WT(longestEdge).N() = 0;
                        ++it;
                        if (cb && !(*cb)(faceCounter * 100 / faceCount, "Generating parametrization..."))
                            return fail(QObject::tr("Operation canceled."));
                    }
                }
            }
        } else {
            const int faceNo = int(mesh.face.size());
            int undeletedFaces = 0;
            for (const VCGFace &face : mesh.face) {
                
                    ++undeletedFaces;
            }
            const int optimalDim = int(std::ceil(std::sqrt(undeletedFaces / 2.0)));
            if (sideDim == 0)
                sideDim = optimalDim;
            else if (optimalDim > sideDim) {
                return fail(
                    QObject::tr("Quads per line aren't enough to obtain a correct parametrization. Try setting at least %1.")
                        .arg(optimalDim));
            }

            const float border = float(pixelBorder) / float(textDim);
            if (border * (1.0f + float(M_SQRT2)) + 2.0f / textDim > 1.0f / sideDim)
                return fail(QObject::tr("Inter-Triangle border is too much."));

            const float borderSq2 = border / float(M_SQRT2);
            const float halfBorder = border / 2.0f;
            bool odd = true;
            VCGFace::TexCoordType bottomLeft, topRight;
            int faceCounter = 0;
            bottomLeft.V() = 1.0f;
            for (int i = 0; i < sideDim && faceCounter < faceNo; ++i) {
                topRight.V() = bottomLeft.V();
                topRight.U() = 0.0f;
                bottomLeft.V() = 1.0f - 1.0f / sideDim * (i + 1);
                for (int j = 0; j < 2 * sideDim && faceCounter < faceNo; ++faceCounter) {
                    int longestEdge = longestEdgeIndex(mesh.face[size_t(faceCounter)]);
                    if (odd) {
                        bottomLeft.U() = topRight.U();
                        topRight.U() = 1.0f / sideDim * (j / 2 + 1);
                        VCGFace::TexCoordType bl(bottomLeft.U() + halfBorder, bottomLeft.V() + halfBorder + borderSq2);
                        VCGFace::TexCoordType tr(topRight.U() - (halfBorder + borderSq2), topRight.V() - halfBorder);
                        bl.N() = 0;
                        tr.N() = 0;
                        mesh.face[size_t(faceCounter)].WT(longestEdge) = bl;
                        mesh.face[size_t(faceCounter)].WT((++longestEdge) % 3) = tr;
                        mesh.face[size_t(faceCounter)].WT((++longestEdge) % 3) = VCGFace::TexCoordType(bl.U(), tr.V());
                        mesh.face[size_t(faceCounter)].WT(longestEdge % 3).N() = 0;
                    } else {
                        VCGFace::TexCoordType bl(bottomLeft.U() + (halfBorder + borderSq2), bottomLeft.V() + halfBorder);
                        VCGFace::TexCoordType tr(topRight.U() - halfBorder, topRight.V() - (halfBorder + borderSq2));
                        bl.N() = 0;
                        tr.N() = 0;
                        mesh.face[size_t(faceCounter)].WT(longestEdge) = tr;
                        mesh.face[size_t(faceCounter)].WT((++longestEdge) % 3) = bl;
                        mesh.face[size_t(faceCounter)].WT((++longestEdge) % 3) = VCGFace::TexCoordType(tr.U(), bl.V());
                        mesh.face[size_t(faceCounter)].WT(longestEdge % 3).N() = 0;
                    }
                    if (cb && !(*cb)(faceCounter * 100 / faceNo, "Generating parametrization..."))
                        return fail(QObject::tr("Operation canceled."));
                    odd = !odd;
                    ++j;
                }
            }
        }

        QStringList textureInfo;
        QString textureError;
        if (!TextureResampling::finishParametrizationChange(entry, textures,
                [&](int) { return QSize(textDim, textDim); }, textureInfo, textureError))
            return fail(textureError);
        entry.ioMask |= Mask::IOM_WEDGTEXCOORD;
        // Writing per-wedge UVs into the mesh is a geometry change (see above).
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Computed trivial per-triangle UV parametrization for '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            isometric ? QObject::tr("Generated isometric triangle-by-triangle UVs.")
            : advanced
                ? QObject::tr("Generated space-optimizing triangle-by-triangle UVs.")
                : QObject::tr("Generated basic triangle-by-triangle UVs.")
        };
        result.infoMessages << textureInfo;
        return result;
    }

    const bool setDummyTexture = filterId == QString::fromLatin1(kFilterSetDummyTexture);
    if (setDummyTexture || filterId == QString::fromLatin1(kFilterSetTextureFromFile)) {
        // Vertices, faces and texture coordinates (per wedge or per vertex) are checked
        // by the descriptor's inputRequirements before the filter runs.
        QString displayName;
        std::vector<MeshIOTextureAsset> newAssets;
        if (setDummyTexture) {
            const int imageSize = params.getInt(QStringLiteral("dummy_img_size"));
            const int checkSize = params.getInt(QStringLiteral("dummy_check_size"));
            const QString dummyType = params.getEnum(QStringLiteral("dummy_type"));
            if (imageSize <= 0)
                return fail(QObject::tr("Dummy size has an incorrect value."));
            if (checkSize <= 0)
                return fail(QObject::tr("Check size has an incorrect value."));
            const QImage dummyTexture = Tex::makeDummyTexture(imageSize, checkSize, dummyType);
            displayName = QStringLiteral("Dummy %1").arg(Tex::dummyTextureName(dummyType));
            newAssets.push_back(Tex::makeTextureAssetFromImage(dummyTexture, displayName));
        } else {
            const QString chosenPath = params.getFileOpen(QStringLiteral("textureFile")).trimmed();
            if (chosenPath.isEmpty())
                return fail(QObject::tr("Texture file not specified."));

            const QString normalizedPath = Tex::normalizeExistingPath(chosenPath);
            const QFileInfo info(normalizedPath);
            if (!info.exists() || !info.isFile())
                return fail(QObject::tr("Texture file '%1' does not exist.").arg(chosenPath));
            displayName = info.fileName();
            newAssets.push_back(Tex::makeTextureAssetFromPath(normalizedPath));
        }

        // One texture chosen (numbered from 1, as Rename Texture numbers them): only its image
        // is replaced, and the other textures and the materials stay. Set Dummy Texture has no
        // such parameter, so it always replaces them all.
        const int chosen = params.getTextureRef(QStringLiteral("texture"), 0);
        if (chosen > 0) {
            if (chosen > int(entry.textureAssets.size()))
                return fail(QObject::tr("'%1' has no texture %2.").arg(entry.name).arg(chosen));
            entry.textureAssets[size_t(chosen - 1)] = newAssets.front();
            Tex::rebuildLegacyTextureAssociation(entry);
        } else {
            Tex::resetTextureAssociations(entry, newAssets);
        }

        doc.markMeshMaterialChanged(
            meshIndex,
            QObject::tr("Associated texture '%1' with '%2'.")
                .arg(displayName, entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Set '%1' as the mesh base texture.").arg(displayName)
        };
        // Suggest the UI switch this mesh to textured shading so the new texture
        // is immediately visible.
        result.visualizationHints.push_back(
            { meshIndex, MeshFilterVisualizationAttribute::Texture });
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterRenameTexture)) {
        const int chosen = params.getTextureRef(QStringLiteral("texture"), 0) - 1;
        if (chosen < 0 || chosen >= int(entry.textureAssets.size()))
            return fail(QObject::tr("'%1' has no texture %2.").arg(entry.name).arg(chosen + 1));
        QString newName = params.getString(QStringLiteral("textureName")).trimmed();
        if (newName.isEmpty())
            return fail(QObject::tr("Give the texture a name."));
        if (QFileInfo(newName).suffix().isEmpty())
            newName += QStringLiteral(".png");
        MeshIOTextureAsset &asset = entry.textureAssets[size_t(chosen)];
        const QString oldName = Document::meshTextureDisplayName(entry, chosen);
        // The name is the file name a save writes, and the file the texture has holds it under
        // the old one: so the texture must read as changed, and be written again. A fresh copy
        // of its image is one no save has recorded; its file is left as it is.
        QImage image = asset.image;
        QString readError;
        if (image.isNull() && !Tex::readImageFile(asset.sourcePath, image, readError))
            return fail(readError);
        asset.image = image.copy();
        asset.name = newName;
        Tex::rebuildLegacyTextureAssociation(entry);
        doc.markMeshMaterialChanged(meshIndex,
            QObject::tr("Renamed texture '%1' of '%2' to '%3'.").arg(oldName, entry.name, newName));
        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = { QObject::tr("Renamed texture '%1' to '%2'; saving the mesh writes it under that name.")
                                    .arg(oldName, newName) };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterRemoveTextures)) {
        const int textures = Document::meshImageCount(entry);
        const bool removeTexCoords = params.getBool(QStringLiteral("removeTexCoords"));

        // One texture: 0 is all of them, k the k-th as the texture list shows it.
        const int chosen = params.getTextureRef(QStringLiteral("texture"), 0);
        if (chosen > 0) {
            if (removeTexCoords)
                return fail(QObject::tr("Remove texture coordinates goes with removing all the "
                                        "textures: the others still use them."));
            const QString name = Document::meshTextureDisplayName(entry, chosen - 1);
            const int untextured = Tex::removeTextureAsset(entry, chosen - 1);
            if (untextured < 0)
                return fail(QObject::tr("'%1' has no texture image %2.").arg(entry.name).arg(chosen));
            QStringList info{ QObject::tr("Removed texture %1 (%2) from '%3'.")
                                  .arg(chosen).arg(name, entry.name) };
            if (untextured > 0)
                info << QObject::tr("%n face(s) used it and are now untextured.", nullptr, untextured);
            doc.markMeshMaterialChanged(meshIndex, info.front());
            doc.markMeshGeometryChanged(meshIndex, info.front());
            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = true;
            result.infoMessages = info;
            return result;
        }

        const bool hasTexCoords = mesh.face.IsWedgeTexCoordEnabled() || mesh.vert.IsTexCoordEnabled();
        if (textures == 0 && !(removeTexCoords && hasTexCoords))
            return fail(removeTexCoords
                            ? QObject::tr("'%1' has no textures or texture coordinates to remove.").arg(entry.name)
                            : QObject::tr("'%1' has no textures to remove.").arg(entry.name));

        // The images and the materials that refer to them, all of them: a material slot counts
        // as a texture association, and its factors only scale its textures. Files on disk stay.
        Tex::resetTextureAssociations(entry, {});
        QStringList info;
        if (textures > 0)
            info << QObject::tr("Removed %n texture(s) from '%1'.", nullptr, textures).arg(entry.name);
        if (removeTexCoords && hasTexCoords) {
            mesh.face.DisableWedgeTexCoord();
            mesh.vert.DisableTexCoord();
            entry.ioMask &= ~(Mask::IOM_WEDGTEXCOORD | Mask::IOM_VERTTEXCOORD);
            info << QObject::tr("Removed the texture coordinates of '%1'.").arg(entry.name);
        }
        // Material for the textures the views hold; geometry as well, because the mesh's own
        // texture list, and the texture coordinates, live in the VCG mesh, which undo keys on
        // the geometry revision.
        doc.markMeshMaterialChanged(meshIndex, info.join(QLatin1Char(' ')));
        doc.markMeshGeometryChanged(meshIndex, info.join(QLatin1Char(' ')));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = info;
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterColorToTexture)) {
        if ((entry.ioMask & Mask::IOM_VERTCOLOR) == 0)
            return fail(QObject::tr("Current mesh does not have per-vertex color."));

        const int textW = params.getInt(QStringLiteral("textureSize"));
        const int textH = textW;
        const bool overwrite = params.getBool(QStringLiteral("overwrite"));
        const bool pullPush = params.getBool(QStringLiteral("pullpush"));
        const QString requestedName = params.getString(QStringLiteral("textureName")).trimmed();

        if (textW <= 0)
            return fail(QObject::tr("Texture Size has an incorrect value."));
        if (overwrite && !Document::hasMeshTextureAssociation(entry))
            return fail(QObject::tr("Mesh has no associated texture to overwrite."));

        // New textures go one to each texture the faces use; overwriting keeps the indices of the old.
        const std::vector<int> slotsBefore = faceTextureIndices(mesh);
        const int usedSlots = Tex::ensureTextureSlotIndices(mesh);
        const int slotCount = std::max(1, overwrite ? usedSlots : Tex::compactTextureSlotIndices(mesh));
        const int previousTextureCount = Document::meshMaterialSlotCount(entry);
        const QStringList outputNames = overwrite
            ? overwriteTextureNames(entry, slotCount)
            : Tex::outputTextureNames(entry, requestedName, QStringLiteral("color"), slotCount);
        if (outputNames.size() != slotCount) {
            return fail(QObject::tr("Existing texture association does not match the used texture slots."));
        }

        std::vector<QImage> targetImages;
        targetImages.reserve(size_t(slotCount));
        for (int texIndex = 0; texIndex < slotCount; ++texIndex) {
            QImage img(QSize(textW, textH), QImage::Format_ARGB32);
            img.fill(qRgba(0, 0, 0, 0));
            targetImages.push_back(std::move(img));
        }

        VCGMeshFFAdjScope _ffAdj(mesh);
        vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(mesh);

        RasterSampler sampler(targetImages);
        sampler.InitCallback(doc.progressCallback(), mesh.FN(), 0, 80);
        vcg::tri::SurfaceSampling<VCGMesh, RasterSampler>::Texture(mesh, sampler, textW, textH, true);

        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(mesh);

        for (int texIndex = 0; texIndex < slotCount; ++texIndex)
            Tex::finishBakedTexture(targetImages[size_t(texIndex)], pullPush);

        std::vector<MeshIOTextureAsset> outputAssets =
            Tex::makeTextureAssetsFromImages(outputNames, targetImages);
        if (overwrite)
            keepOverwrittenTexturePaths(entry, outputAssets);

        const bool appendNewTextures = !overwrite && previousTextureCount > 0;
        if (appendNewTextures) {
            Tex::offsetTextureSlotIndices(entry.mesh, previousTextureCount);
            Tex::appendTextureAssociations(entry, outputAssets);
            inheritMaterials(entry, previousTextureCount, slotsBefore);
            doc.markMeshMaterialChanged(meshIndex);
            doc.markMeshGeometryChanged(
                meshIndex,
                QObject::tr("Baked vertex color to %1 new texture image(s) and appended them to '%2'.")
                    .arg(slotCount)
                    .arg(entry.name));
        } else if (overwrite) {
            Tex::replaceBaseColorTextures(entry, outputAssets);
            doc.markMeshMaterialChanged(
                meshIndex,
                QObject::tr("Baked vertex color into the %1 texture image(s) of '%2'.").arg(slotCount).arg(entry.name));
        } else {
            Tex::resetTextureAssociations(entry, outputAssets);
            doc.markMeshMaterialChanged(
                meshIndex,
                QObject::tr("Baked vertex color to %1 texture image(s) for '%2'.")
                    .arg(slotCount)
                    .arg(entry.name));
        }

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            appendNewTextures
                ? QObject::tr("Made %1 texture image(s) and appended them to the existing texture list; "
                              "saving the mesh writes them.").arg(slotCount)
                : QObject::tr("Made %1 texture image(s); saving the mesh writes them.").arg(slotCount)
        };
        result.visualizationHints.push_back({ meshIndex, MeshFilterVisualizationAttribute::Texture });
        return result;
    }

    // The closest-point transfers write the current layer and read the source layer
    // (filter_organization.md, "A filter that reads two layers changes the current one").
    if (filterId == QString::fromLatin1(kFilterTextureToVertexColor)) {
        const int sourceMeshIndex = params.getMesh(QStringLiteral("sourceMesh"), -1);
        const int targetMeshIndex = doc.currentMeshIndex();
        if (sourceMeshIndex < 0 || sourceMeshIndex >= doc.meshCount())
            return fail(QObject::tr("Choose the source mesh."));
        const Document::MeshEntry &sourceEntry = doc.mesh(sourceMeshIndex);
        Document::MeshEntry &targetEntry = doc.mesh(targetMeshIndex);

        const int sourceTextureCount = Document::meshMaterialSlotCount(sourceEntry);
        std::vector<QImage> sourceImages;
        sourceImages.reserve(size_t(std::max(0, sourceTextureCount)));
        for (int textureIndex = 0; textureIndex < sourceTextureCount; ++textureIndex) {
            QImage image;
            QString imageError;
            if (!Tex::loadAssociatedTextureImage(sourceEntry, textureIndex, image, imageError))
                return fail(imageError);
            sourceImages.push_back(std::move(image));
        }

        const int requestedTextureSlot = params.getTextureRef(QStringLiteral("sourceTexture"), 0);
        if (requestedTextureSlot < 0)
            return fail(QObject::tr("Source Texture must be automatic or a positive selection."));
        if (requestedTextureSlot > int(sourceImages.size())) {
            return fail(
                QObject::tr("Source Texture %1 is out of range. The source mesh has %2 associated texture(s).")
                    .arg(requestedTextureSlot)
                    .arg(sourceImages.size()));
        }

        std::unique_ptr<VCGMesh> sourceWorldMesh = makeWorldMesh(sourceEntry, true);
        std::unique_ptr<VCGMesh> targetWorldMesh = makeWorldMesh(targetEntry, false);
        if (targetWorldMesh->VN() <= 0)
            return fail(QObject::tr("Target mesh must have vertices."));

        if (requestedTextureSlot > 0) {
            const short forcedSlot = short(requestedTextureSlot - 1);
            for (VCGFace &face : sourceWorldMesh->face) {
                for (int k = 0; k < 3; ++k)
                    face.WT(k).N() = forcedSlot;
            }
        }

        VCGMeshMarkScope _markSource(*sourceWorldMesh);
        VertexSampler sampler(*sourceWorldMesh, sourceImages, float(params.getDouble(QStringLiteral("upperBound"))));
        sampler.alongNormal = params.getEnum(QStringLiteral("correspondence")) == QStringLiteral("along_normal");
        if (sampler.alongNormal)
            vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(*targetWorldMesh);
        sampler.InitCallback(doc.progressCallback(), targetWorldMesh->VN(), 0, 100);
        vcg::tri::SurfaceSampling<VCGMesh, VertexSampler>::VertexUniform(
            *targetWorldMesh,
            sampler,
            targetWorldMesh->VN());

        const int count = std::min(targetWorldMesh->VN(), targetEntry.mesh.VN());
        for (int i = 0; i < count; ++i) {
            const VCGVertex &src = targetWorldMesh->vert[i];
            VCGVertex &dst = targetEntry.mesh.vert[i];
            dst.C() = src.C();
        }

        targetEntry.ioMask |= Mask::IOM_VERTCOLOR;
        doc.markMeshColorChanged(
            targetMeshIndex,
            QObject::tr("Transferred texture colors from '%1' to vertex colors of '%2'.")
                .arg(sourceEntry.name, targetEntry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        if (requestedTextureSlot > 0) {
            result.infoMessages = {
                QObject::tr("Transferred texture slot %1 from '%2' to '%3'.")
                    .arg(requestedTextureSlot)
                    .arg(sourceEntry.name, targetEntry.name)
            };
        } else {
            result.infoMessages = {
                QObject::tr("Transferred texture colors from '%1' to '%2'.")
                    .arg(sourceEntry.name, targetEntry.name)
            };
        }
        return result;
    }

    // One sampler for both: a texel's point on the current mesh, the closest point of the
    // source, and what is interpolated there -- a vertex attribute, or the source's texture.
    if (filterId == QString::fromLatin1(kFilterTransferToTexture)
        || filterId == QString::fromLatin1(kFilterTextureToTexture)) {
        const int sourceMeshIndex = params.getMesh(QStringLiteral("sourceMesh"), -1);
        const int targetMeshIndex = doc.currentMeshIndex();
        if (sourceMeshIndex < 0 || sourceMeshIndex >= doc.meshCount())
            return fail(QObject::tr("Choose the source mesh."));
        const QString attributeModeId = filterId == QString::fromLatin1(kFilterTextureToTexture)
            ? QStringLiteral("texture_color")
            : params.getEnum(QStringLiteral("AttributeEnum"));
        const std::optional<TransferAttributeMode> mode = transferModeFromId(attributeModeId);
        if (!mode)
            return fail(QObject::tr("Unsupported source attribute mode '%1'.").arg(attributeModeId));

        const int textW = params.getInt(QStringLiteral("textureSize"));
        const int textH = textW;
        const bool overwrite = params.getBool(QStringLiteral("overwrite"));
        const bool pullPush = params.getBool(QStringLiteral("pullpush"));
        const QString requestedName = params.getString(QStringLiteral("textureName")).trimmed();
        if (textW <= 0)
            return fail(QObject::tr("Texture Size has an incorrect value."));

        const Document::MeshEntry &sourceEntry = doc.mesh(sourceMeshIndex);
        Document::MeshEntry &targetEntry = doc.mesh(targetMeshIndex);
        if (overwrite && !Document::hasMeshTextureAssociation(targetEntry))
            return fail(QObject::tr("Target mesh has no associated texture to overwrite."));

        // Same faces: the current layer has the source's faces with other texture coordinates (a
        // copy re-parametrized). Each texel takes, exactly, what its face had in the source's
        // coordinates, through the shared resampler, every map of every material
        // (docs/design/data_model.md#parametrization-and-resampling); the source's materials replace the
        // current layer's.
        if (filterId == QString::fromLatin1(kFilterTextureToTexture)
            && params.getEnum(QStringLiteral("correspondence")) == QStringLiteral("same_faces")) {
            if (sourceEntry.mesh.face.size() != targetEntry.mesh.face.size()
                || !vcg::tri::HasPerWedgeTexCoord(sourceEntry.mesh) || !vcg::tri::HasPerWedgeTexCoord(targetEntry.mesh))
                return fail(QObject::tr("Same faces needs two layers with the same faces and texture coordinates, one "
                                        "copied from the other: '%1' has %2 faces, '%3' %4.")
                                .arg(sourceEntry.name).arg(sourceEntry.mesh.face.size())
                                .arg(targetEntry.name).arg(targetEntry.mesh.face.size()));
            if (Document::meshImageCount(sourceEntry) == 0)
                return fail(QObject::tr("'%1' has no texture to transfer.").arg(sourceEntry.name));
            TextureResampling::Report report;
            QString error;
            if (!TextureResampling::resampleMaterials(targetEntry, TextureResampling::captureParametrization(sourceEntry.mesh),
                    [textW](int) { return QSize(textW, textW); }, report, error, &sourceEntry))
                return fail(error);
            doc.markMeshMaterialChanged(targetMeshIndex,
                QObject::tr("Transferred the materials of '%1' to '%2', face by face.").arg(sourceEntry.name, targetEntry.name));
            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = true;
            result.infoMessages << QObject::tr("Texels copied exactly: %1; sampled: %2.")
                                       .arg(report.exactTexels).arg(report.sampledTexels)
                                << report.notes;
            return result;
        }

        bool samplingFromTexture = false;
        switch (*mode) {
        case TransferAttributeMode::VertexColor:
            if ((sourceEntry.ioMask & Mask::IOM_VERTCOLOR) == 0)
                return fail(QObject::tr("Source mesh doesn't have per-vertex color."));
            break;
        case TransferAttributeMode::VertexNormal:
            break;
        case TransferAttributeMode::VertexQuality:
            if ((sourceEntry.ioMask & Mask::IOM_VERTQUALITY) == 0)
                return fail(QObject::tr("Source mesh doesn't have per-vertex quality."));
            break;
        case TransferAttributeMode::SignedDistance:
            if (sourceEntry.mesh.FN() <= 0)
                return fail(QObject::tr("Source mesh needs faces to measure a distance to."));
            break;
        case TransferAttributeMode::TextureColor:
            samplingFromTexture = true;
            if (sourceEntry.mesh.FN() <= 0)
                return fail(QObject::tr("Source mesh needs to have faces."));
            if ((sourceEntry.ioMask & Mask::IOM_WEDGTEXCOORD) == 0)
                return fail(QObject::tr("Source mesh does not have per-wedge texture coordinates."));
            break;
        }

        const int sourceTextureCount = samplingFromTexture ? Document::meshMaterialSlotCount(sourceEntry) : 0;
        if (samplingFromTexture && sourceTextureCount <= 0)
            return fail(QObject::tr("Source mesh does not have any associated texture."));

        std::vector<QImage> sourceImages;
        if (samplingFromTexture) {
            sourceImages.reserve(size_t(std::max(0, sourceTextureCount)));
            for (int textureIndex = 0; textureIndex < sourceTextureCount; ++textureIndex) {
                QImage image;
                QString imageError;
                if (!Tex::loadAssociatedTextureImage(sourceEntry, textureIndex, image, imageError))
                    return fail(imageError);
                sourceImages.push_back(std::move(image));
            }
        }

        // New textures go one to each texture the faces use; overwriting keeps the indices of the old.
        const std::vector<int> slotsBefore = faceTextureIndices(targetEntry.mesh);
        const int usedTargetSlots = Tex::ensureTextureSlotIndices(targetEntry.mesh);
        const int targetSlotCount = std::max(1, overwrite ? usedTargetSlots : Tex::compactTextureSlotIndices(targetEntry.mesh));
        const int previousTextureCount = Document::meshMaterialSlotCount(targetEntry);
        const QStringList outputNames = overwrite
            ? overwriteTextureNames(targetEntry, targetSlotCount)
            : Tex::outputTextureNames(targetEntry, requestedName, QStringLiteral("transfer"), targetSlotCount);
        if (outputNames.size() != targetSlotCount)
            return fail(QObject::tr("Existing target texture association does not match the used texture slots."));

        std::vector<QImage> targetImages;
        targetImages.reserve(size_t(targetSlotCount));
        for (int texIndex = 0; texIndex < targetSlotCount; ++texIndex) {
            QImage img(QSize(textW, textH), QImage::Format_ARGB32);
            img.fill(qRgba(0, 0, 0, 0));
            targetImages.push_back(std::move(img));
        }

        std::unique_ptr<VCGMesh> sourceWorldMesh = makeWorldMesh(sourceEntry, true);
        std::unique_ptr<VCGMesh> targetWorldMesh = makeWorldMesh(targetEntry, false);
        Tex::ensureTextureSlotIndices(*targetWorldMesh);

        if (samplingFromTexture) {
            const int requestedTextureSlot = params.getTextureRef(QStringLiteral("sourceTexture"), 0);
            if (requestedTextureSlot < 0)
                return fail(QObject::tr("Source Texture must be zero or positive."));
            if (requestedTextureSlot > int(sourceImages.size())) {
                return fail(
                    QObject::tr("Source Texture %1 is out of range. The source mesh has %2 associated texture(s).")
                        .arg(requestedTextureSlot)
                        .arg(sourceImages.size()));
            }
            if (requestedTextureSlot > 0) {
                const short forcedSlot = short(requestedTextureSlot - 1);
                for (VCGFace &face : sourceWorldMesh->face) {
                    for (int k = 0; k < 3; ++k)
                        face.WT(k).N() = forcedSlot;
                }
            }
        }

        VCGMeshFFAdjScope _ffAdjTarget(*targetWorldMesh);
        vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(*targetWorldMesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(*targetWorldMesh);
        vcg::tri::UpdateNormal<VCGMesh>::PerFaceNormalized(*sourceWorldMesh);

        VCGMeshMarkScope _markSource(*sourceWorldMesh);
        const bool signedDistance = *mode == TransferAttributeMode::SignedDistance;
        const bool alongNormal = params.getEnum(QStringLiteral("correspondence")) == QStringLiteral("along_normal");
        std::vector<std::vector<float>> distances;
        if (signedDistance || alongNormal)
            vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(*targetWorldMesh);
        if (signedDistance) {
            distances.assign(size_t(targetSlotCount),
                             std::vector<float>(size_t(textW) * size_t(textH), std::numeric_limits<float>::quiet_NaN()));
        }
        if (!samplingFromTexture) {
            int vertexMode = 0;
            if (*mode == TransferAttributeMode::VertexNormal)
                vertexMode = 1;
            else if (*mode == TransferAttributeMode::VertexQuality)
                vertexMode = 2;

            TransferColorSampler sampler(*sourceWorldMesh, targetImages, float(params.getDouble(QStringLiteral("upperBound"))), vertexMode);
            if (signedDistance)
                sampler.SetDistanceTarget(&distances);
            sampler.SetAlongNormal(alongNormal);
            sampler.InitCallback(doc.progressCallback(), targetWorldMesh->FN(), 0, 80);
            vcg::tri::SurfaceSampling<VCGMesh, TransferColorSampler>::Texture(
                *targetWorldMesh,
                sampler,
                textW,
                textH,
                false);
        } else {
            TransferColorSampler sampler(*sourceWorldMesh, targetImages, &sourceImages, float(params.getDouble(QStringLiteral("upperBound"))));
            sampler.SetAlongNormal(alongNormal);
            sampler.InitCallback(doc.progressCallback(), targetWorldMesh->FN(), 0, 80);
            vcg::tri::SurfaceSampling<VCGMesh, TransferColorSampler>::Texture(
                *targetWorldMesh,
                sampler,
                textW,
                textH,
                false);
        }

        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(*targetWorldMesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(*targetWorldMesh);

        // Distances go into 16-bit grayscale: 0 where nothing was found, 1 to 65535 across their
        // range, which the output values give so they can be read back. No filling: a texel with
        // no distance is not one of zero.
        float distMin = std::numeric_limits<float>::max(), distMax = std::numeric_limits<float>::lowest();
        if (signedDistance) {
            for (const std::vector<float> &buffer : distances)
                for (float d : buffer)
                    if (!std::isnan(d)) { distMin = std::min(distMin, d); distMax = std::max(distMax, d); }
            if (distMin > distMax)
                return fail(QObject::tr("No texel found the source mesh within the search distance."));
            const double range = double(distMax) - double(distMin);
            for (int texIndex = 0; texIndex < targetSlotCount; ++texIndex) {
                QImage img(QSize(textW, textH), QImage::Format_Grayscale16);
                for (int y = 0; y < textH; ++y) {
                    quint16 *row = reinterpret_cast<quint16 *>(img.scanLine(y));
                    for (int x = 0; x < textW; ++x) {
                        const float d = distances[size_t(texIndex)][size_t(y) * size_t(textW) + size_t(x)];
                        row[x] = std::isnan(d) ? 0
                            : quint16(1 + std::lround(range > 0 ? (double(d) - distMin) / range * 65534.0 : 32767.0));
                    }
                }
                targetImages[size_t(texIndex)] = std::move(img);
            }
        }
        for (int texIndex = 0; texIndex < targetSlotCount && !signedDistance; ++texIndex)
            Tex::finishBakedTexture(targetImages[size_t(texIndex)], pullPush);

        std::vector<MeshIOTextureAsset> outputAssets =
            Tex::makeTextureAssetsFromImages(outputNames, targetImages);
        if (overwrite)
            keepOverwrittenTexturePaths(targetEntry, outputAssets);

        QString attributeLabel = attributeModeId;
        attributeLabel.replace(QLatin1Char('_'), QLatin1Char(' '));
        const bool appendNewTextures = !overwrite && previousTextureCount > 0;
        if (appendNewTextures) {
            Tex::offsetTextureSlotIndices(targetEntry.mesh, previousTextureCount);
            Tex::appendTextureAssociations(targetEntry, outputAssets);
            inheritMaterials(targetEntry, previousTextureCount, slotsBefore);
            doc.markMeshMaterialChanged(targetMeshIndex);
            doc.markMeshGeometryChanged(
                targetMeshIndex,
                QObject::tr("Transferred %1 into %2 new texture image(s) and appended them to '%3'.")
                    .arg(attributeLabel)
                    .arg(targetSlotCount)
                    .arg(targetEntry.name));
        } else if (overwrite) {
            Tex::replaceBaseColorTextures(targetEntry, outputAssets);
            doc.markMeshMaterialChanged(
                targetMeshIndex,
                QObject::tr("Transferred %1 into the %2 texture image(s) of '%3'.")
                    .arg(attributeLabel)
                    .arg(targetSlotCount)
                    .arg(targetEntry.name));
        } else {
            Tex::resetTextureAssociations(targetEntry, outputAssets);
            doc.markMeshMaterialChanged(
                targetMeshIndex,
                QObject::tr("Transferred %1 into %2 texture image(s) for '%3'.")
                    .arg(attributeLabel)
                    .arg(targetSlotCount)
                    .arg(targetEntry.name));
        }

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            appendNewTextures
                ? QObject::tr("Made %1 texture image(s) on '%2' and appended them to the existing texture list; "
                              "saving the mesh writes them.")
                      .arg(targetSlotCount)
                      .arg(targetEntry.name)
                : QObject::tr("Made %1 texture image(s) on '%2'; saving the mesh writes them.")
                      .arg(targetSlotCount)
                      .arg(targetEntry.name)
        };
        if (signedDistance) {
            result.infoMessages << QObject::tr("Signed distances from %1 to %2: texel value v > 0 is %1 + (v - 1) * %3.")
                                       .arg(distMin).arg(distMax).arg((double(distMax) - distMin) / 65534.0);
            result.outputValues["distance_min"] = distMin;
            result.outputValues["distance_max"] = distMax;
        }
        result.visualizationHints.push_back({ targetMeshIndex, MeshFilterVisualizationAttribute::Texture });
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterObjectToTangentNormal)) {
        const int availableTextureCount = Document::meshImageCount(entry);
        if (availableTextureCount <= 0)
            return fail(QObject::tr("Current mesh must already have at least one associated texture slot."));

        const int chosenSlotValue = params.getTextureRef(QStringLiteral("targetTexture"), -1);
        if (chosenSlotValue <= 0)
            return fail(QObject::tr("Choose the target texture slot to convert."));
        const int selectedSlot = chosenSlotValue - 1;
        if (selectedSlot >= availableTextureCount)
            return fail(QObject::tr("Selected texture slot is out of range."));

        const int sourceSlotValue = params.getTextureRef(QStringLiteral("sourceNormalMap"), -1);
        if (sourceSlotValue <= 0)
            return fail(QObject::tr("Choose the source object-space normal map texture."));
        const int sourceSlot = sourceSlotValue - 1;
        if (sourceSlot >= availableTextureCount)
            return fail(QObject::tr("Selected source normal map texture is out of range."));

        const TextureOutputRefValue outputTarget =
            params.getTextureOutputRef(QStringLiteral("targetNormalMap"));
        if (outputTarget.overwriteExisting
            && (outputTarget.textureSlot < 0 || outputTarget.textureSlot >= availableTextureCount))
            return fail(QObject::tr("Selected output texture slot is out of range."));
        const bool bindToPbr = params.getBool(QStringLiteral("bindAsPbrNormal"));
        const bool invertX = params.getBool(QStringLiteral("invertX"), false);
        const bool invertY = params.getBool(QStringLiteral("invertY"), false);
        const bool invertZ = params.getBool(QStringLiteral("invertZ"), false);
        const double normalScale = params.getDouble(QStringLiteral("normalScale"), 1.0);

        QImage sourceImage;
        QString sourceImageError;
        if (!Tex::loadAssociatedTextureImage(entry, sourceSlot, sourceImage, sourceImageError))
            return fail(sourceImageError);

        VCGMesh workMesh;
        if (vcg::tri::HasPerWedgeTexCoord(mesh))
            workMesh.face.EnableWedgeTexCoord();
        vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(workMesh, mesh);
        int keptFaceCount = 0;
        for (VCGFace &face : workMesh.face) {
            if (face.IsD())
                continue;
            if (face.cWT(0).N() != selectedSlot) {
                face.SetD();
                continue;
            }
            for (int k = 0; k < 3; ++k)
                face.WT(k).N() = 0;
            ++keptFaceCount;
        }
        if (keptFaceCount == 0)
            return fail(QObject::tr("No faces use the selected texture slot."));

        vcg::tri::Allocator<VCGMesh>::CompactEveryVector(workMesh);
        if ((entry.ioMask & Mask::IOM_VERTNORMAL) == 0)
            vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(workMesh);

        QImage targetImage(sourceImage.size(), QImage::Format_ARGB32);
        targetImage.fill(qRgba(128, 128, 255, 255));

        workMesh.face.EnableFFAdjacency();
        vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(workMesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(workMesh);
        ObjectToTangentNormalSampler sampler(sourceImage, targetImage, invertX, invertY, invertZ);
        sampler.InitCallback(doc.progressCallback(), std::max(1, keptFaceCount), 0, 90);
        vcg::tri::SurfaceSampling<VCGMesh, ObjectToTangentNormalSampler>::Texture(
            workMesh,
            sampler,
            targetImage.width(),
            targetImage.height(),
            false);

        const int associatedIndex = Tex::storeOutputTexture(entry, outputTarget, targetImage, QStringLiteral("tangent_normal"));
        if (associatedIndex < 0)
            return fail(QObject::tr("Selected output texture slot has no image to overwrite."));

        if (bindToPbr) {
            Tex::ensureMaterialSlotCount(entry, selectedSlot + 1);
            MeshIOMaterialSlot &slot = entry.materialSet.entries[size_t(selectedSlot)];
            if (associatedIndex >= 0 && associatedIndex < int(entry.textureAssets.size())) {
                const MeshIOTextureAsset &asset = entry.textureAssets[size_t(associatedIndex)];
                slot.normalTexture.fileName = asset.name.trimmed();
                slot.normalTexture.filePath = asset.sourcePath.trimmed();
                slot.normalTexture.assetIndex = associatedIndex;
            }
            slot.normalScale = float(std::max(0.0, normalScale));

            doc.markMeshMaterialChanged(
                meshIndex,
                QObject::tr("Converted object-space normal map to tangent space for '%1'.").arg(entry.name));

            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = true;
            result.infoMessages = {
                QObject::tr("Saved tangent-space normal map for slot %1 and bound it as the PBR normal texture (associated texture index %2).")
                    .arg(selectedSlot + 1)
                    .arg(associatedIndex + 1)
            };
            return result;
        }

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = false;
        result.infoMessages = {
            QObject::tr("Saved tangent-space normal map for slot %1.").arg(selectedSlot + 1)
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterPackTextures)) {
        const Document::MeshEntry &sourceEntry = doc.mesh(meshIndex);
        const VCGMesh &sourceMesh = sourceEntry.mesh;
        if (sourceMesh.VN() <= 0 || sourceMesh.FN() <= 0)
            return fail(QObject::tr("Pack Texture Images requires a non-empty triangular mesh."));
        if (!vcg::tri::HasPerWedgeTexCoord(sourceMesh))
            return fail(QObject::tr("Pack Texture Images requires per-wedge texture coordinates."));

        // A face with no texture (vcglib's index -1, as on the cap Trim Surface by Plane
        // closes a cut with) uses no image and is carried over as it is.
        std::vector<int> usedGroups;
        int untexturedFaces = 0;
        for (const VCGFace &face : sourceMesh.face) {
            if (face.IsD())
                continue;
            const int group = face.cWT(0).N();
            if (group < 0) {
                ++untexturedFaces;
                continue;
            }
            for (int corner = 1; corner < 3; ++corner) {
                if (face.cWT(corner).N() != group)
                    return fail(QObject::tr("A face references more than one texture."));
            }
            usedGroups.push_back(group);
        }
        std::sort(usedGroups.begin(), usedGroups.end());
        usedGroups.erase(std::unique(usedGroups.begin(), usedGroups.end()), usedGroups.end());
        if (usedGroups.empty())
            return fail(QObject::tr("Pack Texture Images requires used texture images."));
        if (usedGroups.size() < 2)
            return fail(QObject::tr("Pack Texture Images requires at least two used texture images."));

        const int outputCount = params.getInt(QStringLiteral("containerNum"));
        const int gutter = params.getInt(QStringLiteral("gutter"));
        if (outputCount <= 0 || outputCount >= int(usedGroups.size())) {
            return fail(QObject::tr(
                "Target textures must be between 1 and %1 for this mesh.")
                            .arg(std::max(0, int(usedGroups.size()) - 1)));
        }

        // The layout needs the images' sizes only; their content follows by resampling, every
        // map of every material, exactly, since each image only moves by whole texels.
        std::vector<vcg::Point2i> sourceSizes;
        sourceSizes.reserve(usedGroups.size());
        for (const int group : usedGroups) {
            const QSize size = Tex::associatedTextureSize(sourceEntry, group);
            if (!size.isValid())
                return fail(QObject::tr("The size of texture '%1' is unknown: it has no image and no readable file.")
                                .arg(Document::meshTextureDisplayName(sourceEntry, group)));
            sourceSizes.emplace_back(size.width(), size.height());
        }

        doc.beginFilterProgress(QObject::tr("Pack Texture Images"));
        auto progress = [&](int pct, const char *label) {
            if (vcg::CallBackPos *cb = doc.progressCallback())
                (*cb)(pct, label);
        };
        progress(10, "Preparing texture groups...");

        VCGMesh outputMesh;
        outputMesh.face.EnableWedgeTexCoord();
        vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(outputMesh, sourceMesh);
        const std::vector<TextureResampling::OldWedges> oldParametrization =
            TextureResampling::captureParametrization(outputMesh);
        for (VCGFace &face : outputMesh.face) {
            if (face.IsD() || face.cWT(0).N() < 0)
                continue;
            const auto it = std::lower_bound(
                usedGroups.begin(), usedGroups.end(), int(face.cWT(0).N()));
            const int compactGroup = int(it - usedGroups.begin());
            for (int corner = 0; corner < 3; ++corner)
                face.WT(corner).N() = compactGroup;
        }

        progress(50, "Packing texture images...");
        QString packingError;
        const std::vector<vcg::Point2i> containers = TexturePacker::layout(
            sourceSizes, outputCount, gutter, outputMesh, &packingError);
        if (containers.empty()) {
            doc.finishFilterProgress(false, packingError);
            return fail(packingError);
        }
        std::vector<MeshIOTextureAsset> sourceAssets = sourceEntry.textureAssets;
        MeshIOMaterialSet sourceMaterials = sourceEntry.materialSet;

        outputMesh.textures.clear();
        const QMatrix4x4 outputTransform = sourceEntry.transform;
        const int outputMask =
            (sourceEntry.ioMask | Mask::IOM_WEDGTEXCOORD) & ~Mask::IOM_VERTTEXCOORD;
        const int outputIndex = doc.addMesh(outputMesh, {}, outputMask);
        if (outputIndex < 0) {
            const QString message = QObject::tr("Failed to add packed-texture mesh to the document.");
            doc.finishFilterProgress(false, message);
            return fail(message);
        }
        Document::MeshEntry &outputEntry = doc.mesh(outputIndex);
        outputEntry.transform = outputTransform;
        MeshScalars::carryNames(outputEntry, { &sourceEntry });  // the source, copied

        // The new layer reads the old images through the source's materials, and holds the packed
        // ones once resampled.
        outputEntry.textureAssets = std::move(sourceAssets);
        outputEntry.materialSet = std::move(sourceMaterials);
        progress(70, "Resampling texture images...");
        TextureResampling::Report report;
        QString resampleError;
        if (!TextureResampling::resampleMaterials(outputEntry, oldParametrization,
                [&](int j) { return j < int(containers.size()) ? QSize(containers[size_t(j)].X(), containers[size_t(j)].Y())
                                                               : QSize(); },
                report, resampleError)) {
            doc.finishFilterProgress(false, resampleError);
            return fail(resampleError);
        }
        doc.markMeshMaterialChanged(
            outputIndex,
            QObject::tr("Created packed-texture mesh '%1'.").arg(outputEntry.name));

        progress(100, "Packing complete.");
        doc.finishFilterProgress(true, QObject::tr("Pack Texture Images completed."));
        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Packed %1 source images into %2 textures with a %3 px gutter.")
                .arg(sourceSizes.size()).arg(containers.size()).arg(gutter),
            QObject::tr("Texels copied exactly: %1; sampled: %2.").arg(report.exactTexels).arg(report.sampledTexels)
        };
        result.infoMessages << report.notes;
        if (untexturedFaces > 0)
            result.infoMessages << QObject::tr("%1 face(s) had no texture and were left as they were.")
                                       .arg(untexturedFaces);
        result.newMeshIndices = { outputIndex };
        return result;
    }

    return fail(QObject::tr("Unknown texture filter '%1'.").arg(filterId));
}

void registerTextureFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<TextureFilterPlugin>());
}
