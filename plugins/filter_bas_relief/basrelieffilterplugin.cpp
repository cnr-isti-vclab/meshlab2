#include "basrelieffilterplugin.h"

#include "document.h"
#include "filterparam.h"
#include "meshfilterpluginmanager.h"
#include "parallelfor.h"
#include "softdepthbuffer.h"
#include "viewtrackball.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vcg/complex/algorithms/create/height_field_plate.h>
#include <vcg/space/bas_relief.h>
#include <vcg/space/clip_half_space.h>
#include <wrap/io_trimesh/io_mask.h>

namespace {

using Relief = vcg::BasRelief;
constexpr QLatin1StringView kCignoni("create_bas_relief_cignoni");
constexpr QLatin1StringView kWeyrich("create_bas_relief_weyrich");
constexpr QLatin1StringView kKerberRange("create_bas_relief_kerber_range");
constexpr QLatin1StringView kKerberGradient("create_bas_relief_kerber_gradient");

// Snapshot's framing works with world-space points. Only vertices used by
// live triangles contribute to the surface sampled by a relief.
ViewTrackball::EyeFraming fitToSurface(ViewTrackball &camera, const Document::MeshEntry &entry,
                                      float &aspect)
{
    const auto &mesh = entry.mesh;
    std::vector<QVector3D> points;
    points.reserve(mesh.VN());
    std::vector<bool> seen(mesh.vert.size());
    for (const auto &face : mesh.face) {
        if (face.IsD())
            continue;
        for (int i = 0; i < 3; ++i) {
            const auto vi = vcg::tri::Index(mesh, face.cV(i));
            if (seen[vi])
                continue;
            seen[vi] = true;
            const QVector3D p = transformPoint(entry.transform, face.cP(i));
            if (std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z()))
                points.push_back(p);
        }
    }
    return camera.frameFromEye(points, aspect, true);
}

// Eye-space depth is affine over each triangle, so the farthest surface
// point is a face corner. Unreferenced vertices do not contribute to relief.
float farthestSurfaceDepth(const VCGMesh &mesh, const QMatrix4x4 &viewFromLocal)
{
    const QVector4D row = viewFromLocal.row(2);
    float far = -std::numeric_limits<float>::infinity();
    for (const auto &face : mesh.face) {
        if (face.IsD())
            continue;
        for (int i = 0; i < 3; ++i) {
            const auto &p = face.cP(i);
            const float depth = -QVector4D::dotProduct(row, QVector4D(p.X(), p.Y(), p.Z(), 1));
            if (std::isfinite(depth))
                far = std::max(far, depth);
        }
    }
    return far;
}

// Run independent multigrid row ranges on the shared worker pool.
void runReliefRows(int count, int grain, const vcg::RegularGridMultigrid::RowTask &task)
{
    parallelFor(size_t(count), [&](size_t first, size_t last) {
        task(int(first), int(last));
    }, size_t(grain));
}

// Projective depth z/w is already affine in screen coordinates. Clip before
// dividing so faces that straddle the near plane still contribute visible pixels.
// The far clip is redundant when the projection already encloses every face.
void rasterizeReliefDepth(Relief::Grid grid, const VCGMesh &mesh, const QMatrix4x4 &clipFromLocal,
                          bool clipFarPlane, Relief::Field &depth, vcg::CallBackPos *cb)
{
    std::vector<QVector4D> projected(mesh.vert.size());
    for (size_t i = 0; i < projected.size(); ++i) {
        const auto &p = mesh.vert[i].cP();
        projected[i] = clipFromLocal * QVector4D(p.X(), p.Y(), p.Z(), 1);
    }

    for (size_t i = 0; i < mesh.face.size(); ++i) {
        if (i % 1024 == 0 && cb &&
            !cb(5 + int(15 * i / mesh.face.size()), "Sampling bas-relief depth"))
            throw std::runtime_error("Bas-relief creation canceled.");
        const auto &face = mesh.face[i];
        if (face.IsD())
            continue;
        // A triangle clipped by six planes can have at most nine vertices.
        std::array<QVector4D, 9> polygon, next;
        for (int j = 0; j < 3; ++j)
            polygon[j] = projected[vcg::tri::Index(mesh, face.cV(j))];
        if (!std::all_of(polygon.begin(), polygon.begin() + 3, [](const QVector4D &v) {
            return std::isfinite(v.x()) && std::isfinite(v.y()) &&
                   std::isfinite(v.z()) && std::isfinite(v.w());
        }))
            continue;

        int count = 3;
        const int planeCount = clipFarPlane ? 6 : 5;
        for (int plane = 0; plane < planeCount && count >= 3; ++plane) {
            const auto distance = [plane](const QVector4D &v) {
                return double(v.w()) + (plane % 2 == 0 ? 1 : -1) * double(v[plane / 2]);
            };
            int n = 0;
            vcg::ClipOutlineByHalfSpace(
                polygon.data(), count, vcg::HalfSpaceBoundary::Closed,
                vcg::ClosingEdgeOrder::BeforeFirst, distance,
                [](const QVector4D &a, const QVector4D &b, double da, double db) {
                    const double t = da / (da - db);
                    return float(1 - t) * a + float(t) * b;
                },
                [&](const QVector4D &point) { next[n++] = point; });
            std::copy_n(next.begin(), n, polygon.begin());
            count = n;
        }
        if (count < 3)
            continue;
        std::array<QVector2D, 9> screen;
        std::array<float, 9> z;
        for (int j = 0; j < count; ++j) {
            if (polygon[j].w() <= 0) {
                count = 0;
                break;
            }
            const QVector3D p = polygon[j].toVector3DAffine();
            screen[j] = QVector2D((0.5f * p.x() + 0.5f) * grid.width,
                                  (0.5f * p.y() + 0.5f) * grid.height);
            // Shift [-1, 1] to [1, 3]. The shared rasterizer requires positive
            // values and zero remains an unambiguous no-hit sentinel.
            z[j] = 2 + std::clamp(p.z(), -1.0f, 1.0f);
        }
        for (int j = 1; j + 1 < count; ++j)
            rasterizeTriangle(grid.width, grid.height, screen[0], screen[j], screen[j + 1],
                              z[0], z[j], z[j + 1], [&](size_t index, float, float, float b, float c) {
                // Constant-depth faces stay exactly constant across the raster.
                const float d = z[0] + b * (z[j] - z[0]) + c * (z[j + 1] - z[0]);
                if (depth[index] == 0 || depth[index] > d)
                    depth[index] = d;
            });
    }
}

class BasReliefFilterPlugin final : public MeshFilterPlugin
{
public:
    QString pluginId() const override { return QStringLiteral("meshlab2.filter.bas_relief"); }
    QString name() const override { return QObject::tr("Bas-Relief Filters"); }

    MeshFilterRunResult runFilter(const QString &filterId, const FilterParams &params,
                                  Document &doc) const override
    {
        if (filterId != kCignoni && filterId != kWeyrich &&
            filterId != kKerberRange && filterId != kKerberGradient)
            return {false, false, QObject::tr("Unknown bas-relief filter.")};

        ViewTrackball::State state;
        QSize viewport;
        QString error;
        if (!ViewTrackball::stateFromCameraStateJson(params.getCameraState(QStringLiteral("camera")),
                                                    state, &error, &viewport))
            return {false, false, error};
        ViewTrackball camera;
        camera.setState(state);

        const auto &entry = doc.mesh(doc.currentMeshIndex());
        const int resolution = params.getInt(QStringLiteral("resolution"));
        const bool fit = params.getBool(QStringLiteral("fitToMesh"));
        double aspect = viewport.isEmpty() ? 1 : double(viewport.width()) / viewport.height();
        if (fit) {
            float fittedAspect = 0.0f;
            const auto framing = fitToSurface(camera, entry, fittedAspect);
            if (framing != ViewTrackball::EyeFraming::Framed)
                return {false, false, ViewTrackball::eyeFramingText(framing)};
            if (!std::isfinite(fittedAspect) || fittedAspect <= 0)
                return {false, false, QObject::tr("The fitted mesh has no image area.")};
            aspect = fittedAspect;
        }
        // Round a fitted grid towards a slightly wider aspect to retain
        // both sides of the fit while keeping square samples.
        const Relief::Grid grid = {
            aspect >= 1 ? resolution : std::max(2, fit ? int(std::ceil(resolution * aspect))
                                                       : int(std::lround(resolution * aspect))),
            aspect <= 1 ? resolution : std::max(2, fit ? int(std::floor(resolution / aspect))
                                                       : int(std::lround(resolution / aspect)))
        };
        // Use the rounded grid's aspect so the distance between adjacent
        // samples is the same horizontally and vertically.
        const float gridAspect = float(grid.width) / grid.height;
        const auto view = camera.viewMatrix();
        QMatrix4x4 projection = camera.projectionMatrix(gridAspect);
        bool clipFarPlane = true;
        if (filterId == kCignoni) {
            const float near = camera.nearClipPlaneDistance();
            const float surfaceFar = farthestSurfaceDepth(entry.mesh, view * entry.transform);
            if (surfaceFar > near) {
                projection = camera.projectionMatrixForClipPlanes(gridAspect, near, surfaceFar);
                // Every face lies on or in front of this plane. Testing it
                // again in float clip coordinates can drop coplanar faces.
                clipFarPlane = false;
            }
        }
        const float planeScale = camera.isOrthographic() ? 1 : camera.state().distance;
        const float sizeX = 2 * planeScale / projection(0, 0) * (grid.width - 1) / grid.width;
        const float sizeY = 2 * planeScale / projection(1, 1) * (grid.height - 1) / grid.height;
        const float size = std::max(sizeX, sizeY);
        if (!std::isfinite(size) || size <= 0)
            return {false, false, QObject::tr("The camera does not define a finite relief plate.")};

        auto *cb = doc.progressCallback();
        Relief::Field heights(grid.size());
        rasterizeReliefDepth(grid, entry.mesh, projection * view * entry.transform,
                             clipFarPlane, heights, cb);
        Relief::Mask foreground(grid.size());
        float maxHeight = 0;
        bool hasSurface = false;
        for (int i = 0; i < grid.size(); ++i) {
            foreground[i] = heights[i] != 0;
            hasSurface |= foreground[i] != 0;
            heights[i] = foreground[i] ? 3.0f - heights[i] : 0;
            maxHeight = std::max(maxHeight, heights[i]);
        }
        if (!hasSurface)
            return {false, false, QObject::tr("The camera sees no triangles in the current layer.")};
        // A fronto-parallel plane at the fitted far depth has zero relief.
        // Do not amplify a couple of raster-depth rounding steps into a rim.
        if (filterId == kCignoni && maxHeight <= 4 * std::numeric_limits<float>::epsilon())
            std::fill(heights.begin(), heights.end(), 0.0f);
        else if (maxHeight > 0)
            for (float &h : heights)
                h /= maxHeight;

        const auto number = [&](const char *id) { return float(params.getDouble(QString::fromLatin1(id))); };
        if (filterId == kWeyrich) {
            heights = Relief::Weyrich(grid, heights, foreground, number("compression"),
                                      number("silhouetteThreshold"), number("silhouetteStep"),
                                      params.getBool(QStringLiteral("flatBackground")),
                                      number("fineDetailGain"), params.getInt(QStringLiteral("diffusionIterations")),
                                      cb, runReliefRows);
        } else if (filterId == kKerberRange) {
            heights = Relief::KerberRange(grid, heights, foreground, number("spatialSigma"), number("rangeSigma"),
                                          params.getInt(QStringLiteral("diffusionIterations")),
                                          number("baseCompression"), number("fineDetailGain"), cb);
        } else if (filterId == kKerberGradient) {
            heights = Relief::KerberGradient(grid, heights, foreground, number("spatialSigma"), number("rangeSigma"),
                                             number("outlierTolerance"), number("baseCompression"), cb, runReliefRows);
        }

        const bool kerber = filterId == kKerberRange || filterId == kKerberGradient;
        Relief::FitHeight(heights, size * number("reliefHeight") / 100, kerber ? &foreground : nullptr);
        if (cb && !cb(96, "Building the bas-relief plate"))
            return {false, false, QObject::tr("Bas-relief creation canceled.")};

        VCGMesh plate;
        vcg::tri::HeightFieldPlate<VCGMesh>::Build(plate, grid.width, grid.height, sizeX, sizeY,
                                                   heights, size * number("backingThickness") / 100);
        if ((cb && !cb(99, "Adding the bas-relief layer")) || doc.isOperationCancelRequested())
            return {false, false, QObject::tr("Bas-relief creation canceled.")};
        const int idx = doc.addMesh(plate, {}, vcg::tri::io::Mask::IOM_VERTNORMAL);
        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.newMeshIndices = {idx};
        return result;
    }
};

} // namespace

void registerBasReliefFilterPlugin(MeshFilterPluginManager &manager)
{
    manager.registerPlugin(std::make_unique<BasReliefFilterPlugin>());
}
