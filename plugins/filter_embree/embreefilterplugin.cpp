#include "embreefilterplugin.h"

#include "document.h"
#include "preferences.h"
#include "meshfilterpluginmanager.h"
#include "environmentmap.h"
#include <QMatrix4x4>
#include <QVector3D>
#include <wrap/embree/EmbreeAdaptor.h>
#include <wrap/io_trimesh/io_mask.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/color.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/quality.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

namespace {
constexpr QLatin1StringView kFilterObscurance("compute_obscurance");
constexpr QLatin1StringView kFilterMeshAmbientOcclusion("compute_mesh_ambient_occlusion");
constexpr QLatin1StringView kFilterPointCloudAmbientOcclusion(
    "compute_point_cloud_ambient_occlusion");
constexpr QLatin1StringView kFilterShapeDiameter("compute_shape_diameter_function");
constexpr QLatin1StringView kFilterSelectVisibleFaces("select_visible_faces");
constexpr QLatin1StringView kFilterAnalyzeNormals("orient_face_normals_by_ray_casting");

struct CurrentMeshRef
{
    int index = -1;
    Document::MeshEntry *entry = nullptr;
};

std::optional<CurrentMeshRef> currentMesh(Document &doc, QString &errorMessage)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount()) {
        errorMessage = QObject::tr("No current mesh selected.");
        return std::nullopt;
    }
    return CurrentMeshRef { meshIndex, &doc.mesh(meshIndex) };
}

MeshFilterRunResult qualityResult(
    int meshIndex,
    MeshFilterVisualizationAttribute attribute,
    const QStringList &messages)
{
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages = messages;
    result.visualizationHints.push_back({ meshIndex, attribute });
    return result;
}

// The light the ambient occlusion filters weigh their rays with. Uniform: every direction
// alike. Cone: a share of the rays also sent within a cone, so that what blocks it counts
// more -- a sky overhead, say. Environment: every direction weighed by the luminance an
// environment map sends from it, and its color kept to sum the light that reaches a point.
struct AmbientLighting
{
    std::vector<vcg::Point3f> directions;  // in the layer's own frame
    std::vector<float> weight;             // per direction
    std::vector<std::array<float, 3>> radiance; // per direction, environment only
    bool environment = false;
    QString description;
};

std::optional<AmbientLighting> ambientLighting(
    const FilterParams &params, int rays, const QMatrix4x4 &layerToWorld, QString &error)
{
    AmbientLighting lighting;
    const QString mode = params.getEnum(QStringLiteral("lighting"));
    if (mode == QStringLiteral("cone")) {
        const QVector3D dv = params.getPoint3f(QStringLiteral("cone_direction"));
        const vcg::Point3f coneDirection(float(dv.x()), float(dv.y()), float(dv.z()));
        if (coneDirection.SquaredNorm() <= 1e-20f) {
            error = QObject::tr("The cone direction must be non-zero.");
            return std::nullopt;
        }
        const float share = std::clamp(float(params.getDouble(QStringLiteral("cone_weight"))), 0.0f, 1.0f);
        const float angle = std::clamp(float(params.getDouble(QStringLiteral("cone_half_angle"))), 0.0f, 180.0f);
        const int coneRays = std::clamp(int(std::lround(rays * share)), 0, rays);
        vcg::GenNormal<float>::Fibonacci(rays - coneRays, lighting.directions);
        if (coneRays > 0) {
            std::vector<vcg::Point3f> cone;
            vcg::GenNormal<float>::UniformCone(coneRays, cone, vcg::math::ToRad(angle), coneDirection);
            lighting.directions.insert(lighting.directions.end(), cone.begin(), cone.end());
        }
        lighting.description = QObject::tr("cone lighting");
    } else {
        vcg::GenNormal<float>::Fibonacci(rays, lighting.directions);
        lighting.description = QObject::tr("uniform lighting");
    }
    lighting.weight.assign(lighting.directions.size(), 1.0f);
    if (mode != QStringLiteral("environment"))
        return lighting;

    EnvironmentRegistry &registry = EnvironmentRegistry::instance();
    const QString id = params.getEnum(QStringLiteral("environment"));
    const EnvironmentMapInfo *map = id.isEmpty() ? nullptr : registry.info(id);
    if (!map) {
        error = id.isEmpty()
            ? QObject::tr("Environment lighting needs an environment map, and none is installed.")
            : QObject::tr("The environment map '%1' is not installed.").arg(id);
        return std::nullopt;
    }
    EnvironmentImage image;
    QString loadError;
    if (!loadEnvironmentImage(map->path, image, &loadError)) {
        error = QObject::tr("The environment map '%1' %2.").arg(map->path, loadError);
        return std::nullopt;
    }
    const EnvironmentSampler sampler(image);
    // Each ray stands for an equal share of the sphere, and reads the map averaged over it, so
    // that a small bright source is not missed by every ray or caught by one.
    const float rayShare = 4.0f * 3.14159265f / float(lighting.directions.size());
    // The map is fixed to the scene: a ray in the layer's frame goes to the world, then into
    // the map's frame by the inverse of its orientation, a rotation vector (the axis, its
    // length the angle in degrees) for the view's environmentOrientation.
    const QVector3D turn = params.getPoint3f(QStringLiteral("environment_orientation"));
    QMatrix4x4 toMap;
    if (turn.length() > 0.0f)
        toMap.rotate(-turn.length(), turn.normalized());
    toMap = toMap * layerToWorld;
    double total = 0.0;
    lighting.radiance.resize(lighting.directions.size());
    for (size_t k = 0; k < lighting.directions.size(); ++k) {
        const vcg::Point3f &d = lighting.directions[k];
        const QVector3D w = toMap.mapVector(QVector3D(d.X(), d.Y(), d.Z())).normalized();
        lighting.radiance[k] = sampler.radiance({ w.x(), w.y(), w.z() }, rayShare);
        const auto &c = lighting.radiance[k];
        lighting.weight[k] = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        total += lighting.weight[k];
    }
    if (!(total > 0.0)) {
        error = QObject::tr("The environment map '%1' is black: it sends no light to weigh the rays with.").arg(id);
        return std::nullopt;
    }
    lighting.environment = true;
    lighting.description = QObject::tr("the environment map '%1'").arg(map->name);
    return lighting;
}

// What the rays of one element add up to: the weighted cosine of those that escape, the
// weighted cosine of all of them (the same with nothing in the way), and, under an
// environment, the light that escapes, in color.
struct AmbientSums
{
    std::vector<float> open;
    std::vector<float> all;
    std::vector<vcg::Point3f> light;

    explicit AmbientSums(size_t count) : open(count, 0.0f), all(count, 0.0f), light(count, vcg::Point3f(0, 0, 0)) {}

    // vcg::EmbreeAdaptor's per-ray callback, for the element at `index`
    void add(size_t index, const AmbientLighting &lighting, int k, float cosine, bool escaped)
    {
        const float w = lighting.weight[size_t(k)] * cosine;
        all[index] += w;
        if (!escaped)
            return;
        open[index] += w;
        if (lighting.environment) {
            const auto &c = lighting.radiance[size_t(k)];
            light[index] += vcg::Point3f(c[0], c[1], c[2]) * cosine;
        }
    }

    // The share of the light that reaches the element, 0 to 1
    float visibility(size_t index) const { return all[index] > 0.0f ? open[index] / all[index] : 0.0f; }
};

vcg::Color4b displayColor(const vcg::Point3f &linear)
{
    const auto byte = [](float v) { return (unsigned char)(std::lround(255.0f * linearToDisplay(v))); };
    return vcg::Color4b(byte(linear.X()), byte(linear.Y()), byte(linear.Z()), 255);
}

// Ambient occlusion is mostly wanted as a color, so both filters write it per vertex too: under
// uniform or cone lighting the visibility as a gray, 0 black and 1 white; under an environment
// the light that reaches the surface, as a white diffuse surface would show it in the view at
// exposure 0 (the diffuse radiance, tone mapped and encoded as the view does).
void bakeAmbientColor(Document::MeshEntry &entry, const AmbientLighting &lighting,
                      const std::vector<vcg::Point3f> &vertexLight)
{
    if (lighting.environment) {
        for (size_t i = 0; i < entry.mesh.vert.size(); ++i)
            if (!entry.mesh.vert[i].IsD())
                entry.mesh.vert[i].C() = displayColor(vertexLight[i]);
    } else {
        vcg::tri::UpdateColor<VCGMesh>::PerVertexQualityGray(entry.mesh, 0.0f, 1.0f);
    }
    entry.ioMask |= vcg::tri::io::Mask::IOM_VERTCOLOR;
}

bool hasValidVertexNormals(const VCGMesh &mesh)
{
    for (const VCGVertex &v : mesh.vert) {
        if (v.IsD())
            continue;
        const vcg::Point3f &n = v.cN();
        if (!std::isfinite(n.X()) || !std::isfinite(n.Y()) || !std::isfinite(n.Z())
            || n.SquaredNorm() <= 1e-20f)
            return false;
    }
    return mesh.VN() > 0;
}

vcg::Matrix44f qtToVcg(const QMatrix4x4 &m)
{
    vcg::Matrix44f result;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            result[row][column] = m(row, column);
    return result;
}
}

QString EmbreeFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.embree");
}

QString EmbreeFilterPlugin::name() const
{
    return QObject::tr("Embree Filters");
}

MeshFilterRunResult EmbreeFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    QString errorMessage;
    auto current = currentMesh(doc, errorMessage);
    if (!current)
        return { false, false, errorMessage };
    Document::MeshEntry &entry = *current->entry;

    using Mask = vcg::tri::io::Mask;
    const int rays = std::clamp(params.getInt(QStringLiteral("rays")), 1, 8192);
    vcg::CallBackPos *cb = doc.progressCallback();
    auto interruptedResult = [&]() -> MeshFilterRunResult {
        return { false, false, QObject::tr("Filter interrupted by user.") };
    };

    const bool meshAmbient = filterId == QString::fromLatin1(kFilterMeshAmbientOcclusion);
    const bool pointAmbient = filterId == QString::fromLatin1(kFilterPointCloudAmbientOcclusion);
    if (meshAmbient || pointAmbient) {
        const std::optional<AmbientLighting> lighting =
            ambientLighting(params, rays, entry.transform, errorMessage);
        if (!lighting)
            return { false, false, errorMessage };
        const std::vector<vcg::Point3f> &directions = lighting->directions;

        if (meshAmbient) {
            if (entry.mesh.FN() <= 0)
                return { false, false, QObject::tr("Current mesh has no faces.") };

            VCGMesh &mesh = entry.mesh;
            AmbientSums sums(mesh.face.size());
            vcg::EmbreeAdaptor<VCGMesh> adaptor(mesh);
            adaptor.callbackChunkCount =
                Preferences::instance().intValue(QStringLiteral("advanced.rayCallbackChunks"));
            adaptor.computeAmbientOcclusion(
                mesh, directions, cb, [&](VCGFace &f, int k, float cosine, bool escaped) {
                    sums.add(size_t(&f - &mesh.face[0]), *lighting, k, cosine, escaped);
                });
            if (doc.isOperationCancelRequested())
                return interruptedResult();

            // Each vertex takes the mean of its faces, for the scalar and for the light
            std::vector<vcg::Point3f> vertexLight(mesh.vert.size(), vcg::Point3f(0, 0, 0));
            std::vector<int> vertexFaces(mesh.vert.size(), 0);
            const float lightScale = 4.0f / float(directions.size()); // the sum over rays, to E / pi
            for (size_t fi = 0; fi < mesh.face.size(); ++fi) {
                VCGFace &f = mesh.face[fi];
                if (f.IsD())
                    continue;
                f.Q() = sums.visibility(fi);
                for (int c = 0; c < 3; ++c) {
                    const size_t vi = size_t(f.V(c) - &mesh.vert[0]);
                    vertexLight[vi] += sums.light[fi] * lightScale;
                    ++vertexFaces[vi];
                }
            }
            for (size_t vi = 0; vi < mesh.vert.size(); ++vi)
                if (vertexFaces[vi] > 0)
                    vertexLight[vi] /= float(vertexFaces[vi]);
            vcg::tri::UpdateQuality<VCGMesh>::VertexFromFace(mesh);
            entry.ioMask |= Mask::IOM_FACEQUALITY | Mask::IOM_VERTQUALITY;
            bakeAmbientColor(entry, *lighting, vertexLight);
            doc.markMeshGeometryChanged(
                current->index,
                QObject::tr("Computed mesh ambient occlusion for '%1'").arg(entry.name));
            return qualityResult(
                current->index, MeshFilterVisualizationAttribute::VertexColor,
                { QObject::tr("Computed mesh ambient occlusion using %1 rays under %2")
                      .arg(directions.size()).arg(lighting->description) });
        }

        if (entry.mesh.FN() > 0) {
            return { false, false,
                QObject::tr("Point-cloud ambient occlusion requires a layer without faces.") };
        }
        const int occluderIndex = params.getMesh(QStringLiteral("occluder_mesh"));
        if (occluderIndex < 0 || occluderIndex >= doc.meshCount()
            || doc.mesh(occluderIndex).mesh.FN() <= 0) {
            return { false, false,
                QObject::tr("The point-cloud occluder must be a surface mesh with faces.") };
        }

        const QString normalSource = params.getEnum(QStringLiteral("normal_source"));
        if (normalSource == QStringLiteral("point_normals") && !hasValidVertexNormals(entry.mesh)) {
            return { false, false,
                QObject::tr("Point-normal mode requires a valid normal on every point.") };
        }

        bool invertible = false;
        const QMatrix4x4 worldToTarget = entry.transform.inverted(&invertible);
        if (!invertible) {
            return { false, false,
                QObject::tr("The current mesh transform is not invertible.") };
        }
        Document::MeshEntry &occluder = doc.mesh(occluderIndex);
        // Upload the occluder in target-local coordinates. This honors both layer
        // transforms without copying what may be a very large mesh.
        const QMatrix4x4 occluderToTargetQt = worldToTarget * occluder.transform;
        vcg::EmbreeAdaptor<VCGMesh> adaptor(occluder.mesh, qtToVcg(occluderToTargetQt));
        adaptor.callbackChunkCount =
            Preferences::instance().intValue(QStringLiteral("advanced.rayCallbackChunks"));

        VCGMesh &points = entry.mesh;
        AmbientSums sums(points.vert.size());
        const auto onRay = [&](VCGVertex &v, int k, float cosine, bool escaped) {
            sums.add(size_t(&v - &points.vert[0]), *lighting, k, cosine, escaped);
        };
        const bool spherical = normalSource == QStringLiteral("no_normal_spherical");
        if (normalSource == QStringLiteral("point_normals")) {
            adaptor.computeAmbientOcclusionPerVertex(points, directions, cb, onRay);
        } else if (normalSource == QStringLiteral("closest_occluder_surface")) {
            auto closestSurfaceNormal = [&adaptor](const VCGVertex &vertex) {
                return adaptor.closestFaceNormal(vcg::Point3f::Construct(vertex.cP()));
            };
            adaptor.computeAmbientOcclusionPerVertex(
                points, directions, closestSurfaceNormal, cb, onRay);
        } else if (spherical) {
            adaptor.computeSphericalOcclusionPerVertex(points, directions, cb, onRay);
        } else {
            return { false, false, QObject::tr("Unknown point-cloud normal source.") };
        }
        if (doc.isOperationCancelRequested())
            return interruptedResult();

        // Over a hemisphere the sum over rays becomes the irradiance over pi; without a normal
        // every ray weighs 1 and it becomes the mean radiance around the point.
        const float lightScale = (spherical ? 1.0f : 4.0f) / float(directions.size());
        std::vector<vcg::Point3f> vertexLight(points.vert.size());
        for (size_t vi = 0; vi < points.vert.size(); ++vi) {
            if (points.vert[vi].IsD())
                continue;
            points.vert[vi].Q() = sums.visibility(vi);
            vertexLight[vi] = sums.light[vi] * lightScale;
        }
        entry.ioMask |= Mask::IOM_VERTQUALITY;
        bakeAmbientColor(entry, *lighting, vertexLight);
        doc.markMeshGeometryChanged(
            current->index,
            QObject::tr("Computed point-cloud ambient occlusion for '%1'").arg(entry.name));
        return qualityResult(
            current->index, MeshFilterVisualizationAttribute::VertexColor,
            { QObject::tr("Computed point-cloud ambient occlusion using %1 rays against '%2' under %3")
                  .arg(directions.size())
                  .arg(occluder.name)
                  .arg(lighting->description) });
    }

    if (entry.mesh.FN() <= 0)
        return { false, false, QObject::tr("Current mesh has no faces.") };

    vcg::EmbreeAdaptor<VCGMesh> adaptor(entry.mesh);
    adaptor.callbackChunkCount =
        Preferences::instance().intValue(QStringLiteral("advanced.rayCallbackChunks"));

    if (filterId == QString::fromLatin1(kFilterObscurance)) {
        const float tau = float(params.getDouble(QStringLiteral("tau")));
        adaptor.computeObscurance(entry.mesh, rays, tau, cb);
        if (doc.isOperationCancelRequested())
            return interruptedResult();
        vcg::tri::UpdateQuality<VCGMesh>::VertexFromFace(entry.mesh);
        // Deliberately does NOT bake color: a Compute filter stores the scalar and
        // lets the render pass map scalar->color (via the visualization hint below).
        // Baking here silently destroyed any existing vertex/face color, and the
        // descriptor only ever declared outputModifies FQ/VQ.
        entry.ioMask |= Mask::IOM_FACEQUALITY | Mask::IOM_VERTQUALITY;
        doc.markMeshGeometryChanged(
            current->index,
            QObject::tr("Computed obscurance for '%1'").arg(entry.name));

        return qualityResult(current->index, MeshFilterVisualizationAttribute::FaceQuality, {
            QObject::tr("Computed obscurance using %1 rays and tau=%2")
                .arg(rays)
                .arg(QString::number(tau, 'f', 4))
        });
    }

    if (filterId == QString::fromLatin1(kFilterShapeDiameter)) {
        const float coneAmplitude = float(params.getDouble(QStringLiteral("cone_amplitude")));
        adaptor.computeSDF(entry.mesh, rays, coneAmplitude, cb);
        if (doc.isOperationCancelRequested())
            return interruptedResult();
        vcg::tri::UpdateQuality<VCGMesh>::VertexFromFace(entry.mesh);

        entry.ioMask |=
            Mask::IOM_FACEQUALITY | Mask::IOM_VERTQUALITY;
        doc.markMeshGeometryChanged(
            current->index,
            QObject::tr("Computed shape diameter function for '%1'").arg(entry.name));

        return qualityResult(current->index, MeshFilterVisualizationAttribute::FaceQuality, {
            QObject::tr("Computed SDF using %1 rays and cone amplitude=%2°")
                .arg(rays)
                .arg(QString::number(coneAmplitude, 'f', 2))
        });
    }

    if (filterId == QString::fromLatin1(kFilterSelectVisibleFaces)) {
        const QVector3D dv = params.getPoint3f(QStringLiteral("direction"));
        const vcg::Point3f dir { -float(dv.x()), -float(dv.y()), -float(dv.z()) };
        if (dir.SquaredNorm() <= 1e-20f)
            return { false, false, QObject::tr("Direction vector must be non-zero.") };

        // Always pass incremental=false: the framework manager handles incremental
        // selection by ORing back the pre-run selection when requested.
        adaptor.selectVisibleFaces(entry.mesh, dir, false, cb);
        if (doc.isOperationCancelRequested())
            return interruptedResult();

        entry.ioMask |= Mask::IOM_FACEFLAGS;
        doc.markMeshSelectionChanged(
            current->index,
            QObject::tr("Selected visible faces for '%1'").arg(entry.name));

        // The count is appended by the framework, in the wording every selection filter
        // shares; counting the faces here as well would only say it a second way.
        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterAnalyzeNormals)) {
        const bool parity = params.getBool(QStringLiteral("parity_sampling"));
        adaptor.computeNormalAnalysis(entry.mesh, rays, parity, cb);
        if (doc.isOperationCancelRequested())
            return interruptedResult();

        vcg::tri::UpdateNormal<VCGMesh>::PerFaceNormalized(entry.mesh);
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(entry.mesh);
        vcg::tri::UpdateBounding<VCGMesh>::Box(entry.mesh);

        entry.ioMask |= Mask::IOM_FACENORMAL | Mask::IOM_VERTNORMAL | Mask::IOM_FACEFLAGS;
        doc.markMeshGeometryChanged(
            current->index,
            QObject::tr("Reoriented face normals for '%1'").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Normal reorientation completed (%1 sampling)")
                .arg(parity ? QObject::tr("parity") : QObject::tr("visibility"))
        };
        return result;
    }

    return { false, false, QObject::tr("Unknown filter id: %1").arg(filterId) };
}

void registerEmbreeFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<EmbreeFilterPlugin>());
}
