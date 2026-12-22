#include "selectfilterplugin.h"

#include "document.h"
#include "meshfilterpluginmanager.h"
#include "meshscalars.h"
#include "nearestelement.h"
#include "textureassociationutils.h"
#include "viewpointoccluder.h"
#include "viewtrackball.h"
#include <QColor>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMatrix4x4>
#include <QVector3D>
#include <QVector4D>
#include <wrap/io_trimesh/io_mask.h>
#include <vcg/complex/allocate.h>
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/convex_hull.h>
#include <vcg/complex/algorithms/geodesic.h>
#include <vcg/complex/algorithms/parametrization/distortion.h>
#include <vcg/complex/algorithms/parametrization/texel_coverage.h>
#include <vcg/complex/algorithms/parametrization/uv_utils.h>
#include <vcg/complex/algorithms/point_outlier.h>
#include <vcg/complex/algorithms/stat.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/flag.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/selection.h>
#include <vcg/complex/algorithms/update/topology.h>
#include <vcg/space/clip_half_space.h>
#include <vcg/space/intersection2.h>
#include <vcg/math/base.h>
#include <vcg/space/colorspace.h>
#include <vcg/space/distance3.h>
#include <vcg/space/fitting3.h>
#include <vcg/space/triangle3.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

namespace Tex = TextureAssociationUtils;

namespace {
constexpr QLatin1StringView kFilterSelectAll("select_all");
constexpr QLatin1StringView kFilterSelectNone("select_none");
constexpr QLatin1StringView kFilterSelectByAngle("select_faces_by_view_angle");
constexpr QLatin1StringView kFilterSelectVisibleVerts("select_visible_vertices");
constexpr QLatin1StringView kFilterSelectUgly("select_ill_shaped_faces");
constexpr QLatin1StringView kFilterSelectInvert("invert_selection");
constexpr QLatin1StringView kFilterSelectConnected("select_connected_faces");
constexpr QLatin1StringView kFilterSelectFaceFromVert("select_faces_from_vertices");
constexpr QLatin1StringView kFilterSelectVertFromFace("select_vertices_from_faces");
constexpr QLatin1StringView kFilterDeleteSelectedVerts("remove_selected_vertices");
constexpr QLatin1StringView kFilterDeleteAllFaces("remove_all_faces");
constexpr QLatin1StringView kFilterDeleteSelectedFaces("remove_selected_faces");
constexpr QLatin1StringView kFilterDeleteSelectedFaceVerts("remove_selected_faces_and_vertices");
constexpr QLatin1StringView kFilterDeleteSelectedEdges("remove_selected_edges");
constexpr QLatin1StringView kFilterSelectErode("erode_selection");
constexpr QLatin1StringView kFilterSelectDilate("dilate_selection");
constexpr QLatin1StringView kFilterSelectBorder("select_border");
constexpr QLatin1StringView kFilterSelectByFaceQuality("select_faces_by_scalar");
constexpr QLatin1StringView kFilterSelectByVertQuality("select_vertices_by_scalar");
constexpr QLatin1StringView kFilterSelectByColor("select_faces_by_color");
constexpr QLatin1StringView kFilterSelectSelfIntersect("select_self_intersecting_faces");
constexpr QLatin1StringView kFilterSelectTexBorder("select_vertex_texture_seams");
constexpr QLatin1StringView kFilterSelectFoldedUv("select_folded_uv_faces");
constexpr QLatin1StringView kFilterSelectOverlappingUv("select_overlapping_uv_faces");
constexpr QLatin1StringView kFilterSelectNonManifoldFace("select_non_manifold_edges_vcglib");
constexpr QLatin1StringView kFilterSelectNonManifoldVertex("select_non_manifold_vertices");
constexpr QLatin1StringView kFilterSelectFacesByEdge("select_faces_by_edge_length");
constexpr QLatin1StringView kFilterSelectCoplanar("select_coplanar_faces");
constexpr QLatin1StringView kFilterSelectOutlier("select_outliers");
constexpr QLatin1StringView kFilterSelectByRectangle("select_by_screen_rectangle");
constexpr QLatin1StringView kFilterSelectByPolygon("select_by_screen_polygon");
constexpr QLatin1StringView kFilterSelectByPoint("select_by_screen_point");
constexpr QLatin1StringView kFilterSelectEdgePath("select_edges_by_shortest_path");


// Flag the faces of `mesh` that sit on a texel of an unwanted kind (the TexelCoverage::FaceFlag
// bits in faceFlags), counting each texture at the given mipmap level. Returns why that cannot be
// done, or an empty string.
template <bool PerWedge>
QString flagFacesOnTexels(const VCGMesh &mesh, const std::vector<int> &faceChart,
                          const std::vector<QSizeF> &sizes, int level, int subpixelBits,
                          bool allNeighbours, vcg::CallBackPos *cb, std::vector<uint8_t> &faceFlags)
{
    using Coverage = vcg::tri::TexelCoverage<VCGMesh, PerWedge>;
    typename Coverage::Options options;
    options.subpixelBits = subpixelBits;
    if (allNeighbours)
        options.clashRule = Coverage::ClashOnAllNeighbours;
    for (size_t t = 0; t < sizes.size(); ++t) {
        const int width = int(sizes[t].width()) >> level;
        const int height = int(sizes[t].height()) >> level;
        if (width < 1 || height < 1)
            return QObject::tr("Texture %1 is %2 x %3 and has no mipmap level %4.")
                .arg(int(t)).arg(sizes[t].width()).arg(sizes[t].height()).arg(level);
        // A single texture takes every face, whatever texture index they carry.
        Coverage::Compute(mesh, faceChart, sizes.size() == 1 ? -1 : int(t), width, height,
                          width, height, options, cb, &faceFlags);
    }
    return {};
}

// The polygon of select_by_screen_polygon: a JSON array of [x, y] points in normalized screen
// coordinates (origin bottom-left, y up), at least three, implicitly closed.
bool parseScreenPolygon(const QString &text, std::vector<vcg::Point2d> &polygon, QString &error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isArray()) {
        error = QObject::tr("the polygon is not a JSON array of [x, y] points.");
        return false;
    }
    polygon.clear();
    for (const QJsonValue &value : doc.array()) {
        const QJsonArray point = value.toArray();
        if (point.size() != 2 || !point.at(0).isDouble() || !point.at(1).isDouble()
            || !std::isfinite(point.at(0).toDouble()) || !std::isfinite(point.at(1).toDouble())) {
            error = QObject::tr("every polygon point must be a pair of finite numbers.");
            return false;
        }
        polygon.push_back(vcg::Point2d(point.at(0).toDouble(), point.at(1).toDouble()));
    }
    if (polygon.size() < 3) {
        error = QObject::tr("the polygon needs at least three points.");
        return false;
    }
    return true;
}

// An edge cannot outlive either endpoint: the compaction every filter run ends with would
// leave it pointing at nothing. Faces on the doomed vertices are deleted by selecting them;
// edges need the same, and vcglib has no edge-from-vertex selection to do it with.
void deleteEdgesOnSelectedVertices(VCGMesh &mesh)
{
    for (VCGEdge &e : mesh.edge) {
        if (!e.IsD() && (e.V(0)->IsS() || e.V(1)->IsS()))
            vcg::tri::Allocator<VCGMesh>::DeleteEdge(mesh, e);
    }
}

void updateGeometryAfterDeletion(VCGMesh &mesh)
{
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    if (mesh.FN() > 0)
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
}

// Calls fn(corners, n, selected, select) for every live face; select(bool) sets its selection.
template <class Fn>
void forEachSelectableFace(VCGMesh &mesh, Fn fn)
{
    for (VCGFace &f : mesh.face)
        if (!f.IsD()) {
            const VCGVertex *corners[3] = { f.cV(0), f.cV(1), f.cV(2) };
            fn(corners, 3, f.IsS(), [&f](bool on) { on ? f.SetS() : f.ClearS(); });
        }
}

void setFaceEdgeSelected(VCGFace &f, int side, bool on)
{
    on ? f.SetFaceEdgeS(side) : f.ClearFaceEdgeS(side);
}

// The same for every edge: the edges of a polyline and the sides of the faces. A side is stored
// on each face that shares it, so it is visited once per face, and a rule that looks only at its
// two ends and its own selection leaves those copies agreeing with no adjacency to consult. The
// diagonals inside the faces of a polygon mesh (faux) are not edges of it and are left out.
template <class Fn>
void forEachSelectableEdge(VCGMesh &mesh, Fn fn)
{
    for (VCGEdge &e : mesh.edge)
        if (!e.IsD()) {
            const VCGVertex *ends[2] = { e.cV(0), e.cV(1) };
            fn(ends, 2, e.IsS(), [&e](bool on) { on ? e.SetS() : e.ClearS(); });
        }
    for (VCGFace &f : mesh.face)
        for (int k = 0; k < 3 && !f.IsD(); ++k)
            if (!f.IsF(k)) {
                const VCGVertex *ends[2] = { f.cV(k), f.cV((k + 1) % 3) };
                fn(ends, 2, f.IsFaceEdgeS(k), [&f, k](bool on) { setFaceEdgeSelected(f, k, on); });
            }
}

void clearEdgeSelection(VCGMesh &mesh)
{
    vcg::tri::UpdateSelection<VCGMesh>::EdgeClear(mesh);
    vcg::tri::UpdateFlags<VCGMesh>::FaceClearFaceEdgeS(mesh);
}

// The shortest chain of edges from one vertex to another, both included; empty when none joins
// them. Needs VF adjacency and vertex marks. The search writes its distances into the vertex
// scalar, which is the user's, so it is put back.
std::vector<const VCGVertex *> shortestEdgePath(VCGMesh &mesh, VCGVertex *from, VCGVertex *to)
{
    // The search steps along every side of a face. A side that is only a diagonal inside a
    // polygon costs more than any path may.
    constexpr float kNoWay = std::numeric_limits<float>::max();
    const auto cost = [](const VCGVertex *a, const VCGVertex *b) {
        for (vcg::face::VFIterator<VCGFace> it(const_cast<VCGVertex *>(a)); !it.End(); ++it) {
            const int k = it.I(), previous = (k + 2) % 3;
            if ((it.f->cV((k + 1) % 3) == b && !it.f->IsF(k))
                || (it.f->cV(previous) == b && !it.f->IsF(previous)))
                return vcg::Distance(a->cP(), b->cP());
        }
        return kNoWay;
    };
    std::vector<float> scalar;
    scalar.reserve(mesh.vert.size());
    for (const VCGVertex &v : mesh.vert)
        scalar.push_back(v.cQ());
    auto parent = vcg::tri::Allocator<VCGMesh>::AddPerVertexAttribute<VCGVertex *>(mesh);
    for (VCGVertex &v : mesh.vert)
        parent[v] = nullptr;
    // From the far end, so that following the parents gives the path in order.
    vcg::tri::Geodesic<VCGMesh>::PerVertexDijkstraCompute(mesh, { to }, cost, kNoWay, nullptr, nullptr,
                                                          &parent, false, from);
    std::vector<const VCGVertex *> path;
    if (parent[from])
        for (VCGVertex *v = from; path.push_back(v), v != to; )
            v = parent[v];
    vcg::tri::Allocator<VCGMesh>::DeletePerVertexAttribute(mesh, parent);
    for (size_t i = 0; i < mesh.vert.size(); ++i)
        mesh.vert[i].Q() = scalar[i];
    return path;
}

// What lies under one point of the view. Screen distances are in viewport heights, so that they
// are the same across and down.
class ScreenPointPick
{
public:
    ScreenPointPick(const QMatrix4x4 &mvp, double aspect, double x, double y)
        : m_mvp(mvp), m_aspect(aspect), m_ndcX(2 * x - 1), m_ndcY(2 * y - 1), m_point(x * aspect, y, 0)
    {
    }

    // The face nearest to the viewer among those covering the point, or null. With `uvSpace` the
    // corners are the UVs `ioMask` says the mesh has. The point is written as a combination of
    // the corners before the divide by w, so a face reaching behind the eye is handled exactly.
    VCGFace *frontFace(VCGMesh &mesh, int ioMask, bool uvSpace)
    {
        m_uvSpace = uvSpace;
        m_ioMask = ioMask;
        VCGFace *best = nullptr;
        double bestDepth = std::numeric_limits<double>::max();
        for (VCGFace &f : mesh.face) {
            vcg::Point3f corner[3];
            if (f.IsD() || !corners(f, corner))
                continue;
            QVector4D c[3];
            vcg::Point2d v[3];
            for (int k = 0; k < 3; ++k) {
                c[k] = clip(corner[k]);
                v[k] = { c[k].x() - m_ndcX * c[k].w(), c[k].y() - m_ndcY * c[k].w() };
            }
            const double l[3] = { v[1] ^ v[2], v[2] ^ v[0], v[0] ^ v[1] };
            const double sum = l[0] + l[1] + l[2];
            if (sum == 0 || l[0] * sum < 0 || l[1] * sum < 0 || l[2] * sum < 0)
                continue;
            const double w = (l[0] * c[0].w() + l[1] * c[1].w() + l[2] * c[2].w()) / sum;
            const double depth = (l[0] * c[0].z() + l[1] * c[1].z() + l[2] * c[2].z()) / sum / w;
            if (w > kNearW && depth < bestDepth) {
                bestDepth = depth;
                best = &f;
            }
        }
        return best;
    }

    // The corner of a face nearest to the point on screen (`a`), or its nearest side (`a`, `b`),
    // leaving out the diagonals of a polygon mesh. Parts behind the eye are not candidates.
    void nearestOnFace(const VCGFace &f, bool edges, const VCGVertex *&a, const VCGVertex *&b) const
    {
        vcg::Point3f corner[3];
        corners(f, corner);
        double best = std::numeric_limits<double>::max();
        for (int k = 0; k < 3; ++k) {
            const int n = edges ? (k + 1) % 3 : k;
            double t = 0;
            const double d = edges && f.IsF(k) ? best : distance(corner[k], corner[n], t);
            if (d < best) {
                best = d;
                a = f.cV(k);
                b = f.cV(n);
            }
        }
    }

    // The same among all the vertices, or edges, within `tolerance` of the point: the nearest on
    // screen of those no farther from the viewer than the first of them plus 2% of the layer's
    // size. `viewDistance` gives a point's distance from the viewer.
    template <class ViewDistance>
    void nearestWithin(VCGMesh &mesh, bool edges, double tolerance, ViewDistance viewDistance,
                       const VCGVertex *&a, const VCGVertex *&b) const
    {
        const auto forEachCandidate = [&](auto fn) {
            const auto consider = [&](const VCGVertex *p, const VCGVertex *q) {
                double t = 0;
                const double d = distance(p->cP(), q->cP(), t);
                if (d <= tolerance)
                    fn(p, q, d, double(viewDistance(p->cP() + (q->cP() - p->cP()) * float(t))));
            };
            if (edges)
                forEachSelectableEdge(mesh, [&](const VCGVertex *const *ends, int, bool, auto) {
                    consider(ends[0], ends[1]);
                });
            else
                for (const VCGVertex &v : mesh.vert)
                    if (!v.IsD())
                        consider(&v, &v);
        };
        double front = std::numeric_limits<double>::max();
        forEachCandidate([&](auto, auto, double, double depth) { front = std::min(front, depth); });
        front += 0.02 * mesh.bbox.Diag();
        double best = std::numeric_limits<double>::max();
        forEachCandidate([&](const VCGVertex *p, const VCGVertex *q, double d, double depth) {
            if (depth <= front && d < best) {
                best = d;
                a = p;
                b = q;
            }
        });
    }

private:
    static constexpr double kNearW = 1e-6;

    QVector4D clip(const vcg::Point3f &p) const { return m_mvp * QVector4D(p.X(), p.Y(), p.Z(), 1.0f); }

    bool corners(const VCGFace &f, vcg::Point3f *corner) const
    {
        for (int k = 0; k < 3; ++k) {
            corner[k] = f.cP(k);
            if (m_uvSpace) {
                corner[k].Z() = 0;
                if (!vcgFaceCornerUV(m_ioMask, f, k, corner[k].X(), corner[k].Y()))
                    return false;
            }
        }
        return true;
    }

    // On screen, from the point to the segment pq, which may be a single point; `t` is where the
    // nearest point falls along it. Infinite when an end is behind the eye.
    double distance(const vcg::Point3f &p, const vcg::Point3f &q, double &t) const
    {
        const QVector4D cp = clip(p), cq = clip(q);
        if (cp.w() <= kNearW || cq.w() <= kNearW)
            return std::numeric_limits<double>::infinity();
        const vcg::Point3d sp(m_aspect * (cp.x() / cp.w() + 1) / 2, (cp.y() / cp.w() + 1) / 2.0, 0);
        const vcg::Point3d sq(m_aspect * (cq.x() / cq.w() + 1) / 2, (cq.y() / cq.w() + 1) / 2.0, 0);
        const double length = vcg::Distance(sp, sq);
        if (length == 0)
            return vcg::Distance(sp, m_point);
        vcg::Point3d closest;
        double d = 0;
        vcg::SegmentPointDistance(vcg::Segment3d(sp, sq), m_point, closest, d);
        t = vcg::Distance(sp, closest) / length;
        return d;
    }

    QMatrix4x4 m_mvp;
    double m_aspect, m_ndcX, m_ndcY;
    vcg::Point3d m_point;
    bool m_uvSpace = false;
    int m_ioMask = 0;
};

// Edges, polyline ones and triangle sides together, each counted once.
std::size_t selectedEdgeCount(const VCGMesh &mesh)
{
    using Sel = vcg::tri::UpdateSelection<VCGMesh>;
    return Sel::EdgeCount(mesh) + Sel::FaceEdgeCount(mesh);
}

// Grow or shrink one kind of selection by a ring, working from the incidence of cells (faces
// or edges, as one of the two visitors above lists them) and vertices, and writing only the
// kind it was asked about. The classic path goes from faces to vertices and back through
// vcglib's helpers, which clear the vertex selection on the way: on a selection made as
// vertices that left nothing selected, and on one made as faces it left a vertex selection
// nobody had asked for.
//
// Every decision is made from the selection as it stood, and applied afterwards, so one call
// moves the border by exactly one ring however the cells happen to be numbered. Growing and
// shrinking are one rule: a cell takes the state of any cell it shares a vertex with that is
// already in the wanted one.
template <class ForEachCell>
void moveSelectionBorder(VCGMesh &mesh, ForEachCell forEach, bool grow)
{
    std::vector<char> reached(mesh.vert.size(), 0);
    forEach([&](const VCGVertex *const *corners, int n, bool selected, auto) {
        for (int k = 0; k < n && selected == grow; ++k)
            reached[vcg::tri::Index(mesh, corners[k])] = 1;
    });
    forEach([&](const VCGVertex *const *corners, int n, bool selected, auto select) {
        for (int k = 0; k < n && selected != grow; ++k)
            if (reached[vcg::tri::Index(mesh, corners[k])]) {
                select(grow);
                break;
            }
    });
}

// Calls fn(corners, n) for every live face and polyline edge: a vertex's neighbours are the
// vertices it shares either with, so a vertex selection grows along a polyline too.
template <class Fn>
void forEachCell(const VCGMesh &mesh, Fn fn)
{
    for (const VCGFace &f : mesh.face)
        if (!f.IsD()) {
            const VCGVertex *corners[3] = { f.cV(0), f.cV(1), f.cV(2) };
            fn(corners, 3);
        }
    for (const VCGEdge &e : mesh.edge)
        if (!e.IsD()) {
            const VCGVertex *corners[3] = { e.cV(0), e.cV(1), nullptr };
            fn(corners, 2);
        }
}

void dilateVertexSelection(VCGMesh &mesh)
{
    std::vector<char> grown(mesh.vert.size(), 0);
    forEachCell(mesh, [&](const VCGVertex *const *corners, int n) {
        bool touches = false;
        for (int k = 0; k < n; ++k)
            touches = touches || corners[k]->IsS();
        if (!touches)
            return;
        for (int k = 0; k < n; ++k)
            grown[vcg::tri::Index(mesh, corners[k])] = 1;
    });
    for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
        if (grown[i] && !mesh.vert[i].IsD())
            mesh.vert[i].SetS();
    }
}

void erodeVertexSelection(VCGMesh &mesh)
{
    // A selected vertex goes when any face or edge around it has a corner that is not selected.
    std::vector<char> nextToUnselected(mesh.vert.size(), 0);
    forEachCell(mesh, [&](const VCGVertex *const *corners, int n) {
        bool whole = true;
        for (int k = 0; k < n; ++k)
            whole = whole && corners[k]->IsS();
        if (whole)
            return;
        for (int k = 0; k < n; ++k)
            nextToUnselected[vcg::tri::Index(mesh, corners[k])] = 1;
    });
    for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
        if (nextToUnselected[i] && !mesh.vert[i].IsD())
            mesh.vert[i].ClearS();
    }
}

}

QString SelectFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.select");
}

QString SelectFilterPlugin::name() const
{
    return QObject::tr("Selection Filters");
}

MeshFilterRunResult SelectFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    using Mask = vcg::tri::io::Mask;
    using Sel = vcg::tri::UpdateSelection<VCGMesh>;

    auto fail = [](const QString &msg) {
        MeshFilterRunResult result;
        result.success = false;
        result.documentModified = false;
        result.errorMessage = msg;
        return result;
    };

    // The "Selection now contains ..." line every selection filter ends on is appended by
    // MeshFilterPluginManager, which reads the counts back from the layer once the run is
    // over. It used to be built here, which is why the twenty-two filters below agreed with
    // each other and with nothing in any other plugin.
    auto selectionResult = [&](int meshIndex, Document::MeshEntry &entry, const QString &changeMsg, QStringList extra = {}) {
        entry.ioMask |= (Mask::IOM_VERTFLAGS | Mask::IOM_FACEFLAGS);
        doc.markMeshSelectionChanged(meshIndex, changeMsg);
        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = std::move(extra);
        return result;
    };

    auto interruptResult = []() {
        return MeshFilterRunResult{ false, false, QObject::tr("Filter interrupted by user.") };
    };

    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    Document::MeshEntry &entry = doc.mesh(meshIndex);
    VCGMesh &mesh = entry.mesh;
    vcg::CallBackPos *cb = doc.progressCallback();

    if (filterId == QString::fromLatin1(kFilterSelectAll)) {
        if (params.getBool(QStringLiteral("allVerts")))
            Sel::VertexAll(mesh);
        if (params.getBool(QStringLiteral("allFaces")))
            Sel::FaceAll(mesh);
        if (params.getBool(QStringLiteral("allEdges")))
            forEachSelectableEdge(mesh, [](auto, int, bool, auto select) { select(true); });
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Select all on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectNone)) {
        if (params.getBool(QStringLiteral("allVerts")))
            Sel::VertexClear(mesh);
        if (params.getBool(QStringLiteral("allFaces")))
            Sel::FaceClear(mesh);
        if (params.getBool(QStringLiteral("allEdges")))
            clearEdgeSelection(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Clear selection on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectEdgePath)) {
        const auto vertexAt = [&](const QString &id) {
            const QVector3D p = params.getPoint3f(id);
            return nearestVertex(mesh, { p.x(), p.y(), p.z() });
        };
        VCGVertex *const start = vertexAt(QStringLiteral("startPoint"));
        VCGVertex *const end = vertexAt(QStringLiteral("endPoint"));
        if (start == end)
            return fail(QObject::tr("Both points are closest to the same vertex: choose two points farther apart."));
        const std::vector<const VCGVertex *> path = shortestEdgePath(mesh, start, end);
        if (path.empty())
            return fail(QObject::tr("No chain of edges joins the two points on '%1'.").arg(entry.name));

        const QString mode = params.getEnum(QStringLiteral("mode"));
        if (mode == QStringLiteral("replace"))
            clearEdgeSelection(mesh);
        // A shortest path meets a vertex once, so its edges are those whose ends are one step
        // apart along it, whichever face they are seen from.
        std::vector<int> step(mesh.vert.size(), -2);
        double length = 0;
        for (size_t i = 0; i < path.size(); ++i) {
            step[vcg::tri::Index(mesh, path[i])] = int(i);
            if (i > 0)
                length += vcg::Distance(path[i - 1]->cP(), path[i]->cP());
        }
        forEachSelectableEdge(mesh, [&](const VCGVertex *const *ends, int, bool, auto select) {
            const int a = step[vcg::tri::Index(mesh, ends[0])], b = step[vcg::tri::Index(mesh, ends[1])];
            if (a >= 0 && b >= 0 && std::abs(a - b) == 1)
                select(mode != QStringLiteral("subtract"));
        });
        const int edges = int(path.size()) - 1;
        MeshFilterRunResult result = selectionResult(
            meshIndex, entry, QObject::tr("Select shortest path on '%1'").arg(entry.name),
            { QObject::tr("Shortest path: %1 edges, length %2.").arg(edges).arg(length) });
        result.outputValues["edges"] = edges;
        result.outputValues["length"] = length;
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterSelectByRectangle)
        || filterId == QString::fromLatin1(kFilterSelectByPolygon)
        || filterId == QString::fromLatin1(kFilterSelectByPoint)) {
        // Build the projection that maps a mesh element to normalized screen
        // coordinates. Two spaces are supported: the 3D trackball view, and the
        // UV/parametrization view (ortho projection of texture coordinates).
        const QString space = params.getEnum(QStringLiteral("space"));
        const bool uvSpace = (space == QStringLiteral("uv"));
        const float aspect = float(params.getDouble(QStringLiteral("aspect")));
        QMatrix4x4 mvp;
        vcg::Point3f eyeLocal(0.0f, 0.0f, 0.0f); // camera eye in mesh-local space (view3d)
        // Orthographic view: parallel rays, so occlusion is along a direction rather than
        // towards an eye. Unit vector towards the viewer, in mesh-local space.
        bool orthographicView = false;
        vcg::Point3f towardViewerLocal(0.0f, 0.0f, 1.0f);
        if (uvSpace) {
            // Rebuild the exact ortho MVP the UV renderer uses (pan/zoom/aspect).
            const float xLim = aspect >= 1.0f ? aspect : 1.0f;
            const float yLim = aspect >= 1.0f ? 1.0f : (1.0f / std::max(1e-6f, aspect));
            const float zoom = float(params.getDouble(QStringLiteral("uv_zoom")));
            QMatrix4x4 proj;
            proj.ortho(-xLim, xLim, -yLim, yLim, -1.0f, 1.0f);
            QMatrix4x4 model;
            model.scale(zoom, zoom, 1.0f);
            model.translate(-float(params.getDouble(QStringLiteral("uv_pan_x"))),
                            -float(params.getDouble(QStringLiteral("uv_pan_y"))), 0.0f);
            mvp = proj * model;
        } else {
            ViewTrackball::State st;
            QString stErr;
            if (!ViewTrackball::stateFromCameraStateJson(
                    params.getCameraState(QStringLiteral("camera_state")), st, &stErr))
                return fail(QObject::tr("select_by_rectangle: %1").arg(stErr));
            ViewTrackball cam;
            cam.setState(st);
            mvp = cam.projectionMatrix(aspect > 1e-6f ? aspect : 1.0f) * cam.viewMatrix() * entry.transform;
            const QVector3D e = entry.transform.inverted().map(cam.cameraEyePosition());
            eyeLocal = vcg::Point3f(e.x(), e.y(), e.z());
            orthographicView = cam.isOrthographic();
            const QVector3D t =
                entry.transform.inverted().mapVector(-cam.cameraViewDirection()).normalized();
            towardViewerLocal = vcg::Point3f(t.x(), t.y(), t.z());
        }

        if (filterId == QString::fromLatin1(kFilterSelectByPoint)) {
            const QString element = params.getEnum(QStringLiteral("element"));
            const QString mode = params.getEnum(QStringLiteral("mode"));
            ScreenPointPick pick(mvp, aspect, params.getDouble(QStringLiteral("screen_x")),
                                 params.getDouble(QStringLiteral("screen_y")));
            VCGFace *const face = pick.frontFace(mesh, uvSpace ? entry.ioMask : 0, uvSpace);
            const auto wanted = [&mode](bool selected) {
                return mode == QStringLiteral("toggle") ? !selected : mode != QStringLiteral("subtract");
            };
            const bool replace = mode == QStringLiteral("replace");

            const VCGVertex *a = nullptr, *b = nullptr;   // the vertex, or the ends of the edge
            if (element != QStringLiteral("face")) {
                const bool edges = element == QStringLiteral("edge");
                if (face) {
                    pick.nearestOnFace(*face, edges, a, b);
                } else if (!uvSpace) {
                    // No surface there: the nearest vertex or edge within the tolerance, among
                    // those about as near to the viewer as the first of them, so that a click on
                    // a point cloud does not go through it.
                    pick.nearestWithin(mesh, edges, params.getDouble(QStringLiteral("tolerance")),
                        [&](const vcg::Point3f &p) {
                            return orthographicView ? -(p * towardViewerLocal) : vcg::Distance(p, eyeLocal);
                        }, a, b);
                }
            }
            QString what;
            if (element == QStringLiteral("face") && face) {
                const bool on = wanted(face->IsS());
                if (replace)
                    Sel::FaceClear(mesh);
                on ? face->SetS() : face->ClearS();
                what = on ? QObject::tr("Face selected.") : QObject::tr("Face deselected.");
            } else if (element == QStringLiteral("vertex") && a) {
                VCGVertex &v = mesh.vert[vcg::tri::Index(mesh, a)];
                const bool on = wanted(v.IsS());
                if (replace)
                    Sel::VertexClear(mesh);
                on ? v.SetS() : v.ClearS();
                what = on ? QObject::tr("Vertex selected.") : QObject::tr("Vertex deselected.");
            } else if (element == QStringLiteral("edge") && a) {
                // On every face that shares it, found by its two ends.
                const auto forThisEdge = [&](auto fn) {
                    forEachSelectableEdge(mesh, [&](const VCGVertex *const *ends, int, bool selected, auto select) {
                        if ((ends[0] == a && ends[1] == b) || (ends[0] == b && ends[1] == a))
                            fn(selected, select);
                    });
                };
                bool selected = false;
                forThisEdge([&](bool s, auto) { selected = selected || s; });
                const bool on = wanted(selected);
                if (replace)
                    clearEdgeSelection(mesh);
                forThisEdge([&](bool, auto select) { select(on); });
                what = on ? QObject::tr("Edge selected.") : QObject::tr("Edge deselected.");
            } else {
                return fail(QObject::tr("Nothing to select at that point of '%1'.").arg(entry.name));
            }
            return selectionResult(meshIndex, entry,
                                   QObject::tr("Select by point on '%1'").arg(entry.name), { what });
        }

        // The region of the screen that selects, in normalized coordinates (origin
        // bottom-left, y up): the rectangle, or the polygon the lasso drew.
        std::vector<vcg::Point2d> polygon;
        if (filterId == QString::fromLatin1(kFilterSelectByPolygon)) {
            QString polygonError;
            if (!parseScreenPolygon(params.getString(QStringLiteral("polygon")), polygon, polygonError))
                return fail(QObject::tr("select_by_screen_polygon: %1").arg(polygonError));
        } else {
            const double x0 = params.getDouble(QStringLiteral("rect_min_x"));
            const double x1 = params.getDouble(QStringLiteral("rect_max_x"));
            const double y0 = params.getDouble(QStringLiteral("rect_min_y"));
            const double y1 = params.getDouble(QStringLiteral("rect_max_y"));
            polygon = { {x0, y0}, {x1, y0}, {x1, y1}, {x0, y1} };
        }
        double lox = polygon.front().X(), hix = lox, loy = polygon.front().Y(), hiy = loy;
        for (const vcg::Point2d &p : polygon) {
            lox = std::min(lox, p.X()); hix = std::max(hix, p.X());
            loy = std::min(loy, p.Y()); hiy = std::max(hiy, p.Y());
        }
        // A rectangle is its own bounding box; anything else is tested against the outline
        // (even-odd, so a lasso that crosses itself leaves the doubly-wound part out).
        const bool boxOnly = filterId != QString::fromLatin1(kFilterSelectByPolygon);

        // Project a point (3D position, or UV coordinate with z=0) and test it
        // against the normalized region.
        auto inRect = [&](float x, float y, float z) -> bool {
            const QVector4D clip = mvp * QVector4D(x, y, z, 1.0f);
            if (clip.w() <= 1e-6f)
                return false;
            const float sx = (clip.x() / clip.w()) * 0.5f + 0.5f;
            const float sy = (clip.y() / clip.w()) * 0.5f + 0.5f;
            if (sx < lox || sx > hix || sy < loy || sy > hiy)
                return false;
            return boxOnly || vcg::PointInsidePolygonEvenOdd(vcg::Point2d(sx, sy), polygon);
        };

        // Touch: a face or an edge is taken when any part of it projects inside the region,
        // not only its center. Its outline is clipped in front of the eye (clip w > 0) before
        // the divide, so a face reaching behind the camera is judged by the part in view.
        const bool touch = params.getBool(QStringLiteral("touch"));
        const auto touches = [&](const vcg::Point3f *corners, int n) -> bool {
            constexpr float kNearW = 1e-6f;
            QVector4D clip[3];
            for (int k = 0; k < n; ++k)
                clip[k] = mvp * QVector4D(corners[k].X(), corners[k].Y(), corners[k].Z(), 1.0f);
            thread_local std::vector<vcg::Point2d> outline;
            outline.clear();
            const auto add = [](const QVector4D &c) {
                outline.push_back(vcg::Point2d((c.x() / c.w()) * 0.5 + 0.5, (c.y() / c.w()) * 0.5 + 0.5));
            };
            vcg::ClipOutlineByHalfSpace(
                clip, n, vcg::HalfSpaceBoundary::Open, vcg::ClosingEdgeOrder::AfterLast,
                [](const QVector4D &v) { return v.w() - kNearW; },
                [](const QVector4D &a, const QVector4D &b, float, float) {
                    return a + (b - a) * ((kNearW - a.w()) / (b.w() - a.w()));
                }, add);
            if (outline.empty())
                return false;
            // The region's box rejects most elements before the exact test, which would
            // otherwise walk a long lasso for every face of the mesh.
            double ox0 = outline[0].X(), ox1 = ox0, oy0 = outline[0].Y(), oy1 = oy0;
            for (const vcg::Point2d &q : outline) {
                ox0 = std::min(ox0, q.X()); ox1 = std::max(ox1, q.X());
                oy0 = std::min(oy0, q.Y()); oy1 = std::max(oy1, q.Y());
            }
            if (ox1 < lox || ox0 > hix || oy1 < loy || oy0 > hiy)
                return false;
            return vcg::PolygonPolygonIntersect2D(outline, polygon);
        };

        const QString element = params.getEnum(QStringLiteral("element"));
        const QString mode = params.getEnum(QStringLiteral("mode"));
        // Edges are the edges of a polyline and the sides of the faces, each taken by its
        // midpoint as a face is by its barycenter.
        const bool doEdges = (element == QStringLiteral("edge"));
        const bool doFaces = (element == QStringLiteral("face"));

        // "Visible only": keep only faces not occluded from the viewpoint. A ray
        // is cast from the camera eye to each candidate face centroid and the face
        // is dropped if any geometry lies in between (an orthographic view casts parallel rays
        // along the view direction instead). The occlusion query is
        // delegated to ViewpointOccluder (embree when built, vcglib grid otherwise),
        // cached by geometryRevision so repeated drags reuse it. 3D, faces and edges (by
        // their midpoint): an edge is hidden only by faces of its own layer, and a
        // polyline alone has nothing to hide behind.
        const bool visibleOnly =
            params.getBool(QStringLiteral("visible_only")) && !uvSpace && (doFaces || doEdges)
            && mesh.FN() > 0;
        std::shared_ptr<ViewpointOccluder> occluder;
        if (visibleOnly)
            occluder = ViewpointOccluder::getOrBuild(mesh, entry.geometryRevision);
        int changed = 0;

        if (doFaces && mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh has no faces."));
        if (doEdges && mesh.EN() <= 0 && mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh has no edges."));
        if (doEdges && uvSpace && mesh.FN() <= 0)
            return fail(QObject::tr("The edges of a polyline have no UV coordinates: select them in the 3D view."));
        const auto hidden = [&](const vcg::Point3f &p) {
            return visibleOnly
                && (orthographicView ? occluder->isOccludedAlong(p, towardViewerLocal)
                                     : occluder->isOccluded(p, eyeLocal));
        };
        // Whether the region takes a face (three corners) or an edge (two). By default its
        // center must project inside, and be in sight. Touching, any part will do, and it is
        // in sight when its center, a corner or the midpoint of a side is: one ray cannot
        // tell whether the part inside the region is the part that shows.
        const auto hitBy = [&](const vcg::Point3f *corners, int n) {
            vcg::Point3f center(0, 0, 0);
            for (int k = 0; k < n; ++k)
                center += corners[k];
            center /= float(n);
            if (!touch)
                return inRect(center.X(), center.Y(), center.Z()) && !hidden(center);
            if (!touches(corners, n))
                return false;
            if (!visibleOnly || !hidden(center))
                return true;
            for (int k = 0; k < n; ++k)
                if (!hidden(corners[k]) || (n > 2 && !hidden((corners[k] + corners[(k + 1) % n]) * 0.5f)))
                    return true;
            return false;
        };

        // "Expand to": grow what the rectangle touched to the whole connected component, or
        // the whole UV island, it belongs to. The growth has to start from the raw hits
        // rather than from the finished selection -- with Ctrl (subtract) the whole piece
        // under the rectangle must come out, and growing the *remainder* would do very
        // nearly the opposite. So while expanding, the pass below marks hits only and the
        // composition mode is applied afterwards, against a snapshot taken here.
        const QString expandTo = params.getEnum(QStringLiteral("expand_to"));
        if (doEdges && expandTo != QStringLiteral("none"))
            return fail(QObject::tr("Expanding the selection applies to faces and vertices, not edges."));
        const bool expandComponents = expandTo != QStringLiteral("none") && mesh.FN() > 0;
        const bool uvIslands = expandTo == QStringLiteral("uv_islands");
        // The same test the UV reader makes (vcgFaceCornerUV): the mask says the UVs were
        // loaded, the enabled flag that the storage still exists.
        const bool wedgeUV = (entry.ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD)
            && mesh.face.IsWedgeTexCoordEnabled();
        const bool vertexUV = (entry.ioMask & vcg::tri::io::Mask::IOM_VERTTEXCOORD)
            && mesh.vert.IsTexCoordEnabled();
        if (expandComponents && uvIslands && !wedgeUV && !vertexUV)
            return fail(QObject::tr("Expanding to UV islands needs UVs, and '%1' has none.")
                            .arg(entry.name));
        // On a polygon mesh the region is judged per triangle, by center or by touch, and
        // half a quad is no face at all: what it hit is taken to whole polygons before being
        // added or subtracted, the same way as it is grown to components. (The framework
        // keeps every other filter's selection to whole polygons, by what the run changed:
        // keepPolygonsWhole in meshfilterpluginmanager.cpp.) Components are whole already.
        const bool wholePolygons = doFaces && !expandComponents && entry.polygonFaceCount >= 0;
        const bool regroup = expandComponents || wholePolygons;
        std::vector<bool> selectionBefore;
        if (regroup) {
            const std::size_t n = doFaces ? std::size_t(mesh.face.size())
                                          : std::size_t(mesh.vert.size());
            selectionBefore.resize(n, false);
            for (std::size_t i = 0; i < n; ++i)
                selectionBefore[i] = doFaces ? mesh.face[i].IsS() : mesh.vert[i].IsS();
        }
        // Marking hits means selecting them, whatever the requested mode.
        const bool subtract = !regroup && (mode == QStringLiteral("subtract"));
        if (regroup || mode == QStringLiteral("replace")) {
            if (doEdges) {
                clearEdgeSelection(mesh);
            } else if (doFaces) {
                Sel::FaceClear(mesh);
            } else {
                Sel::VertexClear(mesh);
            }
        }
        const std::size_t edgesBefore = doEdges ? selectedEdgeCount(mesh) : 0;
        QElapsedTimer timer;
        timer.start();
        unsigned nThreads = 1;

        if (uvSpace) {
            // UV space: element coordinates come from per-corner parametrization,
            // so iterate faces once. A flat layout has no occlusion, so the plain
            // "select what projects inside" rule is exactly right. Single pass —
            // vertices are shared between faces, so parallel writes are avoided.
            const int ioMask = entry.ioMask;
            std::vector<std::pair<VCGFace *, int>> hitSides;
            for (VCGFace &f : mesh.face) {
                if (f.IsD())
                    continue;
                float u[3], v[3];
                if (!vcgFaceCornerUV(ioMask, f, 0, u[0], v[0])
                    || !vcgFaceCornerUV(ioMask, f, 1, u[1], v[1])
                    || !vcgFaceCornerUV(ioMask, f, 2, u[2], v[2]))
                    continue;
                if (doFaces) {
                    const vcg::Point3f corners[3] = { { u[0], v[0], 0.0f }, { u[1], v[1], 0.0f },
                                                      { u[2], v[2], 0.0f } };
                    if (!hitBy(corners, 3))
                        continue;
                    if (subtract) {
                        if (f.IsS()) { f.ClearS(); ++changed; }
                    } else if (!f.IsS()) {
                        f.SetS(); ++changed;
                    }
                } else if (doEdges) {
                    for (int k = 0; k < 3; ++k) {
                        const int n = (k + 1) % 3;
                        const vcg::Point3f ends[2] = { { u[k], v[k], 0.0f }, { u[n], v[n], 0.0f } };
                        if (!f.IsF(k) && hitBy(ends, 2))
                            hitSides.push_back({ &f, k });
                    }
                } else {
                    for (int c = 0; c < 3; ++c) {
                        VCGVertex *vp = f.V(c);
                        if (!vp || vp->IsD() || !inRect(u[c], v[c], 0.0f))
                            continue;
                        if (subtract) {
                            if (vp->IsS()) { vp->ClearS(); ++changed; }
                        } else if (!vp->IsS()) {
                            vp->SetS(); ++changed;
                        }
                    }
                }
            }
            // The two sides of a seam lie apart in the layout but are one edge: taking either
            // takes it on every face around it.
            if (!hitSides.empty()) {
                VCGMeshFFAdjScope _ffAdj(mesh);
                vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
                for (const auto &[first, firstSide] : hitSides) {
                    VCGFace *f = first;
                    int k = firstSide;
                    do {
                        setFaceEdgeSelected(*f, k, !subtract);
                        VCGFace *const next = f->FFp(k);
                        k = f->FFi(k);
                        f = next;
                    } while (f != first || k != firstSide);
                }
            }
        } else {
            // 3D view space: parallelize over elements. Each writes only its own
            // BitFlags (a fixed per-element component), so ranges need no locking.
            auto worker = [&](std::size_t lo, std::size_t hi) -> int {
                int local = 0;
                if (doFaces) {
                    for (std::size_t i = lo; i < hi; ++i) {
                        VCGFace &f = mesh.face[i];
                        if (f.IsD())
                            continue;
                        const vcg::Point3f corners[3] = { f.cP(0), f.cP(1), f.cP(2) };
                        if (!hitBy(corners, 3))
                            continue;
                        if (subtract) {
                            if (f.IsS()) { f.ClearS(); ++local; }
                        } else if (!f.IsS()) {
                            f.SetS(); ++local;
                        }
                    }
                } else if (doEdges) {
                    // Each face judges its own copy of a side. The ends go in the same order
                    // from every face, so that rounding cannot make the copies disagree.
                    for (std::size_t i = lo; i < hi; ++i) {
                        VCGFace &f = mesh.face[i];
                        for (int k = 0; k < 3 && !f.IsD(); ++k) {
                            const auto [a, b] = std::minmax({ f.cV(k), f.cV((k + 1) % 3) });
                            const vcg::Point3f ends[2] = { a->cP(), b->cP() };
                            if (!f.IsF(k) && hitBy(ends, 2))
                                setFaceEdgeSelected(f, k, !subtract);
                        }
                    }
                } else {
                    for (std::size_t i = lo; i < hi; ++i) {
                        VCGVertex &v = mesh.vert[i];
                        if (v.IsD())
                            continue;
                        const auto &p = v.P();
                        if (!inRect(p.X(), p.Y(), p.Z()))
                            continue;
                        if (subtract) {
                            if (v.IsS()) { v.ClearS(); ++local; }
                        } else if (!v.IsS()) {
                            v.SetS(); ++local;
                        }
                    }
                }
                return local;
            };

            // Sides are judged face by face. Polylines are small next to faces and vertices:
            // their edges take one pass below.
            const std::size_t elemCount = (doFaces || doEdges) ? mesh.face.size() : mesh.vert.size();
            nThreads = std::max(1u, std::thread::hardware_concurrency());
            if (elemCount < 200000)
                nThreads = 1; // thread setup isn't worth it below this size

            if (nThreads <= 1) {
                changed = worker(0, elemCount);
            } else {
                std::vector<std::thread> pool;
                std::vector<int> counts(nThreads, 0);
                const std::size_t chunk = (elemCount + nThreads - 1) / nThreads;
                for (unsigned t = 0; t < nThreads; ++t) {
                    const std::size_t lo = std::size_t(t) * chunk;
                    const std::size_t hi = std::min(elemCount, lo + chunk);
                    if (lo >= hi)
                        break;
                    pool.emplace_back([&counts, &worker, t, lo, hi]() { counts[t] = worker(lo, hi); });
                }
                for (std::thread &th : pool)
                    th.join();
                for (int c : counts)
                    changed += c;
            }
            if (doEdges) {
                for (VCGEdge &e : mesh.edge) {
                    if (e.IsD())
                        continue;
                    const vcg::Point3f ends[2] = { e.cP(0), e.cP(1) };
                    if (hitBy(ends, 2))
                        subtract ? e.ClearS() : e.SetS();
                }
            }
        }

        std::size_t grownComponentFaces = 0;
        if (regroup) {
            {
                // FF adjacency is built here rather than declared in inputPrepare: every
                // drag would otherwise pay for it, and the ordinary case has no use for it.
                VCGMeshFFAdjScope _ffAdj(mesh);
                if (wholePolygons) {
                    vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
                    Sel::FacePolygonExpand(mesh);
                } else {
                    // A UV island is also bounded by the seams. Per-wedge UVs carry them, and
                    // FaceFaceFromTexCoord cuts the adjacency wherever the two sides of an edge
                    // disagree. Per-vertex UVs cannot hold a seam without splitting its
                    // vertices, which already cuts the plain adjacency there.
                    if (uvIslands && wedgeUV)
                        vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(mesh);
                    else
                        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
                    // vcglib only grows components face-wise, so a vertex rectangle goes out
                    // through the faces it touched and comes back over all of theirs.
                    if (!doFaces)
                        Sel::FaceFromVertexLoose(mesh);
                    grownComponentFaces = Sel::FaceConnectedFF(mesh);
                    if (!doFaces)
                        Sel::VertexFromFaceLoose(mesh);
                }
            }

            // Now apply the requested composition against the snapshot.
            changed = 0;
            const std::size_t n = selectionBefore.size();
            for (std::size_t i = 0; i < n; ++i) {
                const bool before = selectionBefore[i];
                const bool grown = doFaces ? mesh.face[i].IsS() : mesh.vert[i].IsS();
                bool after = grown;
                if (mode == QStringLiteral("add"))
                    after = before || grown;
                else if (mode == QStringLiteral("subtract"))
                    after = before && !grown;
                if (after != before)
                    ++changed;
                if (doFaces) {
                    if (after) mesh.face[i].SetS(); else mesh.face[i].ClearS();
                } else {
                    if (after) mesh.vert[i].SetS(); else mesh.vert[i].ClearS();
                }
            }
        }

        const qint64 elapsedMs = timer.elapsed();
        // Counted as edges, not as the copies of a side its faces keep: adding only adds and
        // subtracting only removes, so the difference is what changed.
        if (doEdges) {
            const std::size_t edgesAfter = selectedEdgeCount(mesh);
            changed = int(subtract ? edgesBefore - edgesAfter : edgesAfter - edgesBefore);
        }
        // What the pass went over: the sides of the faces are reached through the faces.
        const int total = doEdges ? mesh.EN() + mesh.FN() : doFaces ? mesh.FN() : mesh.VN();
        const QString elementName = doEdges ? QObject::tr("edges")
            : doFaces ? QObject::tr("faces") : QObject::tr("vertices");
        QStringList messages = {
            QObject::tr("Rectangle %1: %2 %3 affected.")
                .arg(mode)
                .arg(changed)
                .arg(elementName),
            QObject::tr("Projection over %1 %2 took %3 ms across %4 thread(s) "
                        "(GPU overlay update happens afterwards on the render thread).")
                .arg(total)
                .arg(doEdges && mesh.FN() > 0 ? QObject::tr("faces and polyline edges") : elementName)
                .arg(elapsedMs)
                .arg(nThreads)
        };
        if (expandComponents)
            messages << (uvIslands
                             ? QObject::tr("Expanded to whole UV islands (%1 faces in the "
                                           "islands the rectangle touched).")
                             : QObject::tr("Expanded to whole connected components (%1 faces "
                                           "in the components the rectangle touched)."))
                            .arg(grownComponentFaces);
        if (occluder)
            messages << QObject::tr("Visibility test via %1.")
                            .arg(occluder->usesEmbree() ? QObject::tr("embree")
                                                        : QObject::tr("vcglib grid"));
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Rectangle %1 on '%2'").arg(mode, entry.name),
            messages);
    }

    if (filterId == QString::fromLatin1(kFilterSelectVisibleVerts)) {
        if (mesh.VN() < 4)
            return fail(QObject::tr("Visibility selection needs at least 4 vertices."));

        if (params.getBool(QStringLiteral("usecamera"))) {
            return fail(QObject::tr(
                "Use ViewPoint from Mesh Camera is not supported in current MeshLab data model."));
        }

        const QVector3D vp = params.getPoint3f(QStringLiteral("viewpoint"));
        const vcg::Point3f viewpoint(float(vp.x()), float(vp.y()), float(vp.z()));
        const float logR = float(params.getDouble(QStringLiteral("radiusThreshold")));

        // Hidden point removal (Katz/Tal/Basri): mirror every point through a sphere
        // centred on the viewpoint, then take the convex hull of the mirrored set — the
        // points that land on it are the ones visible from the viewpoint.
        //
        // vcglib's ConvexHull::ComputePointVisibility packages exactly this, but it
        // asserts that the viewpoint ends up on the hull and aborts when it does not,
        // which is precisely what happens when the viewpoint sits inside the cloud — the
        // default (0,0,0) on any centred mesh. Composing ComputeConvexHull directly costs
        // a few lines, reports that case as an error instead of crashing, and keeps
        // vcglib's debug printfs out of the log.
        std::vector<int> sourceOfPoint;
        sourceOfPoint.reserve(std::size_t(std::max(0, mesh.VN())));
        float maxDist = 0.0f;
        for (const VCGVertex &v : mesh.vert) {
            if (v.IsD())
                continue;
            maxDist = std::max(maxDist, (v.cP() - viewpoint).Norm());
        }
        if (maxDist <= 0.0f)
            return fail(QObject::tr("All vertices coincide with the viewpoint."));

        const float radius = maxDist * std::pow(10.0f, logR);
        VCGMesh flipped;
        std::vector<int> visibleSources; // nothing is marked until every check has passed
        for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
            if (mesh.vert[i].IsD())
                continue;
            vcg::Point3f q = mesh.vert[i].cP() - viewpoint;
            const float d = q.Norm();
            if (d <= std::numeric_limits<float>::epsilon()) {
                // Sits on the viewpoint: trivially visible, and cannot be mirrored.
                visibleSources.push_back(int(i));
                continue;
            }
            q += q * (2.0f * (radius - d) / d);
            vcg::tri::Allocator<VCGMesh>::AddVertex(flipped, q);
            sourceOfPoint.push_back(int(i));
        }
        if (flipped.VN() < 4)
            return fail(QObject::tr("Visibility selection needs at least 4 live vertices."));

        // The viewpoint itself, at the origin of the mirrored frame. It is a hull vertex
        // exactly when the viewpoint lies outside the point set.
        const std::size_t viewpointPoint = sourceOfPoint.size();
        vcg::tri::Allocator<VCGMesh>::AddVertex(flipped, vcg::Point3f(0.0f, 0.0f, 0.0f));

        VCGMesh hull;
        {
            VCGMeshFFAdjScope ffAdj(hull);
            if (!vcg::tri::ConvexHull<VCGMesh, VCGMesh>::ComputeConvexHull(flipped, hull))
                return fail(QObject::tr("Visibility selection failed: the points are degenerate."));
        }

        auto indexInput = vcg::tri::Allocator<VCGMesh>::GetPerVertexAttribute<std::size_t>(
            hull, std::string("indexInput"));
        bool viewpointOnHull = false;
        for (int i = 0; i < hull.VN(); ++i) {
            const std::size_t source = indexInput[i];
            if (source == viewpointPoint) {
                viewpointOnHull = true;
                continue;
            }
            if (source < sourceOfPoint.size())
                visibleSources.push_back(sourceOfPoint[source]);
        }
        if (!viewpointOnHull) {
            return fail(QObject::tr(
                "The viewpoint (%1, %2, %3) is enclosed by the point set, so visibility is "
                "undefined. Move it outside the mesh.")
                    .arg(QString::number(viewpoint.X(), 'g', 4))
                    .arg(QString::number(viewpoint.Y(), 'g', 4))
                    .arg(QString::number(viewpoint.Z(), 'g', 4)));
        }

        int selected = 0;
        for (int source : visibleSources) {
            VCGVertex &v = mesh.vert[std::size_t(source)];
            if (!v.IsS())
                ++selected;
            v.SetS();
        }

        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Select visible vertices on '%1'").arg(entry.name),
            { QObject::tr("Marked %1 vertices visible from (%2, %3, %4).")
                    .arg(selected)
                    .arg(QString::number(viewpoint.X(), 'g', 4))
                    .arg(QString::number(viewpoint.Y(), 'g', 4))
                    .arg(QString::number(viewpoint.Z(), 'g', 4)) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectByAngle)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh has no faces."));

        if (params.getBool(QStringLiteral("usecamera"))) {
            return fail(QObject::tr(
                "Use ViewPoint from Mesh Camera is not supported in current MeshLab data model."));
        }

        const QVector3D vp = params.getPoint3f(QStringLiteral("viewpoint"));
        const vcg::Point3f viewpoint(float(vp.x()), float(vp.y()), float(vp.z()));
        const float angleDeg = float(params.getDouble(QStringLiteral("anglelimit")));
        const float limit = std::cos(vcg::math::ToRad(angleDeg));

        int selected = 0;
        for (VCGFace &f : mesh.face) {
            vcg::Point3f viewray = vcg::Barycenter(f) - viewpoint;
            const float nrm = std::sqrt(viewray.SquaredNorm());
            if (nrm <= 1e-20f)
                continue;
            viewray /= nrm;
            vcg::Point3f n = f.cN();
            const float nn = std::sqrt(n.SquaredNorm());
            if (nn <= 1e-20f)
                continue;
            n /= nn;
            if (viewray.dot(n) < limit) {
                if (!f.IsS())
                    ++selected;
                f.SetS();
            }
        }

        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Select faces by view angle on '%1'").arg(entry.name),
            { QObject::tr("Marked %1 faces by angle threshold %2°.")
                    .arg(selected)
                    .arg(QString::number(angleDeg, 'f', 2)) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectUgly)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh has no faces."));

        Sel::Clear(mesh);
        int selectedByAR = 0;
        int selectedByNF = 0;
        int selectedByFolded = 0;

        if (params.getBool(QStringLiteral("useAR"))) {
            const float aRatio = float(params.getDouble(QStringLiteral("ARatio")));
            for (VCGFace &f : mesh.face) {
                const float q = vcg::QualityRadii(f.V(0)->P(), f.V(1)->P(), f.V(2)->P());
                if (q < aRatio) {
                    if (!f.IsS())
                        ++selectedByAR;
                    f.SetS();
                }
            }
        }

        if (params.getBool(QStringLiteral("useNF"))) {
            VCGMeshFFAdjScope _ffAdj(mesh);
            vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
            vcg::tri::UpdateNormal<VCGMesh>::PerFaceNormalized(mesh);
            const float nfRatio = float(params.getDouble(QStringLiteral("NFRatio")));
            for (VCGFace &f : mesh.face) {
                float worstAngle = 0.0f;
                for (int ei = 0; ei < 3; ++ei) {
                    VCGFace *adjf = f.FFp(ei);
                    if (!adjf || adjf == &f)
                        continue;
                    vcg::Point3f n0 = f.N();
                    vcg::Point3f n1 = adjf->N();
                    const float nn0 = std::sqrt(n0.SquaredNorm());
                    const float nn1 = std::sqrt(n1.SquaredNorm());
                    if (nn0 <= 1e-20f || nn1 <= 1e-20f)
                        continue;
                    n0 /= nn0;
                    n1 /= nn1;
                    const float dot = std::clamp(n0.dot(n1), -1.0f, 1.0f);
                    const float angle = vcg::math::ToDeg(std::fabs(std::acos(dot)));
                    worstAngle = std::max(worstAngle, angle);
                }
                if (worstAngle > nfRatio) {
                    if (!f.IsS())
                        ++selectedByNF;
                    f.SetS();
                }
            }
        }

        if (params.getBool(QStringLiteral("select_folded_faces"))) {
            const float angleThr =
                float(params.getDouble(QStringLiteral("folded_faces_angle_threshold")));
            const int beforeSel = int(Sel::FaceCount(mesh));
            VCGMeshVFAdjScope _vfAdj(mesh);
            vcg::tri::UpdateTopology<VCGMesh>::VertexFace(mesh);
            vcg::tri::Clean<VCGMesh>::SelectFoldedFaceFromOneRingFaces(
                mesh,
                std::cos(vcg::math::ToRad(angleThr)));
            selectedByFolded = std::max(0, int(Sel::FaceCount(mesh)) - beforeSel);
        }

        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Select problematic faces on '%1'").arg(entry.name),
            {
                QObject::tr("Selected by aspect ratio: %1").arg(selectedByAR),
                QObject::tr("Selected by normal angle: %1").arg(selectedByNF),
                QObject::tr("Selected folded faces: %1").arg(selectedByFolded)
            });
    }

    if (filterId == QString::fromLatin1(kFilterSelectInvert)) {
        if (params.getBool(QStringLiteral("InvVerts")))
            Sel::VertexInvert(mesh);
        if (params.getBool(QStringLiteral("InvFaces")))
            Sel::FaceInvert(mesh);
        if (params.getBool(QStringLiteral("InvEdges")))
            forEachSelectableEdge(mesh, [](auto, int, bool selected, auto select) { select(!selected); });
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Invert selection on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectConnected)) {
        if (mesh.FN() <= 0)
            return fail(QObject::tr("Current mesh has no faces."));
        Sel::FaceConnectedFF(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Expanded connected face selection on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectFaceFromVert)) {
        const bool strict = params.getBool(QStringLiteral("Inclusive"));
        if (strict)
            Sel::FaceFromVertexStrict(mesh);
        else
            Sel::FaceFromVertexLoose(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Transferred vertex selection to faces on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectVertFromFace)) {
        const bool strict = params.getBool(QStringLiteral("Inclusive"));
        if (strict)
            Sel::VertexFromFaceStrict(mesh);
        else
            Sel::VertexFromFaceLoose(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Transferred face selection to vertices on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterDeleteSelectedVerts)) {
        const int selectedVerts = Sel::VertexCount(mesh);
        if (selectedVerts == 0) {
            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = false;
            result.infoMessages = { QObject::tr("Nothing done: no vertex selected.") };
            return result;
        }

        const int beforeV = mesh.VN();
        const int beforeF = mesh.FN();
        Sel::FaceClear(mesh);
        Sel::FaceFromVertexLoose(mesh);
        for (VCGFace &f : mesh.face) {
            if (f.IsS())
                vcg::tri::Allocator<VCGMesh>::DeleteFace(mesh, f);
        }
        deleteEdgesOnSelectedVertices(mesh);
        for (VCGVertex &v : mesh.vert) {
            if (v.IsS())
                vcg::tri::Allocator<VCGMesh>::DeleteVertex(mesh, v);
        }
        updateGeometryAfterDeletion(mesh);
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Deleted selected vertices from '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Deleted %1 vertices, %2 faces.")
                .arg(beforeV - mesh.VN())
                .arg(beforeF - mesh.FN())
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterDeleteAllFaces)) {
        MeshFilterRunResult result;
        result.success = true;
        const int before = mesh.FN();
        if (before <= 0) {
            result.documentModified = false;
            result.infoMessages = { QObject::tr("Nothing done: no faces found in current mesh.") };
            return result;
        }

        for (VCGFace &f : mesh.face)
            vcg::tri::Allocator<VCGMesh>::DeleteFace(mesh, f);
        updateGeometryAfterDeletion(mesh);
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Deleted all faces from '%1'.").arg(entry.name));

        result.documentModified = true;
        result.infoMessages = { QObject::tr("Deleted all %1 faces.").arg(before - mesh.FN()) };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterDeleteSelectedFaces)) {
        const int selectedFaces = Sel::FaceCount(mesh);
        if (selectedFaces == 0) {
            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = false;
            result.infoMessages = { QObject::tr("Nothing done: no faces selected.") };
            return result;
        }

        const int beforeF = mesh.FN();
        for (VCGFace &f : mesh.face) {
            if (f.IsS())
                vcg::tri::Allocator<VCGMesh>::DeleteFace(mesh, f);
        }
        updateGeometryAfterDeletion(mesh);
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Deleted selected faces from '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Deleted %1 faces.")
                .arg(beforeF - mesh.FN())
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterDeleteSelectedEdges)) {
        if (Sel::EdgeCount(mesh) == 0) {
            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = false;
            result.infoMessages = { QObject::tr("Nothing done: no edges selected.") };
            return result;
        }

        // An end of a removed edge goes with it when nothing else uses it any more, so a
        // polyline is not left with stray points. Vertices that were already on their own,
        // the points of a mixed layer, are not this filter's business and stay.
        const int beforeV = mesh.VN();
        const int beforeE = mesh.EN();
        std::vector<char> orphaned(mesh.vert.size(), 0);
        for (VCGEdge &e : mesh.edge) {
            if (e.IsD() || !e.IsS())
                continue;
            orphaned[vcg::tri::Index(mesh, e.V(0))] = 1;
            orphaned[vcg::tri::Index(mesh, e.V(1))] = 1;
            vcg::tri::Allocator<VCGMesh>::DeleteEdge(mesh, e);
        }
        for (const VCGEdge &e : mesh.edge)
            if (!e.IsD())
                orphaned[vcg::tri::Index(mesh, e.cV(0))] = orphaned[vcg::tri::Index(mesh, e.cV(1))] = 0;
        for (const VCGFace &f : mesh.face)
            if (!f.IsD())
                for (int k = 0; k < 3; ++k)
                    orphaned[vcg::tri::Index(mesh, f.cV(k))] = 0;
        for (std::size_t i = 0; i < mesh.vert.size(); ++i)
            if (orphaned[i] && !mesh.vert[i].IsD())
                vcg::tri::Allocator<VCGMesh>::DeleteVertex(mesh, mesh.vert[i]);
        updateGeometryAfterDeletion(mesh);
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Deleted selected edges from '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Deleted %1 edges, %2 vertices.")
                .arg(beforeE - mesh.EN())
                .arg(beforeV - mesh.VN())
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterDeleteSelectedFaceVerts)) {
        const int selectedFaces = Sel::FaceCount(mesh);
        if (selectedFaces == 0) {
            MeshFilterRunResult result;
            result.success = true;
            result.documentModified = false;
            result.infoMessages = { QObject::tr("Nothing done: no faces selected.") };
            return result;
        }

        const int beforeV = mesh.VN();
        const int beforeF = mesh.FN();
        Sel::VertexClear(mesh);
        Sel::VertexFromFaceStrict(mesh);
        for (VCGFace &f : mesh.face) {
            if (f.IsS())
                vcg::tri::Allocator<VCGMesh>::DeleteFace(mesh, f);
        }
        deleteEdgesOnSelectedVertices(mesh);
        for (VCGVertex &v : mesh.vert) {
            if (v.IsS())
                vcg::tri::Allocator<VCGMesh>::DeleteVertex(mesh, v);
        }
        updateGeometryAfterDeletion(mesh);
        doc.markMeshGeometryChanged(
            meshIndex,
            QObject::tr("Deleted selected faces and vertices from '%1'.").arg(entry.name));

        MeshFilterRunResult result;
        result.success = true;
        result.documentModified = true;
        result.infoMessages = {
            QObject::tr("Deleted %1 faces, %2 vertices.")
                .arg(beforeF - mesh.FN())
                .arg(beforeV - mesh.VN())
        };
        return result;
    }

    if (filterId == QString::fromLatin1(kFilterSelectErode)
        || filterId == QString::fromLatin1(kFilterSelectDilate)) {
        const bool erode = (filterId == QString::fromLatin1(kFilterSelectErode));
        const QString element = params.getEnum(QStringLiteral("element"), QStringLiteral("both"));
        if (element == QStringLiteral("edge") ? mesh.EN() == 0 && mesh.FN() == 0
                                              : element != QStringLiteral("vertex") && mesh.FN() == 0)
            return fail(element == QStringLiteral("edge") ? QObject::tr("Current mesh has no edges.")
                                                          : QObject::tr("Current mesh has no faces."));
        if (element == QStringLiteral("face")) {
            moveSelectionBorder(mesh, [&](auto fn) { forEachSelectableFace(mesh, fn); }, !erode);
        } else if (element == QStringLiteral("edge")) {
            moveSelectionBorder(mesh, [&](auto fn) { forEachSelectableEdge(mesh, fn); }, !erode);
        } else if (element == QStringLiteral("vertex")) {
            erode ? erodeVertexSelection(mesh) : dilateVertexSelection(mesh);
        } else if (erode) {
            Sel::VertexFromFaceStrict(mesh);
            Sel::FaceFromVertexStrict(mesh);
        } else {
            Sel::VertexFromFaceLoose(mesh);
            Sel::FaceFromVertexLoose(mesh);
        }
        return selectionResult(
            meshIndex,
            entry,
            (erode ? QObject::tr("Erode selection on '%1'") : QObject::tr("Dilate selection on '%1'"))
                .arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectBorder)) {
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromNone(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::VertexBorderFromFaceBorder(mesh);
        Sel::FaceFromBorderFlag(mesh);
        Sel::VertexFromBorderFlag(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected border on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectByVertQuality)) {
        const float minQ = float(params.getDouble(QStringLiteral("minQ")));
        const float maxQ = float(params.getDouble(QStringLiteral("maxQ")));
        const bool inclusive = params.getBool(QStringLiteral("Inclusive"));
        Sel::VertexFromQualityRange(mesh, minQ, maxQ);
        if (inclusive)
            Sel::FaceFromVertexStrict(mesh);
        else
            Sel::FaceFromVertexLoose(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected by vertex quality on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectByFaceQuality)) {
        const float minQ = float(params.getDouble(QStringLiteral("minQ")));
        const float maxQ = float(params.getDouble(QStringLiteral("maxQ")));
        const bool inclusive = params.getBool(QStringLiteral("Inclusive"));
        Sel::FaceFromQualityRange(mesh, minQ, maxQ);
        if (inclusive)
            Sel::VertexFromFaceStrict(mesh);
        else
            Sel::VertexFromFaceLoose(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected by face quality on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectByColor)) {
        const QColor targetColor = params.getColor(QStringLiteral("Color"));
        const QString colorSpace =
            params.getEnum(QStringLiteral("ColorSpace")).toLower();
        const bool inclusive = params.getBool(QStringLiteral("Inclusive"));
        const float valueRH = float(params.getDouble(QStringLiteral("PercentRH")));
        const float valueGS = float(params.getDouble(QStringLiteral("PercentGS")));
        const float valueBV = float(params.getDouble(QStringLiteral("PercentBV")));

        const float red = targetColor.redF();
        const float green = targetColor.greenF();
        const float blue = targetColor.blueF();
        float hue = targetColor.hueF();
        if (hue < 0.0f)
            hue = 0.0f;
        const float saturation = targetColor.saturationF();
        const float value = targetColor.valueF();

        Sel::FaceClear(mesh);
        Sel::VertexClear(mesh);

        for (VCGVertex &v : mesh.vert) {
            vcg::Color4f cv = vcg::Color4f::Construct(v.C());
            if (colorSpace == QStringLiteral("hsv")) {
                cv = vcg::ColorSpace<float>::RGBtoHSV(cv);
                if (std::fabs(cv[0] - hue) <= valueRH
                    && std::fabs(cv[1] - saturation) <= valueGS
                    && std::fabs(cv[2] - value) <= valueBV) {
                    v.SetS();
                }
            } else {
                if (std::fabs(cv[0] - red) <= valueRH
                    && std::fabs(cv[1] - green) <= valueGS
                    && std::fabs(cv[2] - blue) <= valueBV) {
                    v.SetS();
                }
            }
        }

        if (inclusive)
            Sel::FaceFromVertexStrict(mesh);
        else
            Sel::FaceFromVertexLoose(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected by color on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectTexBorder)) {
        VCGMeshFFAdjScope _ffAdj(mesh);
        vcg::tri::UpdateTopology<VCGMesh>::FaceFaceFromTexCoord(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::VertexBorderFromFaceBorder(mesh);
        Sel::VertexFromBorderFlag(mesh);
        // Restore standard topology and border flags.
        vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::FaceBorderFromFF(mesh);
        vcg::tri::UpdateFlags<VCGMesh>::VertexBorderFromFaceBorder(mesh);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected texture seams on '%1'").arg(entry.name));
    }

    if (filterId == QString::fromLatin1(kFilterSelectFoldedUv)) {
        // The same test the UV reader makes: the mask says the UVs were loaded, the enabled
        // flag that the storage still exists.
        const bool wedgeUV = (entry.ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD)
            && mesh.face.IsWedgeTexCoordEnabled();
        const bool vertexUV = (entry.ioMask & vcg::tri::io::Mask::IOM_VERTTEXCOORD)
            && mesh.vert.IsTexCoordEnabled();
        if (!wedgeUV && !vertexUV)
            return fail(QObject::tr("'%1' has no texture coordinates.").arg(entry.name));

        // A face is folded against its own UV island, so the islands come first. Per-wedge UVs
        // cut the adjacency at their seams; per-vertex UVs hold a seam only by splitting its
        // vertices, which already cuts the plain adjacency there.
        std::vector<int> faceChart;
        int folded = 0;
        {
            VCGMeshFFAdjScope _ffAdj(mesh);
            if (wedgeUV) {
                vcg::tri::UV_Utils<VCGMesh>::PerWedgeCharts(mesh, faceChart);
                folded = vcg::tri::Distortion<VCGMesh, true>::FoldedNum(mesh, faceChart, true);
            } else {
                vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
                std::vector<std::pair<int, VCGMesh::FacePointer>> islands;
                vcg::tri::Clean<VCGMesh>::ConnectedComponents(mesh, islands, &faceChart);
                folded = vcg::tri::Distortion<VCGMesh, false>::FoldedNum(mesh, faceChart, true);
            }
        }
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected folded UV faces on '%1'").arg(entry.name),
            { QObject::tr("Folded faces found: %1").arg(folded) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectOverlappingUv)) {
        const bool wedgeUV = (entry.ioMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD)
            && mesh.face.IsWedgeTexCoordEnabled();
        const bool vertexUV = (entry.ioMask & vcg::tri::io::Mask::IOM_VERTTEXCOORD)
            && mesh.vert.IsTexCoordEnabled();
        if (!wedgeUV && !vertexUV)
            return fail(QObject::tr("'%1' has no texture coordinates.").arg(entry.name));
        const Tex::TextureSizes textures = Tex::resolveTextureSizes(
            entry, params.getInt(QStringLiteral("textureWidth")), params.getInt(QStringLiteral("textureHeight")));
        if (!textures.error.isEmpty())
            return fail(textures.error);
        if (!textures.known)
            return fail(QObject::tr("Texels need a texture size, and '%1' has no texture image: give "
                                    "Texture Width and Texture Height.").arg(entry.name));

        // The islands, as for the folds, since a texel is a clash only against another island.
        std::vector<int> faceChart;
        {
            VCGMeshFFAdjScope _ffAdj(mesh);
            if (wedgeUV) {
                vcg::tri::UV_Utils<VCGMesh>::PerWedgeCharts(mesh, faceChart);
            } else {
                vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
                std::vector<std::pair<int, VCGMesh::FacePointer>> islands;
                vcg::tri::Clean<VCGMesh>::ConnectedComponents(mesh, islands, &faceChart);
            }
        }
        std::vector<uint8_t> faceFlags;
        const int level = params.getInt(QStringLiteral("mipLevel"));
        const int subpixelBits = params.getInt(QStringLiteral("subpixelBits"));
        const bool allNeighbours = params.getEnum(QStringLiteral("clashNeighbours")) == QStringLiteral("all");
        const QString error = wedgeUV
            ? flagFacesOnTexels<true>(mesh, faceChart, textures.sizes, level, subpixelBits, allNeighbours, cb, faceFlags)
            : flagFacesOnTexels<false>(mesh, faceChart, textures.sizes, level, subpixelBits, allNeighbours, cb, faceFlags);
        if (!error.isEmpty())
            return fail(error);

        const bool clash = params.getEnum(QStringLiteral("conflict")) == QStringLiteral("clash");
        const uint8_t wanted = clash ? vcg::tri::TexelCoverage<VCGMesh>::FaceOnClashTexel
                                     : vcg::tri::TexelCoverage<VCGMesh>::FaceOnOverwrittenTexel;
        Sel::FaceClear(mesh);
        int selected = 0;
        for (size_t i = 0; i < mesh.face.size(); ++i) {
            if (!mesh.face[i].IsD() && (faceFlags[i] & wanted)) {
                mesh.face[i].SetS();
                ++selected;
            }
        }
        return selectionResult(
            meshIndex,
            entry,
            clash ? QObject::tr("Selected UV faces on texels that touch another island on '%1'").arg(entry.name)
                  : QObject::tr("Selected UV faces that share texels with another face on '%1'").arg(entry.name),
            { QObject::tr("Faces found: %1 (texture measured in %2, mipmap level %3)").arg(selected).arg(textures.units).arg(level) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectNonManifoldFace)) {

        const int nm = vcg::tri::Clean<VCGMesh>::CountNonManifoldEdgeFF(mesh, true);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected non manifold edges on '%1'").arg(entry.name),
            { QObject::tr("Non manifold edges found: %1").arg(nm) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectNonManifoldVertex)) {

        const int nm = vcg::tri::Clean<VCGMesh>::CountNonManifoldVertexFF(mesh, true);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected non manifold vertices on '%1'").arg(entry.name),
            { QObject::tr("Non manifold vertices found: %1").arg(nm) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectSelfIntersect)) {
        std::vector<VCGFace *> intersFaces;
        vcg::tri::Clean<VCGMesh>::SelfIntersections(mesh, intersFaces);
        Sel::FaceClear(mesh);
        for (VCGFace *f : intersFaces) {
            if (f)
                f->SetS();
        }
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected self intersecting faces on '%1'").arg(entry.name),
            { QObject::tr("Self intersecting faces: %1").arg(int(intersFaces.size())) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectFacesByEdge)) {
        const float threshold = float(params.getDouble(QStringLiteral("Threshold")));
        const int selFaceNum = Sel::FaceOutOfRangeEdge(mesh, 0.0f, threshold);
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected faces by edge length on '%1'").arg(entry.name),
            { QObject::tr("Selected %1 faces with an edge longer than %2.")
                    .arg(selFaceNum)
                    .arg(QString::number(threshold, 'f', 6)) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectCoplanar)) {
        // The plane is the least-squares fit to the vertices of the selected faces, and the
        // selection grows to every face lying on it -- or, with connectedOnly, to those it
        // reaches across edges through faces on the plane. Fitted in double: a scan often
        // sits far from the origin, where float residuals are coarse.
        const double tolerance = params.getDouble(QStringLiteral("maxDistance"));
        const bool connectedOnly = params.getBool(QStringLiteral("connectedOnly"));
        std::vector<char> seen(mesh.vert.size(), 0);
        std::vector<vcg::Point3d> points;
        int selectedFaces = 0;
        for (const VCGFace &f : mesh.face) {
            if (f.IsD() || !f.IsS())
                continue;
            ++selectedFaces;
            for (int i = 0; i < 3; ++i) {
                const std::size_t vi = vcg::tri::Index(mesh, f.cV(i));
                if (!seen[vi]) {
                    seen[vi] = 1;
                    points.push_back(vcg::Point3d::Construct(f.cV(i)->cP()));
                }
            }
        }
        if (selectedFaces == 0)
            return fail(QObject::tr("No faces are selected. Select one or more faces on the plane to extend."));
        if (points.size() < 3)
            return fail(QObject::tr("The selected faces are degenerate and do not define a plane."));

        vcg::Plane3d plane;
        vcg::FitPlaneToPointSet(points, plane);
        // RMS rather than the farthest vertex, so that one noisy vertex does not refuse a
        // selection that plainly lies on a plane, while two walls still do.
        double squareSum = 0.0;
        for (const vcg::Point3d &point : points) {
            const double d = vcg::SignedDistancePlanePoint(plane, point);
            squareSum += d * d;
        }
        const double rms = std::sqrt(squareSum / double(points.size()));
        if (rms > tolerance) {
            return fail(QObject::tr(
                "The selected faces do not lie on one plane: their RMS distance from the "
                "best-fitting plane is %1, more than the %2 tolerance. Select faces on a "
                "single plane, or raise the tolerance.")
                    .arg(rms, 0, 'g', 4)
                    .arg(tolerance, 0, 'g', 4));
        }

        std::vector<char> onPlane(mesh.vert.size(), 0);
        for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
            const VCGVertex &v = mesh.vert[i];
            if (!v.IsD()) {
                onPlane[i] = std::abs(vcg::SignedDistancePlanePoint(
                                 plane, vcg::Point3d::Construct(v.cP()))) <= tolerance;
            }
        }
        auto faceOnPlane = [&](const VCGFace &f) {
            return onPlane[vcg::tri::Index(mesh, f.cV(0))]
                && onPlane[vcg::tri::Index(mesh, f.cV(1))]
                && onPlane[vcg::tri::Index(mesh, f.cV(2))];
        };
        int added = 0;
        if (connectedOnly) {
            // A flood from the selected faces across their edges, through faces on the
            // plane. The selection bit doubles as the visited mark: a face is pushed only
            // when it is selected, so none is pushed twice.
            std::vector<VCGFace *> stack;
            for (VCGFace &f : mesh.face)
                if (!f.IsD() && f.IsS())
                    stack.push_back(&f);
            while (!stack.empty()) {
                VCGFace *f = stack.back();
                stack.pop_back();
                for (int j = 0; j < 3; ++j) {
                    VCGFace *g = f->FFp(j);
                    if (g == f || g->IsD() || g->IsS() || !faceOnPlane(*g))
                        continue;
                    g->SetS();
                    ++added;
                    stack.push_back(g);
                }
            }
        } else {
            for (VCGFace &f : mesh.face) {
                if (!f.IsD() && !f.IsS() && faceOnPlane(f)) {
                    f.SetS();
                    ++added;
                }
            }
        }
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected coplanar faces on '%1'").arg(entry.name),
            { (connectedOnly
                   ? QObject::tr("Added %1 connected faces within %2 of the plane of the %3 selected ones.")
                   : QObject::tr("Added %1 faces within %2 of the plane of the %3 selected ones."))
                    .arg(added)
                    .arg(tolerance, 0, 'g', 6)
                    .arg(selectedFaces) });
    }

    if (filterId == QString::fromLatin1(kFilterSelectOutlier)) {
        if (mesh.VN() <= 0)
            return fail(QObject::tr("Current mesh has no vertices."));
        const float threshold = float(params.getDouble(QStringLiteral("PropThreshold")));
        const int kNearest = std::max(1, params.getInt(QStringLiteral("KNearest")));
        vcg::VertexConstDataWrapper<VCGMesh> wrapper(mesh);
        vcg::KdTree<VCGMesh::ScalarType> kdTree(wrapper);
        const int selVertexNum =
            vcg::tri::OutlierRemoval<VCGMesh>::SelectLoOPOutliers(mesh, kdTree, kNearest, threshold);
        if (doc.isOperationCancelRequested())
            return interruptResult();
        // VCGLib leaves the probability in the attribute outlierScore; it is kept as the scalar
        // outlier_score, for Set Current Scalar or an expression to threshold again. When that
        // scalar is current, from an earlier run, its values are replaced instead: a name is
        // stored once.
        {
            using MeshScalars::Element;
            const QString name = QStringLiteral("outlier_score");
            const std::vector<float> scores = MeshScalars::storedValues(mesh, Element::Vertex, "outlierScore");
            MeshScalars::removeStored(mesh, Element::Vertex, "outlierScore");
            if (MeshScalars::currentName(entry, Element::Vertex) == name)
                MeshScalars::setCurrentValues(mesh, Element::Vertex, scores);
            else
                MeshScalars::store(mesh, Element::Vertex, name.toStdString(), scores);
        }
        doc.markMeshScalarChanged(meshIndex, QObject::tr("Stored outlier_score on '%1'").arg(entry.name));
        return selectionResult(
            meshIndex,
            entry,
            QObject::tr("Selected outliers on '%1'").arg(entry.name),
            { QObject::tr("Selected %1 outlier vertices.").arg(selVertexNum) });
    }

    return fail(QObject::tr("Unknown filter id: %1").arg(filterId));
}

void registerSelectFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<SelectFilterPlugin>());
}
