#include "cgalfilterplugin.h"

#include "document.h"
#include "meshscalars.h"
#include "meshfilterpluginmanager.h"
#include "vcgmesh.h"

#include <CGAL/Advancing_front_surface_reconstruction.h>
#include <CGAL/Alpha_shape_3.h>
#include <CGAL/Alpha_shape_cell_base_3.h>
#include <CGAL/Alpha_shape_vertex_base_3.h>
#include <CGAL/Scale_space_reconstruction_3/Advancing_front_mesher.h>
#include <CGAL/Scale_space_reconstruction_3/Alpha_shape_mesher.h>
#include <CGAL/Scale_space_reconstruction_3/Weighted_PCA_smoother.h>
#include <CGAL/Scale_space_surface_reconstruction_3.h>
#include <CGAL/Delaunay_triangulation_3.h>
#include <CGAL/Exact_predicates_inexact_constructions_kernel.h>
#include <CGAL/Kinetic_surface_reconstruction_3.h>
#include <CGAL/Point_set_3.h>
#include <CGAL/Surface_mesh.h>
#include <CGAL/bilateral_smooth_point_set.h>
#include <CGAL/cluster_point_set.h>
#include <CGAL/edge_aware_upsample_point_set.h>
#include <CGAL/grid_simplify_point_set.h>
#include <CGAL/hierarchy_simplify_point_set.h>
#include <CGAL/poisson_eliminate.h>
#include <CGAL/remove_outliers.h>
#include <CGAL/scanline_orient_normals.h>
#include <CGAL/Shape_detection/Efficient_RANSAC.h>
#include <CGAL/linear_least_squares_fitting_3.h>
#include <CGAL/structure_point_set.h>
#include <CGAL/compute_average_spacing.h>
#include <CGAL/jet_estimate_normals.h>
#include <CGAL/jet_smooth_point_set.h>
#include <CGAL/vcm_estimate_edges.h>
#include <CGAL/vcm_estimate_normals.h>
#include <CGAL/wlop_simplify_and_regularize_point_set.h>
#include <CGAL/mst_orient_normals.h>
#include <CGAL/optimal_bounding_box.h>
#include <CGAL/poisson_surface_reconstruction.h>
#include <CGAL/property_map.h>
#include <CGAL/Triangulation_data_structure_3.h>
#include <CGAL/Triangulation_vertex_base_with_info_3.h>
#include <CGAL/alpha_wrap_3.h>
#include <CGAL/boost/graph/iterator.h>
#include <wrap/io_trimesh/io_mask.h>
#include <vcg/complex/algorithms/create/platonic.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/allocate.h>
#include <vcg/space/index/kdtree/kdtree.h>
#include <QObject>
#include <QStringList>
#include <algorithm>
#include <array>
#include <functional>
#include <cstdint>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace {

constexpr QLatin1StringView kFilterAlphaWrap("reconstruct_surface_by_alpha_wrapping");
constexpr QLatin1StringView kFilterAlphaShape("reconstruct_surface_by_alpha_shape");
constexpr QLatin1StringView kFilterVoronoiFiltering("reconstruct_surface_by_voronoi_filtering");
constexpr QLatin1StringView kFilterScaleSpace("reconstruct_surface_by_scale_space");
constexpr QLatin1StringView kFilterAdvancingFront("reconstruct_surface_by_advancing_front");
constexpr QLatin1StringView kFilterOrientNormals("orient_point_cloud_normals");
constexpr QLatin1StringView kFilterPoisson("reconstruct_surface_by_poisson_cgal");
constexpr QLatin1StringView kFilterKinetic("reconstruct_surface_by_kinetic_partition");
constexpr QLatin1StringView kFilterMeshBoundingBox("create_mesh_bounding_box");
constexpr QLatin1StringView kFilterSceneBoundingBox("create_scene_bounding_box");
constexpr QLatin1StringView kFilterJetSmooth("smooth_point_cloud_by_jet_fitting_cgal");
constexpr QLatin1StringView kFilterBilateralSmooth("smooth_point_cloud_by_bilateral_projection_cgal");
constexpr QLatin1StringView kFilterJetNormals("compute_point_cloud_normals_by_jet_fitting_cgal");
constexpr QLatin1StringView kFilterVcmNormals("compute_point_cloud_normals_by_voronoi_covariance_cgal");
constexpr QLatin1StringView kFilterVcmEdges("select_point_cloud_feature_edges_by_voronoi_covariance_cgal");
constexpr QLatin1StringView kFilterWlop("sample_point_cloud_by_wlop_cgal");
constexpr QLatin1StringView kFilterHierarchy("simplify_point_cloud_by_hierarchy_clustering_cgal");
constexpr QLatin1StringView kFilterGrid("simplify_point_cloud_by_grid_cgal");
constexpr QLatin1StringView kFilterPoissonElimination("sample_point_cloud_by_poisson_elimination_cgal");
constexpr QLatin1StringView kFilterOutliers("select_point_cloud_outliers_by_neighbor_distance_cgal");
constexpr QLatin1StringView kFilterClusters("compute_point_cloud_clusters_cgal");
constexpr QLatin1StringView kFilterRefine("refine_point_cloud_near_edges_cgal");
constexpr QLatin1StringView kFilterScanlines("orient_point_cloud_normals_by_scanlines_cgal");
constexpr QLatin1StringView kFilterPlanes("compute_point_cloud_planes_by_efficient_ransac_cgal");
constexpr QLatin1StringView kFilterStructure("sample_point_cloud_by_plane_structuring_cgal");
using Mask = vcg::tri::io::Mask;
using Kernel = CGAL::Exact_predicates_inexact_constructions_kernel;
using CgalPoint = Kernel::Point_3;
using CgalVector = Kernel::Vector_3;
using CgalMesh = CGAL::Surface_mesh<CgalPoint>;
using Triangle = std::array<std::size_t, 3>;

// An oriented point that remembers where it came from. mst_orient_normals *reorders* its
// input — it packs the successfully oriented points first — so the source vertex index
// has to travel with the point, or the normals cannot be written back.
using OrientedPoint = std::tuple<CgalPoint, CgalVector, std::size_t>;
using OrientedPointMap = CGAL::Nth_of_tuple_property_map<0, OrientedPoint>;
using OrientedNormalMap = CGAL::Nth_of_tuple_property_map<1, OrientedPoint>;

// The kinetic pipeline needs a range it can introspect rather than one described by
// property maps — see runKinetic.
using CgalPointSet = CGAL::Point_set_3<CgalPoint, CgalVector>;

// Alpha shapes need their own triangulation types: the cell and vertex bases carry the
// per-simplex alpha intervals that classify each simplex as the alpha value sweeps.
using AsVertexBase = CGAL::Alpha_shape_vertex_base_3<Kernel>;
using AsCellBase = CGAL::Alpha_shape_cell_base_3<Kernel>;
using AsTds = CGAL::Triangulation_data_structure_3<AsVertexBase, AsCellBase>;
using AsTriangulation = CGAL::Delaunay_triangulation_3<Kernel, AsTds>;
using AlphaShape = CGAL::Alpha_shape_3<AsTriangulation>;

// Scale space: smooth the point set, then mesh it with either of CGAL's two meshers.
using ScaleSpace = CGAL::Scale_space_surface_reconstruction_3<Kernel>;
using ScaleSpaceSmoother = CGAL::Scale_space_reconstruction_3::Weighted_PCA_smoother<Kernel>;
using ScaleSpaceAlphaMesher = CGAL::Scale_space_reconstruction_3::Alpha_shape_mesher<Kernel>;
using ScaleSpaceAdvancingFrontMesher =
    CGAL::Scale_space_reconstruction_3::Advancing_front_mesher<Kernel>;

// Plain Delaunay for the pole-finding pass, and an info-carrying one for the second pass
// where sample points and poles must be told apart.
using PlainDelaunay = CGAL::Delaunay_triangulation_3<Kernel>;
using CrustVertexBase = CGAL::Triangulation_vertex_base_with_info_3<bool, Kernel>;
using CrustTds = CGAL::Triangulation_data_structure_3<CrustVertexBase>;
using CrustDelaunay = CGAL::Delaunay_triangulation_3<Kernel, CrustTds>;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult result;
    result.success = false;
    result.documentModified = false;
    result.errorMessage = message;
    return result;
}

MeshFilterRunResult success(const QStringList &info, int newMeshIndex)
{
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages = info;
    if (newMeshIndex >= 0)
        result.newMeshIndices.push_back(newMeshIndex);
    return result;
}

bool buildTriangleSoup(const VCGMesh &mesh,
                       std::vector<CgalPoint> &points,
                       std::vector<Triangle> &triangles,
                       int &skippedFaces,
                       QString &error)
{
    points.clear();
    triangles.clear();
    skippedFaces = 0;

    std::vector<std::size_t> vertexMap(mesh.vert.size(), std::size_t(-1));
    points.reserve(std::max(0, mesh.VN()));
    for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
        const VCGVertex &v = mesh.vert[i];
        if (v.IsD())
            continue;
        vertexMap[i] = points.size();
        points.emplace_back(v.cP().X(), v.cP().Y(), v.cP().Z());
    }

    const VCGVertex *vertexBase = mesh.vert.empty() ? nullptr : &mesh.vert.front();
    triangles.reserve(std::max(0, mesh.FN()));
    for (const VCGFace &face : mesh.face) {
        if (face.IsD())
            continue;

        Triangle tri{};
        bool valid = true;
        for (int k = 0; k < 3; ++k) {
            const VCGVertex *v = face.cV(k);
            if (!v || !vertexBase) {
                valid = false;
                break;
            }
            const ptrdiff_t rawIndex = v - vertexBase;
            if (rawIndex < 0 || std::size_t(rawIndex) >= vertexMap.size()
                || vertexMap[std::size_t(rawIndex)] == std::size_t(-1)) {
                valid = false;
                break;
            }
            tri[std::size_t(k)] = vertexMap[std::size_t(rawIndex)];
        }

        if (!valid) {
            ++skippedFaces;
            continue;
        }
        if (tri[0] == tri[1] || tri[1] == tri[2] || tri[2] == tri[0]) {
            ++skippedFaces;
            continue;
        }
        triangles.push_back(tri);
    }

    if (points.empty()) {
        error = QObject::tr("Alpha Wrap requires at least one valid vertex.");
        return false;
    }
    // An empty triangle list is allowed: the caller then wraps the bare point set.
    return true;
}

bool copyCgalMeshToVcg(const CgalMesh &source, VCGMesh &target, QString &error)
{
    target.Clear();
    if (source.number_of_vertices() == 0 || source.number_of_faces() == 0) {
        error = QObject::tr("CGAL Alpha Wrap produced an empty mesh.");
        return false;
    }

    std::vector<int> vertexMap(source.number_of_vertices(), -1);
    vcg::tri::Allocator<VCGMesh>::AddVertices(target, int(source.number_of_vertices()));
    int dstIndex = 0;
    for (CgalMesh::Vertex_index v : source.vertices()) {
        const CgalPoint &p = source.point(v);
        target.vert[std::size_t(dstIndex)].P() = vcg::Point3f(float(p.x()), float(p.y()), float(p.z()));
        if (std::size_t(v.idx()) >= vertexMap.size()) {
            error = QObject::tr("CGAL Alpha Wrap returned a mesh with unexpected vertex indexing.");
            return false;
        }
        vertexMap[std::size_t(v.idx())] = dstIndex;
        ++dstIndex;
    }

    for (CgalMesh::Face_index f : source.faces()) {
        std::array<int, 3> faceVertices{};
        int count = 0;
        for (CgalMesh::Vertex_index v : CGAL::vertices_around_face(source.halfedge(f), source)) {
            if (count >= 3) {
                error = QObject::tr("CGAL Alpha Wrap returned a non-triangular face.");
                return false;
            }
            const std::size_t raw = std::size_t(v.idx());
            if (raw >= vertexMap.size() || vertexMap[raw] < 0) {
                error = QObject::tr("CGAL Alpha Wrap returned an invalid face vertex reference.");
                return false;
            }
            faceVertices[std::size_t(count)] = vertexMap[raw];
            ++count;
        }
        if (count != 3) {
            error = QObject::tr("CGAL Alpha Wrap returned a degenerate face.");
            return false;
        }
        vcg::tri::Allocator<VCGMesh>::AddFace(
            target,
            faceVertices[0],
            faceVertices[1],
            faceVertices[2]);
    }

    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(target);
    vcg::tri::UpdateBounding<VCGMesh>::Box(target);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(target);
    return true;
}

// Alpha complex / alpha shape of the current layer's vertices.
//
// CGAL's alpha values are *squared* radii, so the user-facing radius is squared on the
// way in. The facet classification is what separates the two outputs: REGULAR facets are
// on the boundary of the alpha complex — the alpha shape proper — while SINGULAR facets
// are the lower-dimensional bits the complex keeps and the shape drops.
MeshFilterRunResult runAlphaShape(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const VCGMesh &mesh = doc.mesh(meshIndex).mesh;
    if (mesh.VN() < 4)
        return fail(QObject::tr("An alpha shape needs at least 4 vertices."));

    const double alpha = params.getDouble(QStringLiteral("alpha"), 0.0);
    if (!std::isfinite(alpha) || alpha <= 0.0)
        return fail(QObject::tr("Alpha must be a finite value larger than zero."));
    const bool wantComplex = params.getEnum(QStringLiteral("output")) == QStringLiteral("complex");

    std::vector<CgalPoint> points;
    points.reserve(std::size_t(std::max(0, mesh.VN())));
    for (const VCGVertex &v : mesh.vert) {
        if (v.IsD())
            continue;
        points.emplace_back(v.cP().X(), v.cP().Y(), v.cP().Z());
    }
    if (points.size() < 4)
        return fail(QObject::tr("An alpha shape needs at least 4 live vertices."));

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Alpha Shape"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(10, "Building Delaunay triangulation...");

    // Everything that touches a Cell_handle must stay inside this scope: the handles point
    // into `shape`'s compact container, so consuming them after it dies is a use-after-free.
    VCGMesh output;
    try {
        AlphaShape shape(points.begin(), points.end(), Kernel::FT(alpha * alpha),
                         AlphaShape::GENERAL);
        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(60, "Classifying facets...");

        std::vector<AlphaShape::Facet> facets;
        shape.get_alpha_shape_facets(std::back_inserter(facets), AlphaShape::REGULAR);
        if (wantComplex)
            shape.get_alpha_shape_facets(std::back_inserter(facets), AlphaShape::SINGULAR);

        if (facets.empty()) {
            const QString message = QObject::tr(
                "The alpha shape is empty at alpha = %1. Try a larger value.")
                    .arg(QString::number(alpha, 'g', 6));
            doc.finishFilterProgress(false, message);
            return fail(message);
        }

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(85, "Building output mesh...");

        std::unordered_map<const void *, int> vertexIndex;
        for (const AlphaShape::Facet &facet : facets) {
            const AlphaShape::Cell_handle cell = facet.first;
            const int opposite = facet.second;
            int corner[3];
            bool allFinite = true;
            for (int k = 0; k < 3 && allFinite; ++k) {
                auto handle = cell->vertex((opposite + k + 1) % 4);
                if (shape.is_infinite(handle)) {
                    allFinite = false;
                    break;
                }
                const void *key = &*handle;
                auto it = vertexIndex.find(key);
                if (it == vertexIndex.end()) {
                    const CgalPoint &p = handle->point();
                    auto vi = vcg::tri::Allocator<VCGMesh>::AddVertex(
                        output, vcg::Point3f(float(p.x()), float(p.y()), float(p.z())));
                    it = vertexIndex.emplace(key, int(vcg::tri::Index(output, *vi))).first;
                }
                corner[k] = it->second;
            }
            if (!allFinite)
                continue;
            if (corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2])
                continue;
            vcg::tri::Allocator<VCGMesh>::AddFace(output, corner[0], corner[1], corner[2]);
        }
    } catch (const std::exception &e) {
        const QString message =
            QObject::tr("CGAL alpha shape failed: %1").arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    if (output.FN() <= 0) {
        const QString message = QObject::tr("The alpha shape produced no faces.");
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    // MeshLab stores the facet circumradius in face quality; keep that, it is what makes
    // the result explorable with the scalar histogram.
    for (VCGFace &f : output.face) {
        const float a = (f.cV(1)->cP() - f.cV(0)->cP()).Norm();
        const float b = (f.cV(2)->cP() - f.cV(1)->cP()).Norm();
        const float c = (f.cV(0)->cP() - f.cV(2)->cP()).Norm();
        const float area = vcg::DoubleArea(f) * 0.5f;
        f.Q() = (area > std::numeric_limits<float>::epsilon()) ? (a * b * c) / (4.0f * area) : 0.0f;
    }

    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(output);
    vcg::tri::UpdateBounding<VCGMesh>::Box(output);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(output);

    const int ioMask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL
        | Mask::IOM_FACEQUALITY;
    const int newIndex = doc.addMesh(
        output,
        {},
        ioMask);
    if (newIndex < 0) {
        const QString message = QObject::tr("Failed to add the alpha shape layer.");
        doc.finishFilterProgress(false, message);
        return fail(message);
    }
    doc.mesh(newIndex).transform = doc.mesh(meshIndex).transform;  // built from its local coordinates
    MeshScalars::nameCurrent(doc.mesh(newIndex), MeshScalars::Element::Face, QStringLiteral("circumradius"));
    doc.finishFilterProgress(true, QObject::tr("Generated alpha shape."));

    QStringList info;
    info << QObject::tr("Alpha: %1").arg(QString::number(alpha, 'g', 6))
         << QObject::tr("Input: %1 points.").arg(points.size())
         << QObject::tr("Output mesh: %1 vertices, %2 faces.").arg(output.VN()).arg(output.FN());
    MeshFilterRunResult result = success(info, newIndex);
    // Which of the two this run produced is a parameter, not a property of the filter, so
    // the descriptor's tag cannot say it and the result overrides it.
    result.outputTags << (wantComplex ? QStringLiteral("alpha complex")
                                      : QStringLiteral("alpha shape"));
    return result;
}

// Voronoi filtering — the Amenta/Bern "crust". Two Delaunay passes:
//
//  1. Triangulate the samples. For each sample p, its *poles* are the two Voronoi
//     vertices of its cell farthest from it, one on each side: p+ is the farthest one,
//     p- the farthest lying in the opposite half-space. The poles approximate the medial
//     axis, so they sit far from the surface.
//  2. Triangulate samples *and* poles together. A Delaunay triangle whose three corners
//     are all samples cannot span the medial axis, so those triangles are the surface.
//
// The guarantee assumes a closed, well-sampled surface. Points on the convex hull have
// unbounded Voronoi cells and thus no finite outer pole, so boundaries stay ragged — a
// property of the algorithm, not of this implementation.
MeshFilterRunResult runVoronoiFiltering(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const VCGMesh &mesh = doc.mesh(meshIndex).mesh;
    if (mesh.VN() < 4)
        return fail(QObject::tr("Voronoi filtering needs at least 4 vertices."));

    const double threshold = params.getDouble(QStringLiteral("threshold"), 10.0);
    if (!std::isfinite(threshold) || threshold <= 0.0)
        return fail(QObject::tr("Threshold must be a finite value larger than zero."));

    std::vector<CgalPoint> samples;
    samples.reserve(std::size_t(std::max(0, mesh.VN())));
    for (const VCGVertex &v : mesh.vert) {
        if (v.IsD())
            continue;
        samples.emplace_back(v.cP().X(), v.cP().Y(), v.cP().Z());
    }
    if (samples.size() < 4)
        return fail(QObject::tr("Voronoi filtering needs at least 4 live vertices."));

    // Voronoi vertices of an almost-degenerate cell shoot off to infinity; anything
    // farther than this from its sample is discarded rather than used as a pole.
    const double diagonal = double(mesh.bbox.Diag());
    const double maxPoleDistance = (diagonal > 0.0 ? diagonal : 1.0) * threshold;

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Voronoi Filtering"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(10, "Triangulating samples...");

    VCGMesh output;
    int poleCount = 0;
    try {
        PlainDelaunay delaunay(samples.begin(), samples.end());
        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(35, "Selecting poles...");

        std::vector<CgalPoint> poles;
        std::vector<PlainDelaunay::Cell_handle> cells;
        for (auto v = delaunay.finite_vertices_begin(); v != delaunay.finite_vertices_end(); ++v) {
            const CgalPoint &p = v->point();
            cells.clear();
            delaunay.finite_incident_cells(v, std::back_inserter(cells));

            // First pole: farthest Voronoi vertex of this cell.
            CgalPoint firstPole;
            double bestSquared = -1.0;
            for (const auto &cell : cells) {
                const CgalPoint dual = delaunay.dual(cell);
                const double squared = CGAL::squared_distance(p, dual);
                if (squared > maxPoleDistance * maxPoleDistance)
                    continue;
                if (squared > bestSquared) {
                    bestSquared = squared;
                    firstPole = dual;
                }
            }
            if (bestSquared <= 0.0)
                continue; // unbounded or degenerate cell: no usable pole
            poles.push_back(firstPole);

            // Second pole: farthest Voronoi vertex on the other side of the surface.
            const Kernel::Vector_3 outward = firstPole - p;
            CgalPoint secondPole;
            double bestOpposite = -1.0;
            for (const auto &cell : cells) {
                const CgalPoint dual = delaunay.dual(cell);
                if ((dual - p) * outward >= 0.0)
                    continue;
                const double squared = CGAL::squared_distance(p, dual);
                if (squared > maxPoleDistance * maxPoleDistance)
                    continue;
                if (squared > bestOpposite) {
                    bestOpposite = squared;
                    secondPole = dual;
                }
            }
            if (bestOpposite > 0.0)
                poles.push_back(secondPole);
        }
        poleCount = int(poles.size());
        if (poles.empty()) {
            const QString message = QObject::tr(
                "No poles could be selected. The point set may be too small, degenerate, or "
                "entirely on its convex hull.");
            doc.finishFilterProgress(false, message);
            return fail(message);
        }

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(60, "Triangulating samples and poles...");

        // Second pass. Samples are flagged true, poles false.
        std::vector<std::pair<CgalPoint, bool>> tagged;
        tagged.reserve(samples.size() + poles.size());
        for (const CgalPoint &p : samples)
            tagged.emplace_back(p, true);
        for (const CgalPoint &p : poles)
            tagged.emplace_back(p, false);
        CrustDelaunay crust(tagged.begin(), tagged.end());

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(85, "Extracting the crust...");

        std::unordered_map<const void *, int> vertexIndex;
        for (auto facet = crust.finite_facets_begin(); facet != crust.finite_facets_end(); ++facet) {
            const CrustDelaunay::Cell_handle cell = facet->first;
            const int opposite = facet->second;
            int corner[3];
            bool allSamples = true;
            for (int k = 0; k < 3 && allSamples; ++k) {
                auto handle = cell->vertex((opposite + k + 1) % 4);
                if (crust.is_infinite(handle) || !handle->info()) {
                    allSamples = false;
                    break;
                }
                const void *key = &*handle;
                auto it = vertexIndex.find(key);
                if (it == vertexIndex.end()) {
                    const CgalPoint &p = handle->point();
                    auto vi = vcg::tri::Allocator<VCGMesh>::AddVertex(
                        output, vcg::Point3f(float(p.x()), float(p.y()), float(p.z())));
                    it = vertexIndex.emplace(key, int(vcg::tri::Index(output, *vi))).first;
                }
                corner[k] = it->second;
            }
            if (!allSamples)
                continue;
            if (corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2])
                continue;
            vcg::tri::Allocator<VCGMesh>::AddFace(output, corner[0], corner[1], corner[2]);
        }
    } catch (const std::exception &e) {
        const QString message =
            QObject::tr("CGAL Voronoi filtering failed: %1").arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    if (output.FN() <= 0) {
        const QString message = QObject::tr(
            "Voronoi filtering produced no faces. The sampling may be too sparse or too noisy.");
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(output);
    vcg::tri::UpdateBounding<VCGMesh>::Box(output);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(output);

    const int ioMask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;
    const int newIndex = doc.addMesh(output, {}, ioMask);
    if (newIndex < 0) {
        const QString message = QObject::tr("Failed to add the Voronoi filtering layer.");
        doc.finishFilterProgress(false, message);
        return fail(message);
    }
    doc.mesh(newIndex).transform = doc.mesh(meshIndex).transform;  // built from its local coordinates
    doc.finishFilterProgress(true, QObject::tr("Generated crust surface."));

    QStringList info;
    info << QObject::tr("Input: %1 samples, %2 poles.").arg(samples.size()).arg(poleCount)
         << QObject::tr("Output mesh: %1 vertices, %2 faces.").arg(output.VN()).arg(output.FN());
    return success(info, newIndex);
}

// Collect the current layer's live vertex positions. Every reconstruction here works
// from points alone, so faces and normals are ignored.
std::vector<CgalPoint> collectPoints(const VCGMesh &mesh)
{
    std::vector<CgalPoint> points;
    points.reserve(std::size_t(std::max(0, mesh.VN())));
    for (const VCGVertex &v : mesh.vert) {
        if (v.IsD())
            continue;
        points.emplace_back(v.cP().X(), v.cP().Y(), v.cP().Z());
    }
    return points;
}

// Build a VCG mesh from a point array plus index triples into it. Both scale space and
// advancing front report their result this way, so unlike the alpha shape there are no
// triangulation handles to outlive.
void buildIndexedMesh(const std::vector<CgalPoint> &points,
                      const std::vector<std::array<std::size_t, 3>> &facets,
                      VCGMesh &output)
{
    std::vector<int> remap(points.size(), -1);
    for (const auto &f : facets) {
        int corner[3];
        bool ok = true;
        for (int k = 0; k < 3 && ok; ++k) {
            const std::size_t idx = f[std::size_t(k)];
            if (idx >= points.size()) {
                ok = false;
                break;
            }
            if (remap[idx] < 0) {
                const CgalPoint &p = points[idx];
                auto vi = vcg::tri::Allocator<VCGMesh>::AddVertex(
                    output, vcg::Point3f(float(p.x()), float(p.y()), float(p.z())));
                remap[idx] = int(vcg::tri::Index(output, *vi));
            }
            corner[k] = remap[idx];
        }
        if (!ok)
            continue;
        if (corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2])
            continue;
        vcg::tri::Allocator<VCGMesh>::AddFace(output, corner[0], corner[1], corner[2]);
    }
}

MeshFilterRunResult finishReconstruction(
    Document &doc, VCGMesh &output, const QString &layerName,
    const QString &emptyMessage, QStringList info)
{
    if (output.FN() <= 0) {
        doc.finishFilterProgress(false, emptyMessage);
        return fail(emptyMessage);
    }

    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(output);
    vcg::tri::UpdateBounding<VCGMesh>::Box(output);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(output);

    const int ioMask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;
    // Every reconstruction reads the current layer's local coordinates, and the current
    // layer is still the source until addMesh() moves it onto the new one.
    const QMatrix4x4 sourceTransform = doc.mesh(doc.currentMeshIndex()).transform;
    const int newIndex = doc.addMesh(output, {}, ioMask);
    if (newIndex < 0) {
        const QString message = QObject::tr("Failed to add the %1 layer.").arg(layerName);
        doc.finishFilterProgress(false, message);
        return fail(message);
    }
    doc.mesh(newIndex).transform = sourceTransform;
    doc.finishFilterProgress(true, QObject::tr("Generated %1.").arg(layerName));

    info << QObject::tr("Output mesh: %1 vertices, %2 faces.").arg(output.VN()).arg(output.FN());
    return success(info, newIndex);
}

// Scale-space surface reconstruction.
//
// The point set is smoothed for a number of iterations, producing a coarser "scale" at
// which the surface is easier to extract; the mesher then triangulates the smoothed
// points. Note that the output vertices are the *smoothed* positions, so unlike the
// other interpolating reconstructions here they do not coincide with the input points.
MeshFilterRunResult runScaleSpace(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const VCGMesh &mesh = doc.mesh(meshIndex).mesh;
    if (mesh.VN() < 4)
        return fail(QObject::tr("Scale-space reconstruction needs at least 4 vertices."));

    const int iterations = std::max(0, params.getInt(QStringLiteral("iterations"), 4));
    const int neighbors = std::max(3, params.getInt(QStringLiteral("neighbors"), 12));
    const int samples = std::max(neighbors, params.getInt(QStringLiteral("samples"), 300));
    const bool useAdvancingFront =
        params.getEnum(QStringLiteral("mesher")) == QStringLiteral("advancing_front");
    const double alpha = params.getDouble(QStringLiteral("alpha"), 0.0);
    const bool separateShells = params.getBool(QStringLiteral("separateShells"), false);
    const bool forceManifold = params.getBool(QStringLiteral("forceManifold"), true);
    if (!useAdvancingFront && (!std::isfinite(alpha) || alpha <= 0.0))
        return fail(QObject::tr("Alpha must be a finite value larger than zero."));

    std::vector<CgalPoint> points = collectPoints(mesh);
    if (points.size() < 4)
        return fail(QObject::tr("Scale-space reconstruction needs at least 4 live vertices."));

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Scale Space"));

    VCGMesh output;
    std::size_t pointCount = 0;
    try {
        ScaleSpace reconstruction;
        reconstruction.insert(points.begin(), points.end());

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(20, "Smoothing the point set...");
        if (iterations > 0) {
            reconstruction.increase_scale(
                std::size_t(iterations),
                ScaleSpaceSmoother(unsigned(neighbors), unsigned(samples)));
        }

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(60, "Meshing...");
        if (useAdvancingFront)
            reconstruction.reconstruct_surface(ScaleSpaceAdvancingFrontMesher());
        else
            reconstruction.reconstruct_surface(
                ScaleSpaceAlphaMesher(Kernel::FT(alpha * alpha), separateShells, forceManifold));

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(85, "Building output mesh...");

        // Read back the smoothed points: the facets index into them, not into the input.
        std::vector<CgalPoint> smoothed(
            reconstruction.points_begin(), reconstruction.points_end());
        pointCount = smoothed.size();
        std::vector<std::array<std::size_t, 3>> facets(
            reconstruction.facets_begin(), reconstruction.facets_end());
        buildIndexedMesh(smoothed, facets, output);
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL scale-space reconstruction failed: %1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    QStringList info;
    info << QObject::tr("Smoothed %1 point(s) over %2 iteration(s).")
                .arg(pointCount).arg(iterations)
         << (useAdvancingFront ? QObject::tr("Mesher: advancing front.")
                               : QObject::tr("Mesher: alpha shape."));
    return finishReconstruction(
        doc, output, QObject::tr("Scale Space"),
        QObject::tr("Scale-space reconstruction produced no faces. Try more smoothing "
                    "iterations, or a larger alpha."),
        info);
}

// Advancing-front surface reconstruction (Da, Cohen-Steiner and Fabri). An interpolating
// method: it grows a triangulation outward from a seed facet, so every output vertex is
// an input point. CGAL has no ball-pivoting implementation; this is its counterpart to
// the vcglib Ball Pivoting filter, and the two are worth comparing.
MeshFilterRunResult runAdvancingFront(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const VCGMesh &mesh = doc.mesh(meshIndex).mesh;
    if (mesh.VN() < 4)
        return fail(QObject::tr("Advancing front needs at least 4 vertices."));

    const double radiusRatioBound = params.getDouble(QStringLiteral("radiusRatioBound"), 5.0);
    const double betaDegrees = params.getDouble(QStringLiteral("beta"), 30.0);
    if (!std::isfinite(radiusRatioBound) || radiusRatioBound <= 0.0)
        return fail(QObject::tr("Radius ratio bound must be a finite value larger than zero."));
    if (!std::isfinite(betaDegrees) || betaDegrees < 0.0 || betaDegrees >= 90.0)
        return fail(QObject::tr("Beta must be in the range [0, 90) degrees."));

    std::vector<CgalPoint> points = collectPoints(mesh);
    if (points.size() < 4)
        return fail(QObject::tr("Advancing front needs at least 4 live vertices."));

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Advancing Front"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(20, "Running advancing front...");

    VCGMesh output;
    try {
        // CGAL takes beta in radians.
        const double beta = betaDegrees * M_PI / 180.0;
        std::vector<std::array<std::size_t, 3>> facets;
        CGAL::advancing_front_surface_reconstruction(
            points.begin(), points.end(), std::back_inserter(facets), radiusRatioBound, beta);

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(85, "Building output mesh...");
        buildIndexedMesh(points, facets, output);
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL advancing front failed: %1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    QStringList info;
    info << QObject::tr("Input: %1 points.").arg(points.size());
    return finishReconstruction(
        doc, output, QObject::tr("Advancing Front"),
        QObject::tr("Advancing front produced no faces. The sampling may be too sparse "
                    "or too noisy; try raising the radius ratio bound."),
        info);
}

// Collect the current layer's live vertices as oriented points, each tagged with its
// index in the VCG mesh so results can be written back after CGAL reorders the range.
std::vector<OrientedPoint> collectOrientedPoints(const VCGMesh &mesh)
{
    std::vector<OrientedPoint> points;
    points.reserve(std::size_t(std::max(0, mesh.VN())));
    for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
        const VCGVertex &v = mesh.vert[i];
        if (v.IsD())
            continue;
        points.emplace_back(
            CgalPoint(v.cP().X(), v.cP().Y(), v.cP().Z()),
            CgalVector(v.cN().X(), v.cN().Y(), v.cN().Z()),
            i);
    }
    return points;
}

// Fixed because the oriented box is found by an evolutionary optimizer: an unseeded run
// gives a slightly different box every time, which would make the filter unreplayable from
// the action history for no benefit anyone wants from a bounding box.
constexpr unsigned int kOrientedBoxSeed = 0x5eedu;

// What a bounding-box filter measures: one layer in its own frame, or every visible layer
// in world space. Gathering the two subjects through the same struct is what lets the two
// filters share every line below -- they differ in which points go in and which matrix the
// resulting layer comes out with, and in nothing else.
struct BoxSubject
{
    QString name;
    QMatrix4x4 transform;    // matrix given to the new box layer
    // The layer the box was measured from, remembered here because addMesh() moves the
    // current index onto the new box and the rotation has to go to the source.
    int sourceIndex = -1;
    // Every layer that contributed a point, for naming the result. The scene box treats
    // them all alike, so it is named after the set rather than after one of them.
    QVector<int> contributors;
    vcg::Box3f aabb;         // bounds of the measured points, in the frame they were measured in
    int vertexCount = 0;
    int layerCount = 0;
    // Filled only when an oriented box was actually asked for. CGAL needs every point;
    // the axis-aligned path already has its whole answer in `aabb`, and on a large scene
    // this vector is the expensive part.
    std::vector<CgalPoint> points;
};

bool gatherBoxSubject(
    Document &doc, bool wholeScene, bool wantPoints, BoxSubject &subject, QString &error)
{
    subject.aabb.SetNull();

    const auto addLayer = [&](const Document::MeshEntry &entry, bool toWorld) {
        const VCGMesh &mesh = entry.mesh;
        int live = 0;
        for (const auto &v : mesh.vert) {
            if (v.IsD())
                continue;
            ++live;
            vcg::Point3f q = v.P();
            if (toWorld) {
                const QVector3D w = entry.transform.map(QVector3D(q[0], q[1], q[2]));
                q = vcg::Point3f(w.x(), w.y(), w.z());
            }
            subject.aabb.Add(q);
            if (wantPoints)
                subject.points.emplace_back(q[0], q[1], q[2]);
        }
        if (live > 0)
            ++subject.layerCount;
        subject.vertexCount += live;
    };

    if (wholeScene) {
        int reserve = 0;
        for (int i = 0; i < doc.meshCount(); ++i) {
            if (doc.mesh(i).visible)
                reserve += doc.mesh(i).mesh.VN();
        }
        if (wantPoints)
            subject.points.reserve(std::size_t(std::max(0, reserve)));
        for (int i = 0; i < doc.meshCount(); ++i) {
            const Document::MeshEntry &entry = doc.mesh(i);
            if (!entry.visible)
                continue;
            const int before = subject.layerCount;
            addLayer(entry, true);
            if (subject.layerCount > before)
                subject.contributors.push_back(i);
        }
        if (subject.layerCount == 0) {
            error = QObject::tr(
                "Create Scene Bounding Box needs at least one visible layer with vertices.");
            return false;
        }
        subject.name = QObject::tr("Scene");
        // World space, so the box keeps its place whatever the layers it was measured
        // from are moved to afterwards.
        subject.transform.setToIdentity();
        return true;
    }

    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount()) {
        error = QObject::tr("No current mesh selected.");
        return false;
    }
    const Document::MeshEntry &entry = doc.mesh(meshIndex);
    if (entry.mesh.VN() <= 0) {
        error = QObject::tr("Create Mesh Bounding Box requires a layer with vertices.");
        return false;
    }
    if (wantPoints) {
        subject.points.reserve(std::size_t(entry.mesh.VN()));
        addLayer(entry, false);
    } else {
        // This filter declares "BBox" preparation, so the layer's own box is current and
        // the axis-aligned answer is already sitting there: no pass over the vertices, which
        // is what lets the description call that alignment instant. The scene has no such
        // shortcut -- a rotated layer's world extent is not its local box transformed.
        subject.aabb = entry.mesh.bbox;
        subject.vertexCount = entry.mesh.VN();
        subject.layerCount = 1;
    }
    subject.name = entry.name;
    subject.transform = entry.transform;
    subject.sourceIndex = meshIndex;
    subject.contributors.push_back(meshIndex);
    return true;
}

// The bounding box of a layer, or of the whole scene, as a mesh of its own.
//
// Both alignments end up describing the same eight corners in the same order -- x fastest,
// then y, then z -- and that is exactly the order vcg::tri::Box lays its vertices out in.
// So the box is built once by vcglib and the oriented case only moves the corners
// afterwards: the faces, their winding and their faux edges all come from the same code
// that builds Create Hexahedron, and the new layer looks like any other box primitive.
MeshFilterRunResult runBoundingBox(const FilterParams &params, Document &doc, bool wholeScene)
{
    const QString alignment = params.getEnum(QStringLiteral("alignment"));
    const bool oriented = (alignment == QLatin1String("oriented"));
    // Only the single-layer filter declares this option; the scene has no one layer to turn.
    const bool rotateLayer = !wholeScene && (alignment == QLatin1String("oriented_rotate_layer"));

    BoxSubject subject;
    QString error;
    if (!gatherBoxSubject(doc, wholeScene, oriented || rotateLayer, subject, error))
        return fail(error);
    if ((oriented || rotateLayer) && subject.points.size() < 3) {
        return fail(QObject::tr(
            "An oriented bounding box needs at least three vertices; this has %1.")
                        .arg(subject.points.size()));
    }

    QStringList info;

    // Turning the layer rather than the box. CGAL's transformation is the map into the frame
    // where the tightest box is axis-aligned; putting it in the layer's matrix leaves the
    // vertices untouched and moves the object instead, which is the same picture a baked
    // rotation would give and is undoable without rewriting any geometry.
    QMatrix4x4 rotatedTransform = subject.transform;
    vcg::Box3f rotatedBox;
    if (rotateLayer) {
        Kernel::Aff_transformation_3 toAxes;
        CGAL::oriented_bounding_box(
            subject.points, toAxes, CGAL::parameters::random_seed(kOrientedBoxSeed));

        QMatrix4x4 rotation;  // identity, then the 3x4 CGAL carries
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 4; ++col)
                rotation(row, col) = float(toAxes.m(row, col));
        }
        rotatedTransform = subject.transform * rotation;

        // The box is axis-aligned in that rotated frame, so it is simply the bounds of the
        // turned points -- no corner bookkeeping, and no dependence on CGAL's corner order.
        rotatedBox.SetNull();
        for (const CgalPoint &q : subject.points) {
            const CgalPoint turned = toAxes.transform(q);
            rotatedBox.Add(VCGMesh::CoordType(
                float(turned.x()), float(turned.y()), float(turned.z())));
        }
    }

    VCGMesh output;
    vcg::tri::Box<VCGMesh>(output, rotateLayer ? rotatedBox : subject.aabb);

    if (oriented) {
        std::array<CgalPoint, 8> obb;
        CGAL::oriented_bounding_box(
            subject.points, obb, CGAL::parameters::random_seed(kOrientedBoxSeed));

        // CGAL numbers its corners for make_hexahedron; vcglib numbers them by which side
        // of each axis they lie on. This is that relabelling, nothing more.
        constexpr std::array<int, 8> kVcgFromCgal = { 0, 1, 3, 2, 6, 4, 5, 7 };
        std::array<VCGMesh::CoordType, 8> corners;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            corners[std::size_t(kVcgFromCgal[i])] = VCGMesh::CoordType(
                float(obb[i].x()), float(obb[i].y()), float(obb[i].z()));
        }

        // A reflection where a rotation was expected would leave every face wound inwards
        // and the box lit from the inside. Exchanging the two ends of each x edge restores
        // a right-handed frame without moving any of the eight points.
        const VCGMesh::CoordType ex = corners[1] - corners[0];
        const VCGMesh::CoordType ey = corners[2] - corners[0];
        const VCGMesh::CoordType ez = corners[4] - corners[0];
        if (((ex ^ ey) * ez) < 0.0f) {
            for (std::size_t i = 0; i < corners.size(); i += 2)
                std::swap(corners[i], corners[i + 1]);
        }

        std::size_t next = 0;
        for (auto &v : output.vert)
            v.P() = corners[next++];

        const float sides[3] = { ex.Norm(), ey.Norm(), ez.Norm() };
        info << QObject::tr("Oriented box: %1 x %2 x %3, volume %4.")
                    .arg(sides[0]).arg(sides[1]).arg(sides[2])
                    .arg(double(sides[0]) * double(sides[1]) * double(sides[2]));
    } else {
        const vcg::Box3f &measured = rotateLayer ? rotatedBox : subject.aabb;
        const vcg::Point3f diagonal = measured.max - measured.min;
        // After a rotation this is the tightest box, now sitting on the axes; without one
        // it is the plain axis-aligned box. Different meaning, same arithmetic.
        info << (rotateLayer
                     ? QObject::tr("Tightest box, put on the axes: %1 x %2 x %3, volume %4.")
                     : QObject::tr("Axis-aligned box: %1 x %2 x %3, volume %4."))
                    .arg(diagonal[0]).arg(diagonal[1]).arg(diagonal[2])
                    .arg(double(diagonal[0]) * double(diagonal[1]) * double(diagonal[2]));
    }

    if (wholeScene) {
        info << QObject::tr("Measured %1 visible layers, %2 vertices in world space.")
                    .arg(subject.layerCount)
                    .arg(subject.vertexCount);
    }

    vcg::tri::UpdateBounding<VCGMesh>::Box(output);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(output);

    const QString layerName = QObject::tr("%1 bounding box").arg(subject.name);
    const int ioMask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;
    const int newIndex = doc.addMesh(output, {}, ioMask);
    if (newIndex < 0)
        return fail(QObject::tr("Failed to add the %1 layer.").arg(layerName));

    // The box always takes the matrix of the frame it was measured in: the layer's own for
    // the first two alignments, the layer's own again for the third (its coordinates are
    // already in the turned frame, so handing it the turned matrix as well would rotate it
    // a second time and slide it off the object it is meant to hug), and identity for the
    // scene, whose points were gathered in world space to begin with.
    doc.setMeshTransform(newIndex, subject.transform);
    if (rotateLayer) {
        doc.setMeshTransform(
            subject.sourceIndex,
            rotatedTransform,
            QObject::tr("Turned '%1' onto the axes of its tightest bounding box")
                .arg(subject.name));
        info << QObject::tr("Stored the rotation in the layer's transformation.");
    }

    MeshFilterRunResult result = success(info, newIndex);
    result.sourceMeshIndices = subject.contributors;
    return result;
}

// Orient an unoriented normal field with a minimum spanning tree of the Riemannian graph
// (Hoppe et al.). This is the missing step between "Compute Point Cloud Normals", which
// gives normals with arbitrary sign, and the reconstructions that need them oriented —
// Screened Poisson, SSD, CGAL Poisson and the kinetic pipeline all require it.
MeshFilterRunResult runOrientNormals(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    Document::MeshEntry &entry = doc.mesh(meshIndex);
    VCGMesh &mesh = entry.mesh;
    if (mesh.VN() < 2)
        return fail(QObject::tr("Normal orientation needs at least 2 vertices."));

    const int neighbors = std::max(1, params.getInt(QStringLiteral("neighbors"), 18));
    const bool removeUnoriented = params.getBool(QStringLiteral("removeUnoriented"), false);

    std::vector<OrientedPoint> points = collectOrientedPoints(mesh);
    if (points.size() < 2)
        return fail(QObject::tr("Normal orientation needs at least 2 live vertices."));

    doc.beginFilterProgress(QObject::tr("Orient Point Cloud Normals"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(20, "Building the Riemannian graph...");

    std::size_t orientedCount = 0;
    try {
        // Returns the first point it could not orient; everything before it is oriented.
        auto unorientedBegin = CGAL::mst_orient_normals(
            points, unsigned(neighbors),
            CGAL::parameters::point_map(OrientedPointMap())
                .normal_map(OrientedNormalMap()));
        orientedCount = std::size_t(std::distance(points.begin(), unorientedBegin));

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(80, "Writing normals back...");

        // The range was reordered, so the tagged index is the only way home.
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (removeUnoriented && i >= orientedCount)
                continue;
            const CgalVector &n = std::get<1>(points[i]);
            const std::size_t vi = std::get<2>(points[i]);
            mesh.vert[vi].N() = vcg::Point3f(float(n.x()), float(n.y()), float(n.z()));
        }
        if (removeUnoriented && orientedCount < points.size()) {
            for (std::size_t i = orientedCount; i < points.size(); ++i)
                vcg::tri::Allocator<VCGMesh>::DeleteVertex(mesh, mesh.vert[std::get<2>(points[i])]);
        }
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL normal orientation failed: %1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    entry.ioMask |= Mask::IOM_VERTNORMAL;
    doc.markMeshGeometryChanged(
        meshIndex, QObject::tr("Oriented vertex normals of '%1'").arg(entry.name));
    doc.finishFilterProgress(true, QObject::tr("Oriented vertex normals."));

    const std::size_t failed = points.size() - orientedCount;
    QStringList info;
    info << QObject::tr("Oriented %1 of %2 normal(s).").arg(orientedCount).arg(points.size());
    if (failed > 0) {
        info << (removeUnoriented
                     ? QObject::tr("Removed %1 vertex(es) that could not be oriented.").arg(failed)
                     : QObject::tr("%1 normal(s) could not be oriented and were left as they "
                                   "were; they usually sit on disconnected components.")
                           .arg(failed));
    }
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages = info;
    return result;
}

// Poisson surface reconstruction, CGAL's implementation. It differs from the Screened
// Poisson filter in how the implicit function is meshed: Delaunay refinement rather than
// marching cubes, so the output is manifold with well-shaped triangles at the cost of
// speed. Requires oriented normals — run "Orient Point Cloud Normals" first.
MeshFilterRunResult runPoisson(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const VCGMesh &mesh = doc.mesh(meshIndex).mesh;
    if (mesh.VN() < 4)
        return fail(QObject::tr("Poisson reconstruction needs at least 4 vertices."));

    const double smAngle = params.getDouble(QStringLiteral("smAngle"), 20.0);
    const double smRadius = params.getDouble(QStringLiteral("smRadius"), 30.0);
    const double smDistance = params.getDouble(QStringLiteral("smDistance"), 0.375);
    const int spacingNeighbors = std::max(2, params.getInt(QStringLiteral("spacingNeighbors"), 6));
    const bool perturb = params.getBool(QStringLiteral("perturb"), false);

    std::vector<OrientedPoint> points = collectOrientedPoints(mesh);
    if (points.size() < 4)
        return fail(QObject::tr("Poisson reconstruction needs at least 4 live vertices."));

    // CGAL's surface mesher can fail to terminate on an exactly degenerate point set. An
    // analytic sphere is the case we hit: every point lies exactly on one sphere, so the
    // Delaunay triangulation is massively non-unique and the refinement never satisfies
    // its criteria -- it spins at 100% CPU allocating nothing, rather than running slowly.
    // A displacement of a millionth of the diagonal is enough to break it and is orders of
    // magnitude below any modelling tolerance. Deterministic, because a filter that moved
    // the input differently on every run would not be reproducible.
    if (perturb) {
        const double amount = 1e-6 * double(mesh.bbox.Diag());
        const auto dither = [](std::size_t index, unsigned axis) {
            std::uint32_t h = std::uint32_t(index) * 2654435761u + axis * 40503u;
            h ^= h >> 15;
            h *= 2246822519u;
            h ^= h >> 13;
            return double(h) / 2147483647.5 - 1.0;  // [-1, 1]
        };
        for (std::size_t i = 0; i < points.size(); ++i) {
            const CgalPoint &q = std::get<0>(points[i]);
            std::get<0>(points[i]) = CgalPoint(
                q.x() + amount * dither(i, 0),
                q.y() + amount * dither(i, 1),
                q.z() + amount * dither(i, 2));
        }
    }

    // A zero-length normal means the layer never had normals computed; Poisson would
    // return an unusable surface rather than fail, so say so plainly instead.
    std::size_t degenerateNormals = 0;
    for (const OrientedPoint &p : points) {
        if (std::get<1>(p).squared_length() < 1e-20)
            ++degenerateNormals;
    }
    if (degenerateNormals == points.size()) {
        return fail(QObject::tr(
            "Poisson reconstruction needs oriented normals, but this layer has none. Run "
            "'Compute Point Cloud Normals' and then 'Orient Point Cloud Normals' first."));
    }

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Poisson"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(10, "Estimating average spacing...");

    VCGMesh output;
    double spacing = 0.0;
    try {
        spacing = CGAL::compute_average_spacing<CGAL::Sequential_tag>(
            points, unsigned(spacingNeighbors),
            CGAL::parameters::point_map(OrientedPointMap()));
        if (!(spacing > 0.0))
            return fail(QObject::tr("Could not estimate the average point spacing."));

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(30, "Solving the Poisson equation...");

        CgalMesh reconstructed;
        const bool ok = CGAL::poisson_surface_reconstruction_delaunay(
            points.begin(), points.end(), OrientedPointMap(), OrientedNormalMap(),
            reconstructed, spacing, smAngle, smRadius, smDistance);
        if (!ok) {
            const QString message = QObject::tr(
                "CGAL Poisson reconstruction failed. The normals may be unoriented, or the "
                "sampling too sparse for the requested triangle size.");
            doc.finishFilterProgress(false, message);
            return fail(message);
        }

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(85, "Building output mesh...");
        QString error;
        if (!copyCgalMeshToVcg(reconstructed, output, error)) {
            doc.finishFilterProgress(false, error);
            return fail(error);
        }
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL Poisson reconstruction failed: %1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    QStringList info;
    info << QObject::tr("Input: %1 oriented points.").arg(points.size())
         << QObject::tr("Average spacing: %1").arg(QString::number(spacing, 'g', 6));
    if (perturb)
        info << QObject::tr("Input perturbed by up to %1 to break exact degeneracies.")
                    .arg(QString::number(1e-6 * double(mesh.bbox.Diag()), 'g', 3));
    if (degenerateNormals > 0)
        info << QObject::tr("%1 point(s) had a zero-length normal.").arg(degenerateNormals);
    return finishReconstruction(
        doc, output, QObject::tr("Poisson"),
        QObject::tr("Poisson reconstruction produced no faces."), info);
}

// Kinetic surface reconstruction: detect planar shapes, regularize them, partition space
// kinetically into convex volumes, then label volumes inside/outside with a min-cut. The
// result is piecewise planar by construction, which suits buildings and other man-made
// shapes far better than a smooth reconstruction. Requires oriented normals.
MeshFilterRunResult runKinetic(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const VCGMesh &mesh = doc.mesh(meshIndex).mesh;
    if (mesh.VN() < 4)
        return fail(QObject::tr("Kinetic reconstruction needs at least 4 vertices."));

    const int kNeighbors = std::max(3, params.getInt(QStringLiteral("kNeighbors"), 12));
    const double maxDistance = params.getDouble(QStringLiteral("maximumDistance"), 0.0);
    const double maxAngle = params.getDouble(QStringLiteral("maximumAngle"), 15.0);
    const int minRegionSize = std::max(3, params.getInt(QStringLiteral("minimumRegionSize"), 50));
    const int intersections = std::clamp(params.getInt(QStringLiteral("intersections"), 1), 1, 3);
    const double lambda = params.getDouble(QStringLiteral("lambda"), 0.5);
    if (!std::isfinite(maxDistance) || maxDistance <= 0.0)
        return fail(QObject::tr("Maximum distance must be a finite value larger than zero."));
    if (!std::isfinite(lambda) || lambda < 0.0 || lambda >= 1.0)
        return fail(QObject::tr("Lambda must be in the range [0, 1)."));

    std::vector<OrientedPoint> points = collectOrientedPoints(mesh);
    if (points.size() < 4)
        return fail(QObject::tr("Kinetic reconstruction needs at least 4 live vertices."));

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Kinetic Partition"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(10, "Detecting planar shapes...");

    // Unlike the other CGAL entry points here, the kinetic pipeline deduces its kernel
    // from the range type itself (Least_squares_plane_fit_region_for_point_set<Range>),
    // so a tuple range with property maps does not compile — it needs a Point_set_3.
    CgalPointSet pointSet;
    pointSet.add_normal_map();
    pointSet.reserve(points.size());
    for (const OrientedPoint &p : points)
        pointSet.insert(std::get<0>(p), std::get<1>(p));

    VCGMesh output;
    std::size_t polygonCount = 0;
    std::size_t planeCount = 0;
    try {
        using Kinetic = CGAL::Kinetic_surface_reconstruction_3<
            Kernel, CgalPointSet, CgalPointSet::Point_map, CgalPointSet::Vector_map>;

        Kinetic kinetic(
            pointSet,
            CGAL::parameters::point_map(pointSet.point_map())
                .normal_map(pointSet.normal_map()));

        // Run the three stages separately rather than via detection_and_partition(), so
        // that a run which finds no planes can say so instead of silently producing an
        // empty mesh — with these parameters that is by far the most common outcome.
        const auto detectionParams =
            CGAL::parameters::maximum_distance(maxDistance)
                .maximum_angle(maxAngle)
                .k_neighbors(std::size_t(kNeighbors))
                .minimum_region_size(std::size_t(minRegionSize));
        planeCount = kinetic.detect_planar_shapes(detectionParams);
        if (planeCount == 0) {
            const QString message = QObject::tr(
                "No planar regions were detected, so there is nothing to reconstruct. "
                "Increase Maximum Distance to the noise scale of the data, lower "
                "Minimum Region Size, or widen Maximum Angle.");
            doc.finishFilterProgress(false, message);
            return fail(message);
        }

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(40, "Partitioning space kinetically...");
        kinetic.initialize_partition(detectionParams);
        kinetic.partition(std::size_t(intersections));

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(70, "Labelling volumes with a min-cut...");

        // An empty external_nodes map leaves every bounding-box side to the min-cut,
        // which is what we want: nothing here knows which side is "the ground".
        // An empty external_nodes map leaves every bounding-box side to the min-cut,
        // which is what we want: nothing here knows which side is "the ground".
        std::map<typename Kinetic::KSP::Face_support, bool> externalNodes;
        std::vector<CgalPoint> vertices;
        std::vector<std::vector<std::size_t>> polygons;
        kinetic.reconstruct(
            lambda, externalNodes, std::back_inserter(vertices), std::back_inserter(polygons));
        polygonCount = polygons.size();

        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(90, "Building output mesh...");

        // The partition emits convex polygons, so fan-triangulate them. (CGAL also has a
        // reconstructed_model_trilist() that would do this and drop bounding-box faces,
        // but in this version it is private and does not compile.)
        std::vector<Triangle> facets;
        for (const std::vector<std::size_t> &poly : polygons) {
            for (std::size_t k = 2; k < poly.size(); ++k)
                facets.push_back({ poly[0], poly[k - 1], poly[k] });
        }
        buildIndexedMesh(vertices, facets, output);
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL kinetic reconstruction failed: %1")
                                    .arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    QStringList info;
    info << QObject::tr("Input: %1 oriented points.").arg(points.size())
         << QObject::tr("Detected %1 planar region(s).").arg(planeCount)
         << QObject::tr("Reconstructed %1 planar polygon(s).").arg(polygonCount);
    return finishReconstruction(
        doc, output, QObject::tr("Kinetic"),
        QObject::tr("Kinetic reconstruction produced no faces. Try a larger maximum "
                    "distance, or a smaller minimum region size, so that planes are found."),
        info);
}

// ---- Point Set Processing (its design and measurements: docs/design/history/cgal_point_set_processing.md) ----

using Concurrency = CGAL::Parallel_if_available_tag;

// CGAL's own `callback` named parameter is not used. Under Parallel_tag it is called only from a
// polling thread of CGAL's (Callback_wrapper), and the document's progress belongs to the thread
// running the filter; and in CGAL 6.2 the functions keep it as a reference to the temporary that
// get_parameter returns by value (jet_estimate_normals.h:209), which the polling thread then read
// after it was gone: a crash on the first call. Progress is reported between stages instead, on
// the filter's thread, which is also where a cancel is seen.
using Progress = std::function<bool(int, const char *)>;

// Whether a vertex's normal can orient a new one: the layer has normals, and this one is not null.
bool usableNormal(const Document::MeshEntry &entry, const VCGVertex &v)
{
    return (entry.ioMask & Mask::IOM_VERTNORMAL) && v.cN().SquaredNorm() > 0;
}

// Writes the points' normals back, by their tagged index. CGAL's normals are unoriented: each is
// flipped to agree with the vertex's normal when there was one, and the count of the vertices that
// had none is returned, so the caller can say they need orienting.
std::size_t writeNormals(Document::MeshEntry &entry, const std::vector<OrientedPoint> &points)
{
    std::size_t unoriented = 0;
    for (const OrientedPoint &p : points) {
        VCGVertex &v = entry.mesh.vert[std::get<2>(p)];
        const CgalVector &n = std::get<1>(p);
        vcg::Point3f normal(float(n.x()), float(n.y()), float(n.z()));
        if (usableNormal(entry, v)) {
            if (normal * v.cN() < 0)
                normal = -normal;
        } else {
            ++unoriented;
        }
        v.N() = normal;
    }
    entry.ioMask |= Mask::IOM_VERTNORMAL;
    return unoriented;
}

void writePositions(VCGMesh &mesh, const std::vector<OrientedPoint> &points)
{
    for (const OrientedPoint &p : points) {
        const CgalPoint &q = std::get<0>(p);
        mesh.vert[std::get<2>(p)].P() = vcg::Point3f(float(q.x()), float(q.y()), float(q.z()));
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    if (mesh.FN() > 0)
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
}

QString unorientedNote(std::size_t unoriented)
{
    return QObject::tr("%1 normal(s) had no previous normal to agree with and point either way: run Orient Point "
                       "Cloud Normals.").arg(unoriented);
}

// One body for the six filters: the current layer's live vertices as tagged points, `work` run on
// them with a progress that returns false once canceled, the result written back by `finish`.
MeshFilterRunResult runPointSet(Document &doc, const QString &title, const char *message, std::size_t minimum,
                                const std::function<QString(std::vector<OrientedPoint> &, const Progress &)> &work,
                                const std::function<MeshFilterRunResult(Document::MeshEntry &, int,
                                                                        std::vector<OrientedPoint> &)> &finish)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    std::vector<OrientedPoint> points = collectOrientedPoints(entry.mesh);
    if (points.size() < minimum)
        return fail(QObject::tr("'%1' has %2 vertices; this filter needs at least %3.")
                        .arg(entry.name).arg(points.size()).arg(minimum));
    doc.beginFilterProgress(title);
    vcg::CallBackPos *cb = doc.progressCallback();
    bool canceled = false;
    const Progress progress = [cb, &canceled](int percent, const char *what) {
        canceled = canceled || (cb && !cb(percent, what));
        return !canceled;
    };
    QString error;
    try {
        progress(5, message);
        error = work(points, progress);
    } catch (const std::exception &e) {
        error = QObject::tr("CGAL failed: %1").arg(QString::fromLocal8Bit(e.what()));
    }
    if (error.isEmpty() && canceled)
        error = QObject::tr("Operation canceled.");
    if (!error.isEmpty()) {
        doc.finishFilterProgress(false, error);
        return fail(error);
    }
    MeshFilterRunResult result = finish(entry, meshIndex, points);
    doc.finishFilterProgress(result.success, result.success ? title : result.errorMessage);
    return result;
}

MeshFilterRunResult runJetSmooth(const FilterParams &params, Document &doc)
{
    const unsigned int k = unsigned(std::max(2, params.getInt(QStringLiteral("neighbors"))));
    const unsigned int degree = unsigned(std::max(1, params.getInt(QStringLiteral("degree"))));
    return runPointSet(doc, QObject::tr("Smooth Point Cloud by Jet Fitting"), "Smoothing by jet fitting", k + 1,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            CGAL::jet_smooth_point_set<Concurrency>(points, k,
                CGAL::parameters::point_map(OrientedPointMap()).degree_fitting(degree).degree_monge(degree));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            writePositions(entry.mesh, points);
            doc.markMeshGeometryChanged(meshIndex, QObject::tr("Smoothed '%1' by jet fitting").arg(entry.name));
            return success({ QObject::tr("Projected %1 points on jets fitted to their %2 nearest neighbors.")
                                 .arg(points.size()).arg(k) }, -1);
        });
}

MeshFilterRunResult runBilateralSmooth(const FilterParams &params, Document &doc)
{
    const unsigned int k = unsigned(std::max(2, params.getInt(QStringLiteral("neighbors"))));
    const double sharpness = params.getDouble(QStringLiteral("sharpnessAngle"));
    const int iterations = std::max(1, params.getInt(QStringLiteral("iterations")));
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex >= 0 && meshIndex < doc.meshCount()) {
        const Document::MeshEntry &entry = doc.mesh(meshIndex);
        if (!(entry.ioMask & Mask::IOM_VERTNORMAL))
            return fail(QObject::tr("'%1' has no normals: bilateral smoothing needs them. Compute and orient them first.")
                            .arg(entry.name));
    }
    double movement = 0;
    return runPointSet(doc, QObject::tr("Smooth Point Cloud by Bilateral Projection"), "Smoothing by bilateral projection", k + 1,
        [&](std::vector<OrientedPoint> &points, const Progress &progress) {
            for (int i = 0; i < iterations && progress(5 + 90 * i / iterations, "Smoothing by bilateral projection"); ++i)
                movement = CGAL::bilateral_smooth_point_set<Concurrency>(points, k,
                    CGAL::parameters::point_map(OrientedPointMap()).normal_map(OrientedNormalMap()).sharpness_angle(sharpness));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            writePositions(entry.mesh, points);
            if (entry.mesh.FN() == 0)
                writeNormals(entry, points);
            doc.markMeshGeometryChanged(meshIndex, QObject::tr("Smoothed '%1' by bilateral projection").arg(entry.name));
            return success({ QObject::tr("Projected %1 points over %2 iteration(s); the last moved them by %3 on average.")
                                 .arg(points.size()).arg(iterations).arg(movement, 0, 'g', 3) }, -1);
        });
}

MeshFilterRunResult normalsResult(Document &doc, Document::MeshEntry &entry, int meshIndex,
                                  std::vector<OrientedPoint> &points, const QString &how)
{
    const std::size_t unoriented = writeNormals(entry, points);
    doc.markMeshGeometryChanged(meshIndex, QObject::tr("Computed the normals of '%1' %2").arg(entry.name, how));
    QStringList info { QObject::tr("Computed %1 normals %2.").arg(points.size()).arg(how) };
    if (unoriented > 0)
        info << unorientedNote(unoriented);
    return success(info, -1);
}

MeshFilterRunResult runJetNormals(const FilterParams &params, Document &doc)
{
    const unsigned int k = unsigned(std::max(2, params.getInt(QStringLiteral("neighbors"))));
    const unsigned int degree = unsigned(std::max(1, params.getInt(QStringLiteral("degree"))));
    return runPointSet(doc, QObject::tr("Compute Point Cloud Normals by Jet Fitting"), "Estimating normals by jet fitting", k + 1,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            CGAL::jet_estimate_normals<Concurrency>(points, k,
                CGAL::parameters::point_map(OrientedPointMap()).normal_map(OrientedNormalMap()).degree_fitting(degree));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            return normalsResult(doc, entry, meshIndex, points, QObject::tr("by jet fitting"));
        });
}

MeshFilterRunResult runVcmNormals(const FilterParams &params, Document &doc)
{
    const double offset = params.getDouble(QStringLiteral("offsetRadius"));
    const double convolution = params.getDouble(QStringLiteral("convolutionRadius"));
    if (!(offset > 0) || !(convolution > 0))
        return fail(QObject::tr("The offset and convolution radii must be positive."));
    return runPointSet(doc, QObject::tr("Compute Point Cloud Normals by Voronoi Covariance"), "Estimating normals by Voronoi covariance", 4,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            CGAL::vcm_estimate_normals(points, offset, convolution,
                CGAL::parameters::point_map(OrientedPointMap()).normal_map(OrientedNormalMap()));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            return normalsResult(doc, entry, meshIndex, points, QObject::tr("by Voronoi covariance"));
        });
}

MeshFilterRunResult runVcmEdges(const FilterParams &params, Document &doc)
{
    const double offset = params.getDouble(QStringLiteral("offsetRadius"));
    const double convolution = params.getDouble(QStringLiteral("convolutionRadius"));
    // vcm_is_on_feature_edge selects a point when the edge's external angle a satisfies
    // a >= 2 / sqrt(3) * sqrt(threshold) (vcm_estimate_edges.h), so the threshold for an angle is
    // 3/4 a^2, a in radians: CGAL's example threshold 0.16 is 26.5 degrees.
    const double angle = params.getDouble(QStringLiteral("minimumAngle")) * M_PI / 180;
    const double threshold = 0.75 * angle * angle;
    if (!(offset > 0) || !(convolution > 0))
        return fail(QObject::tr("The offset and convolution radii must be positive."));
    std::vector<std::array<double, 6>> covariance;
    return runPointSet(doc, QObject::tr("Select Point Cloud Feature Edges by Voronoi Covariance"), "Computing the Voronoi covariance", 4,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            CGAL::compute_vcm(points, covariance, offset, convolution, CGAL::parameters::point_map(OrientedPointMap()));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            std::size_t selected = 0;
            for (VCGVertex &v : entry.mesh.vert)
                v.ClearS();
            for (std::size_t i = 0; i < points.size(); ++i)
                if (CGAL::vcm_is_on_feature_edge(covariance[i], threshold)) {
                    entry.mesh.vert[std::get<2>(points[i])].SetS();
                    ++selected;
                }
            doc.markMeshSelectionChanged(meshIndex, QObject::tr("Selected the feature edges of '%1'").arg(entry.name));
            MeshFilterRunResult result = success({ QObject::tr("Selected %1 of %2 points on edges sharper than %3 degrees.")
                                                       .arg(selected).arg(points.size())
                                                       .arg(params.getDouble(QStringLiteral("minimumAngle"))) }, -1);
            result.outputValues["selected"] = qlonglong(selected);
            return result;
        });
}

MeshFilterRunResult runWlop(const FilterParams &params, Document &doc)
{
    const double percentage = params.getDouble(QStringLiteral("percentage"));
    const double radius = params.getDouble(QStringLiteral("neighborRadius"));
    const int iterations = std::max(1, params.getInt(QStringLiteral("iterations")));
    const bool uniform = params.getBool(QStringLiteral("uniformSampling"));
    if (!(radius > 0))
        return fail(QObject::tr("The neighbor radius must be positive."));
    std::vector<CgalPoint> output;
    return runPointSet(doc, QObject::tr("Sample Point Cloud by WLOP"), "Simplifying and regularizing (WLOP)", 4,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            CGAL::wlop_simplify_and_regularize_point_set<Concurrency>(points, std::back_inserter(output),
                CGAL::parameters::point_map(OrientedPointMap()).select_percentage(percentage).neighbor_radius(radius)
                    .number_of_iterations(unsigned(iterations)).require_uniform_sampling(uniform));
            return output.empty() ? QObject::tr("WLOP produced no points.") : QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            const QString source = entry.name; // `entry` may move once the document grows
            VCGMesh sampled;
            vcg::tri::Allocator<VCGMesh>::AddVertices(sampled, output.size());
            for (std::size_t i = 0; i < output.size(); ++i)
                sampled.vert[i].P() = vcg::Point3f(float(output[i].x()), float(output[i].y()), float(output[i].z()));
            vcg::tri::UpdateBounding<VCGMesh>::Box(sampled);
            const int index = doc.addMesh(sampled, QString(), Mask::IOM_VERTCOORD);
            if (index < 0)
                return fail(QObject::tr("Failed to add the sampled points to the document."));
            doc.setMeshTransform(index, doc.meshTransform(meshIndex), QString()); // the points are in the source's frame
            MeshFilterRunResult result = success({ QObject::tr("Sampled %1 points from the %2 of '%3'.")
                                                       .arg(output.size()).arg(points.size()).arg(source) }, index);
            result.sourceMeshIndices.push_back(meshIndex);
            return result;
        });
}

// A new layer holding the vertices of layer `source` whose indices `kept` lists (indices into its
// vertex vector), with every attribute and scalar name they had: the layer is duplicated and the
// other vertices, and any faces, deleted. For the filters that thin a cloud to a subset of its points.
int subsetLayer(Document &doc, int source, const std::vector<std::size_t> &kept)
{
    std::vector<int> rank(doc.mesh(source).mesh.vert.size(), -1); // live order, as the copy has them
    int live = 0;
    for (std::size_t i = 0; i < rank.size(); ++i)
        if (!doc.mesh(source).mesh.vert[i].IsD())
            rank[i] = live++;
    std::vector<char> keep(std::size_t(live), 0);
    for (std::size_t i : kept)
        if (rank[i] >= 0)
            keep[std::size_t(rank[i])] = 1;
    const int index = doc.duplicateMesh(source);
    if (index < 0)
        return -1;
    VCGMesh &mesh = doc.mesh(index).mesh;
    for (VCGFace &f : mesh.face)
        if (!f.IsD())
            vcg::tri::Allocator<VCGMesh>::DeleteFace(mesh, f);
    for (std::size_t i = 0; i < mesh.vert.size(); ++i)
        if (!keep[i])
            vcg::tri::Allocator<VCGMesh>::DeleteVertex(mesh, mesh.vert[i]);
    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(mesh);
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    doc.markMeshGeometryChanged(index, QString());
    return index;
}

MeshFilterRunResult subsetResult(Document &doc, int source, const std::vector<std::size_t> &kept, std::size_t from,
                                 const QString &how)
{
    const int index = subsetLayer(doc, source, kept);
    if (index < 0)
        return fail(QObject::tr("Failed to add the simplified points to the document."));
    MeshFilterRunResult result = success({ QObject::tr("Kept %1 of %2 points %3.").arg(kept.size()).arg(from).arg(how) }, index);
    result.sourceMeshIndices.push_back(source);
    result.outputValues["points"] = qlonglong(kept.size());
    return result;
}

MeshFilterRunResult runHierarchy(const FilterParams &params, Document &doc)
{
    const unsigned int size = unsigned(std::max(1, params.getInt(QStringLiteral("clusterSize"))));
    const double variation = params.getDouble(QStringLiteral("maximumVariation"));
    std::vector<std::size_t> kept;
    return runPointSet(doc, QObject::tr("Simplify Point Cloud by Hierarchy Clustering"), "Simplifying by hierarchy clustering", 2,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            const auto removed = CGAL::hierarchy_simplify_point_set(points,
                CGAL::parameters::point_map(OrientedPointMap()).size(size).maximum_variation(variation));
            for (auto it = points.begin(); it != removed; ++it)
                kept.push_back(std::get<2>(*it));
            return QString();
        },
        [&](Document::MeshEntry &, int meshIndex, std::vector<OrientedPoint> &points) {
            return subsetResult(doc, meshIndex, kept, points.size(), QObject::tr("by hierarchy clustering"));
        });
}

MeshFilterRunResult runGrid(const FilterParams &params, Document &doc)
{
    const double cell = params.getDouble(QStringLiteral("cellSize"));
    const unsigned int minimum = unsigned(std::max(1, params.getInt(QStringLiteral("minPointsPerCell"))));
    if (!(cell > 0))
        return fail(QObject::tr("The cell size must be positive."));
    std::vector<std::size_t> kept;
    return runPointSet(doc, QObject::tr("Simplify Point Cloud by Grid"), "Simplifying by grid", 1,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            const auto removed = CGAL::grid_simplify_point_set(points, cell,
                CGAL::parameters::point_map(OrientedPointMap()).min_points_per_cell(minimum));
            for (auto it = points.begin(); it != removed; ++it)
                kept.push_back(std::get<2>(*it));
            return kept.empty() ? QObject::tr("No cell holds %1 points: nothing would be kept.").arg(minimum) : QString();
        },
        [&](Document::MeshEntry &, int meshIndex, std::vector<OrientedPoint> &points) {
            return subsetResult(doc, meshIndex, kept, points.size(), QObject::tr("on a grid of cells %1 wide").arg(cell, 0, 'g', 4));
        });
}

MeshFilterRunResult runPoissonElimination(const FilterParams &params, Document &doc)
{
    const double percentage = params.getDouble(QStringLiteral("percentage"));
    std::vector<std::size_t> kept;
    return runPointSet(doc, QObject::tr("Sample Point Cloud by Poisson Elimination"), "Eliminating samples", 2,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            const std::size_t target = std::max<std::size_t>(1, std::size_t(std::llround(points.size() * percentage / 100)));
            if (target >= points.size())
                return QObject::tr("The percentage keeps every point.");
            // poisson_eliminate outputs the kept positions, which are the input's own: they are
            // matched back to their points exactly, so that each keeps its attributes.
            std::vector<CgalPoint> out;
            CGAL::poisson_eliminate(points, target, std::back_inserter(out),
                CGAL::parameters::point_map(OrientedPointMap()).dimension(2));
            std::map<std::tuple<double, double, double>, std::size_t> index;
            for (const OrientedPoint &p : points)
                index.emplace(std::make_tuple(std::get<0>(p).x(), std::get<0>(p).y(), std::get<0>(p).z()), std::get<2>(p));
            for (const CgalPoint &q : out) {
                const auto it = index.find(std::make_tuple(q.x(), q.y(), q.z()));
                if (it != index.end())
                    kept.push_back(it->second);
            }
            return QString();
        },
        [&](Document::MeshEntry &, int meshIndex, std::vector<OrientedPoint> &points) {
            return subsetResult(doc, meshIndex, kept, points.size(), QObject::tr("by Poisson elimination"));
        });
}

MeshFilterRunResult runOutliers(const FilterParams &params, Document &doc)
{
    const unsigned int k = unsigned(std::max(2, params.getInt(QStringLiteral("neighbors"))));
    const double percent = params.getDouble(QStringLiteral("maxPercentage"));
    const double distance = params.getDouble(QStringLiteral("distanceThreshold"));
    std::size_t selected = 0;
    return runPointSet(doc, QObject::tr("Select Point Cloud Outliers by Neighbor Distance"), "Ranking points by neighbor distance", k + 1,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            const auto removed = CGAL::remove_outliers<Concurrency>(points, k,
                CGAL::parameters::point_map(OrientedPointMap()).threshold_percent(percent).threshold_distance(distance));
            selected = std::size_t(std::distance(removed, points.end()));
            std::rotate(points.begin(), removed, points.end()); // the outliers first
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            for (VCGVertex &v : entry.mesh.vert)
                v.ClearS();
            for (std::size_t i = 0; i < selected; ++i)
                entry.mesh.vert[std::get<2>(points[i])].SetS();
            doc.markMeshSelectionChanged(meshIndex, QObject::tr("Selected the outliers of '%1'").arg(entry.name));
            MeshFilterRunResult result = success({ QObject::tr("Selected %1 of %2 points as outliers.").arg(selected).arg(points.size()) }, -1);
            result.outputValues["selected"] = qlonglong(selected);
            return result;
        });
}

// cluster_point_set writes the clusters through const points, so they live outside them: in a
// vector, at each point's index.
using Indexed = std::tuple<CgalPoint, std::size_t>;
struct ClusterMap
{
    using key_type = Indexed;
    using value_type = int;
    using reference = int;
    using category = boost::read_write_property_map_tag;
    std::vector<int> *clusters;
    friend int get(const ClusterMap &m, const Indexed &p) { return (*m.clusters)[std::get<1>(p)]; }
    friend void put(const ClusterMap &m, const Indexed &p, int c) { (*m.clusters)[std::get<1>(p)] = c; }
};

MeshFilterRunResult runClusters(const FilterParams &params, Document &doc)
{
    const double radius = params.getDouble(QStringLiteral("neighborRadius"));
    if (!(radius > 0))
        return fail(QObject::tr("The neighbor radius must be positive."));
    std::vector<int> cluster;
    std::size_t count = 0;
    return runPointSet(doc, QObject::tr("Compute Point Cloud Clusters"), "Clustering", 1,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            cluster.assign(points.size(), -1);
            std::vector<Indexed> indexed;
            indexed.reserve(points.size());
            for (std::size_t i = 0; i < points.size(); ++i)
                indexed.emplace_back(std::get<0>(points[i]), i);
            count = CGAL::cluster_point_set(indexed, ClusterMap { &cluster },
                CGAL::parameters::point_map(CGAL::Nth_of_tuple_property_map<0, Indexed>()).neighbor_radius(radius));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            for (std::size_t i = 0; i < points.size(); ++i)
                entry.mesh.vert[std::get<2>(points[i])].Q() = float(cluster[i]);
            entry.ioMask |= Mask::IOM_VERTQUALITY;
            doc.markMeshGeometryChanged(meshIndex, QObject::tr("Clustered '%1'").arg(entry.name));
            MeshFilterRunResult result = success({ QObject::tr("Found %1 cluster(s) of points closer than %2, numbered from 0 in "
                                                               "the scalar `cluster`.").arg(count).arg(radius, 0, 'g', 4) }, -1);
            result.visualizationHints.push_back({ meshIndex, MeshFilterVisualizationAttribute::VertexQuality });
            result.outputValues["clusters"] = qlonglong(count);
            return result;
        });
}

MeshFilterRunResult runRefine(const FilterParams &params, Document &doc)
{
    const double factor = params.getDouble(QStringLiteral("sizeFactor"));
    const double sharpness = params.getDouble(QStringLiteral("sharpnessAngle"));
    const double sensitivity = params.getDouble(QStringLiteral("edgeSensitivity"));
    const double radius = params.getDouble(QStringLiteral("neighborRadius"));
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex >= 0 && meshIndex < doc.meshCount() && !(doc.mesh(meshIndex).ioMask & Mask::IOM_VERTNORMAL))
        return fail(QObject::tr("'%1' has no normals: refinement needs them. Compute and orient them first.")
                        .arg(doc.mesh(meshIndex).name));
    if (!(factor > 1))
        return fail(QObject::tr("The size factor must be above 1: the cloud only grows."));
    std::vector<std::pair<CgalPoint, CgalVector>> added;
    return runPointSet(doc, QObject::tr("Refine Point Cloud near Edges"), "Refining near edges", 4,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            CGAL::edge_aware_upsample_point_set<Concurrency>(points, std::back_inserter(added),
                CGAL::parameters::point_map(OrientedPointMap()).normal_map(OrientedNormalMap())
                    .sharpness_angle(sharpness).edge_sensitivity(sensitivity).neighbor_radius(radius)
                    .number_of_output_points(std::size_t(std::llround(points.size() * factor))));
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            // The new points take every other component (color, scalar, ...) from the nearest input point.
            std::vector<vcg::Point3f> input;
            input.reserve(points.size());
            for (const OrientedPoint &p : points)
                input.emplace_back(float(std::get<0>(p).x()), float(std::get<0>(p).y()), float(std::get<0>(p).z()));
            vcg::ConstDataWrapper<vcg::Point3f> wrapper(input.data(), input.size(), sizeof(vcg::Point3f));
            vcg::KdTree<float> tree(wrapper);
            std::vector<std::size_t> nearest(added.size());
            for (std::size_t i = 0; i < added.size(); ++i) {
                unsigned int index = 0;
                float distance = 0;
                const CgalPoint &q = added[i].first;
                tree.doQueryClosest(vcg::Point3f(float(q.x()), float(q.y()), float(q.z())), index, distance);
                nearest[i] = std::get<2>(points[index]);
            }
            VCGMesh &mesh = entry.mesh;
            auto first = vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, added.size());
            const std::size_t base = std::size_t(first - mesh.vert.begin());
            for (std::size_t i = 0; i < added.size(); ++i) {
                VCGVertex &v = mesh.vert[base + i];
                v.ImportData(mesh.vert[nearest[i]]);
                const CgalPoint &q = added[i].first;
                const CgalVector &n = added[i].second;
                v.P() = vcg::Point3f(float(q.x()), float(q.y()), float(q.z()));
                v.N() = vcg::Point3f(float(n.x()), float(n.y()), float(n.z()));
                v.ClearS();
            }
            vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
            doc.markMeshGeometryChanged(meshIndex, QObject::tr("Refined '%1' near its edges").arg(entry.name));
            MeshFilterRunResult result = success({ QObject::tr("Added %1 points to the %2 of '%3'.")
                                                       .arg(added.size()).arg(points.size()).arg(entry.name) }, -1);
            result.outputValues["added"] = qlonglong(added.size());
            return result;
        });
}

MeshFilterRunResult runScanlines(const FilterParams &, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    if (!(entry.ioMask & Mask::IOM_VERTNORMAL))
        return fail(QObject::tr("'%1' has no normals to orient: compute them first.").arg(entry.name));
    // The acquisition order is the vertex order, which a LAS layer has from its file. The scan
    // angle is the scalar `scan_angle`, current or stored, and the scanlines are the runs of the
    // `scan_direction` attribute; CGAL uses whichever of the two the layer has.
    MeshScalars::VertexField angle = MeshScalars::vertexField(entry.mesh, MeshScalars::currentName(entry, MeshScalars::Element::Vertex),
                                                              QStringLiteral("scan_angle"));
    auto direction = vcg::tri::Allocator<VCGMesh>::FindPerVertexAttribute<int>(entry.mesh, "scan_direction");
    const bool hasDirection = vcg::tri::Allocator<VCGMesh>::IsValidHandle(entry.mesh, direction);
    using Sample = std::tuple<CgalPoint, CgalVector, std::size_t, double, int>; // point, normal, vertex, angle, line
    std::vector<Sample> samples;
    for (std::size_t i = 0; i < entry.mesh.vert.size(); ++i) {
        VCGVertex &v = entry.mesh.vert[i];
        if (!v.IsD())
            samples.emplace_back(CgalPoint(v.cP()[0], v.cP()[1], v.cP()[2]), CgalVector(v.cN()[0], v.cN()[1], v.cN()[2]), i,
                                 angle.present ? double(angle(v)) : 0.0, hasDirection ? direction[v] : 0);
    }
    if (samples.size() < 3)
        return fail(QObject::tr("'%1' has too few points.").arg(entry.name));
    doc.beginFilterProgress(QObject::tr("Orient Point Cloud Normals by Scanlines"));
    try {
        const auto np = CGAL::parameters::point_map(CGAL::Nth_of_tuple_property_map<0, Sample>())
                            .normal_map(CGAL::Nth_of_tuple_property_map<1, Sample>());
        const CGAL::Nth_of_tuple_property_map<3, Sample> angles;
        const CGAL::Nth_of_tuple_property_map<4, Sample> lines;
        if (angle.present && hasDirection)
            CGAL::scanline_orient_normals(samples, np.scan_angle_map(angles).scanline_id_map(lines));
        else if (angle.present)
            CGAL::scanline_orient_normals(samples, np.scan_angle_map(angles));
        else if (hasDirection)
            CGAL::scanline_orient_normals(samples, np.scanline_id_map(lines));
        else
            CGAL::scanline_orient_normals(samples, np);
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL failed: %1").arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }
    for (const Sample &s : samples) {
        const CgalVector &n = std::get<1>(s);
        entry.mesh.vert[std::get<2>(s)].N() = vcg::Point3f(float(n.x()), float(n.y()), float(n.z()));
    }
    doc.markMeshGeometryChanged(meshIndex, QObject::tr("Oriented the normals of '%1' by scanlines").arg(entry.name));
    doc.finishFilterProgress(true, QObject::tr("Oriented normals."));
    QStringList info { QObject::tr("Oriented %1 normals of '%2' by scanlines, from %3.").arg(samples.size()).arg(entry.name,
        angle.present && hasDirection ? QObject::tr("the scan angle and the scan direction")
        : angle.present ? QObject::tr("the scan angle")
        : hasDirection ? QObject::tr("the scan direction")
                       : QObject::tr("the point order alone (no scan_angle scalar nor scan_direction attribute)")) };
    return success(info, -1);
}

// Efficient RANSAC (Schnabel, Wahl and Klein) for planes: each point's plane, numbered from 0, or -1
// for none, as the scalar `plane`. RANSAC draws from CGAL's default generator, which is seeded from
// the filter's randomSeed so that a run can be repeated.
MeshFilterRunResult runPlanes(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex >= 0 && meshIndex < doc.meshCount() && !(doc.mesh(meshIndex).ioMask & Mask::IOM_VERTNORMAL))
        return fail(QObject::tr("'%1' has no normals: plane detection needs them, oriented or not. Compute them first.")
                        .arg(doc.mesh(meshIndex).name));
    const double distance = params.getDouble(QStringLiteral("distance"));
    const double connection = params.getDouble(QStringLiteral("connectionDistance"));
    const double minimumShare = params.getDouble(QStringLiteral("minimumPercentage"));
    const double angle = params.getDouble(QStringLiteral("maximumAngle"));
    const unsigned int seed = params.getRandomSeed().value;
    if (!(distance > 0) || !(connection > 0))
        return fail(QObject::tr("The distances must be positive."));
    std::vector<int> plane;
    std::size_t planes = 0;
    return runPointSet(doc, QObject::tr("Compute Point Cloud Planes by Efficient RANSAC"), "Detecting planes", 3,
        [&](std::vector<OrientedPoint> &points, const Progress &) {
            using Traits = CGAL::Shape_detection::Efficient_RANSAC_traits<Kernel, std::vector<OrientedPoint>,
                                                                          OrientedPointMap, OrientedNormalMap>;
            using Ransac = CGAL::Shape_detection::Efficient_RANSAC<Traits>;
            CGAL::get_default_random() = CGAL::Random(seed);
            Ransac ransac;
            ransac.set_input(points);
            ransac.template add_shape_factory<CGAL::Shape_detection::Plane<Traits>>();
            typename Ransac::Parameters p;
            p.epsilon = distance;
            p.cluster_epsilon = connection;
            p.min_points = std::max<std::size_t>(3, std::size_t(points.size() * minimumShare / 100));
            p.normal_threshold = std::cos(angle * M_PI / 180);
            ransac.detect(p);
            // The input range is not reordered: a shape's indices are positions in `points`.
            plane.assign(points.size(), -1);
            for (const auto &shape : ransac.shapes()) {
                for (std::size_t i : shape->indices_of_assigned_points())
                    plane[i] = int(planes);
                ++planes;
            }
            return QString();
        },
        [&](Document::MeshEntry &entry, int meshIndex, std::vector<OrientedPoint> &points) {
            std::size_t assigned = 0;
            for (std::size_t i = 0; i < points.size(); ++i) {
                entry.mesh.vert[std::get<2>(points[i])].Q() = float(plane[i]);
                assigned += plane[i] >= 0;
            }
            entry.ioMask |= Mask::IOM_VERTQUALITY;
            doc.markMeshGeometryChanged(meshIndex, QObject::tr("Detected the planes of '%1'").arg(entry.name));
            MeshFilterRunResult result = success({ QObject::tr("Found %1 plane(s), holding %2 of %3 points; each point's plane, "
                                                               "numbered from 0, or -1 for none, is the scalar `plane`.")
                                                       .arg(planes).arg(assigned).arg(points.size()) }, -1);
            result.visualizationHints.push_back({ meshIndex, MeshFilterVisualizationAttribute::VertexQuality });
            result.outputValues["planes"] = qlonglong(planes);
            result.outputValues["assigned"] = qlonglong(assigned);
            return result;
        });
}

// Point set structuring (Lafarge and Alliez) from the scalar `plane` the detection wrote: each
// plane refitted by least squares to its points, then CGAL resamples the planar parts on a grid, the
// creases between two planes along their intersection and the corners at three, into a new layer.
MeshFilterRunResult runStructure(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    if (!(entry.ioMask & Mask::IOM_VERTNORMAL))
        return fail(QObject::tr("'%1' has no normals: compute them first.").arg(entry.name));
    MeshScalars::VertexField label = MeshScalars::vertexField(entry.mesh, MeshScalars::currentName(entry, MeshScalars::Element::Vertex),
                                                              QStringLiteral("plane"));
    if (!label.present)
        return fail(QObject::tr("'%1' has no scalar `plane`: run Compute Point Cloud Planes by Efficient RANSAC first.").arg(entry.name));
    const double epsilon = params.getDouble(QStringLiteral("spacing"));
    if (!(epsilon > 0))
        return fail(QObject::tr("The spacing must be positive."));
    std::vector<OrientedPoint> points = collectOrientedPoints(entry.mesh);
    std::vector<int> index(points.size());
    int planeCount = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        index[i] = int(std::lround(label(entry.mesh.vert[std::get<2>(points[i])])));
        planeCount = std::max(planeCount, index[i] + 1);
    }
    if (planeCount == 0)
        return fail(QObject::tr("No point of '%1' is on a plane.").arg(entry.name));
    std::vector<std::vector<CgalPoint>> members(static_cast<std::size_t>(planeCount));
    for (std::size_t i = 0; i < points.size(); ++i)
        if (index[i] >= 0)
            members[std::size_t(index[i])].push_back(std::get<0>(points[i]));
    std::vector<Kernel::Plane_3> planes(static_cast<std::size_t>(planeCount));
    for (std::size_t k = 0; k < planes.size(); ++k)
        if (members[k].size() >= 3)
            CGAL::linear_least_squares_fitting_3(members[k].begin(), members[k].end(), planes[k], CGAL::Dimension_tag<0>());
        else
            for (int &j : index)
                if (j == int(k))
                    j = -1; // too few to fit: left out of the structure
    doc.beginFilterProgress(QObject::tr("Sample Point Cloud by Plane Structuring"));
    std::vector<std::pair<CgalPoint, CgalVector>> structured;
    try {
        CGAL::structure_point_set(points, planes, std::back_inserter(structured), epsilon,
            CGAL::parameters::point_map(OrientedPointMap()).normal_map(OrientedNormalMap())
                .plane_index_map(CGAL::make_property_map(index)));
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL failed: %1").arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    }
    if (structured.empty()) {
        doc.finishFilterProgress(false, QString());
        return fail(QObject::tr("Structuring produced no points."));
    }
    VCGMesh out;
    vcg::tri::Allocator<VCGMesh>::AddVertices(out, structured.size());
    for (std::size_t i = 0; i < structured.size(); ++i) {
        const CgalPoint &q = structured[i].first;
        const CgalVector &n = structured[i].second;
        out.vert[i].P() = vcg::Point3f(float(q.x()), float(q.y()), float(q.z()));
        out.vert[i].N() = vcg::Point3f(float(n.x()), float(n.y()), float(n.z()));
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(out);
    const QString source = entry.name;
    const int index2 = doc.addMesh(out, QString(), Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL);
    if (index2 < 0) {
        doc.finishFilterProgress(false, QString());
        return fail(QObject::tr("Failed to add the structured points to the document."));
    }
    doc.setMeshTransform(index2, doc.meshTransform(meshIndex), QString());
    doc.finishFilterProgress(true, QObject::tr("Structured the points."));
    MeshFilterRunResult result = success({ QObject::tr("Structured %1 points of '%2' on %3 plane(s) into %4 points.")
                                               .arg(points.size()).arg(source).arg(planeCount).arg(structured.size()) }, index2);
    result.sourceMeshIndices.push_back(meshIndex);
    return result;
}

} // namespace

QString CgalFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.cgal");
}

QString CgalFilterPlugin::name() const
{
    return QObject::tr("CGAL Filters");
}

MeshFilterRunResult CgalFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    if (filterId == QString::fromLatin1(kFilterAlphaShape))
        return runAlphaShape(params, doc);
    if (filterId == QString::fromLatin1(kFilterVoronoiFiltering))
        return runVoronoiFiltering(params, doc);
    if (filterId == QString::fromLatin1(kFilterScaleSpace))
        return runScaleSpace(params, doc);
    if (filterId == QString::fromLatin1(kFilterAdvancingFront))
        return runAdvancingFront(params, doc);
    if (filterId == QString::fromLatin1(kFilterOrientNormals))
        return runOrientNormals(params, doc);
    if (filterId == QString::fromLatin1(kFilterMeshBoundingBox))
        return runBoundingBox(params, doc, false);
    if (filterId == QString::fromLatin1(kFilterSceneBoundingBox))
        return runBoundingBox(params, doc, true);
    if (filterId == QString::fromLatin1(kFilterPoisson))
        return runPoisson(params, doc);
    if (filterId == QString::fromLatin1(kFilterKinetic))
        return runKinetic(params, doc);
    if (filterId == QString::fromLatin1(kFilterJetSmooth))
        return runJetSmooth(params, doc);
    if (filterId == QString::fromLatin1(kFilterBilateralSmooth))
        return runBilateralSmooth(params, doc);
    if (filterId == QString::fromLatin1(kFilterJetNormals))
        return runJetNormals(params, doc);
    if (filterId == QString::fromLatin1(kFilterVcmNormals))
        return runVcmNormals(params, doc);
    if (filterId == QString::fromLatin1(kFilterVcmEdges))
        return runVcmEdges(params, doc);
    if (filterId == QString::fromLatin1(kFilterWlop))
        return runWlop(params, doc);
    if (filterId == QString::fromLatin1(kFilterHierarchy))
        return runHierarchy(params, doc);
    if (filterId == QString::fromLatin1(kFilterGrid))
        return runGrid(params, doc);
    if (filterId == QString::fromLatin1(kFilterPoissonElimination))
        return runPoissonElimination(params, doc);
    if (filterId == QString::fromLatin1(kFilterOutliers))
        return runOutliers(params, doc);
    if (filterId == QString::fromLatin1(kFilterClusters))
        return runClusters(params, doc);
    if (filterId == QString::fromLatin1(kFilterRefine))
        return runRefine(params, doc);
    if (filterId == QString::fromLatin1(kFilterScanlines))
        return runScanlines(params, doc);
    if (filterId == QString::fromLatin1(kFilterPlanes))
        return runPlanes(params, doc);
    if (filterId == QString::fromLatin1(kFilterStructure))
        return runStructure(params, doc);
    if (filterId != QString::fromLatin1(kFilterAlphaWrap))
        return fail(QObject::tr("Unknown filter id: %1").arg(filterId));

    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));

    const Document::MeshEntry &entry = doc.mesh(meshIndex);
    const VCGMesh &mesh = entry.mesh;
    // Faces are optional: without them the point set itself is wrapped.
    if (mesh.VN() <= 0)
        return fail(QObject::tr("Alpha Wrap requires a mesh or point cloud with vertices."));

    const double alpha = params.getDouble(QStringLiteral("Alpha"), 0.0);
    const double offset = params.getDouble(QStringLiteral("Offset"), 0.0);
    if (!std::isfinite(alpha) || alpha <= 0.0)
        return fail(QObject::tr("Alpha must be a finite value larger than zero."));
    if (!std::isfinite(offset) || offset <= 0.0)
        return fail(QObject::tr("Offset must be a finite value larger than zero."));

    doc.beginFilterProgress(QObject::tr("Reconstruct Surface by Alpha Wrapping"));
    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(5, "Preparing alpha wrap input...");

    std::vector<CgalPoint> points;
    std::vector<Triangle> triangles;
    int skippedFaces = 0;
    QString error;
    if (!buildTriangleSoup(mesh, points, triangles, skippedFaces, error)) {
        doc.finishFilterProgress(false, error);
        return fail(error);
    }
    const bool pointSetInput = triangles.empty();

    CgalMesh wrapResult;
    try {
        if (vcg::CallBackPos *cb = doc.progressCallback())
            (*cb)(15, "Running CGAL Alpha Wrap...");
        // CGAL wraps a bare point set as happily as a triangle soup; no normals needed,
        // since the strictly positive offset is what defines the envelope.
        if (pointSetInput)
            CGAL::alpha_wrap_3(points, alpha, offset, wrapResult);
        else
            CGAL::alpha_wrap_3(points, triangles, alpha, offset, wrapResult);
    } catch (const std::exception &e) {
        const QString message = QObject::tr("CGAL Alpha Wrap failed: %1").arg(QString::fromLocal8Bit(e.what()));
        doc.finishFilterProgress(false, message);
        return fail(message);
    } catch (...) {
        const QString message = QObject::tr("CGAL Alpha Wrap failed with an unknown error.");
        doc.finishFilterProgress(false, message);
        return fail(message);
    }

    if (vcg::CallBackPos *cb = doc.progressCallback())
        (*cb)(90, "Converting CGAL output mesh...");

    VCGMesh output;
    if (!copyCgalMeshToVcg(wrapResult, output, error)) {
        doc.finishFilterProgress(false, error);
        return fail(error);
    }

    const int ioMask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACENORMAL;
    const int newIndex = doc.addMesh(output, {}, ioMask);
    if (newIndex < 0) {
        const QString message = QObject::tr("Failed to add Alpha Wrap result to the document.");
        doc.finishFilterProgress(false, message);
        return fail(message);
    }
    doc.mesh(newIndex).transform = entry.transform;  // wrapped in its local coordinates

    doc.finishFilterProgress(true, QObject::tr("Generated Alpha Wrap mesh."));

    QStringList info;
    info << QObject::tr("Alpha: %1").arg(QString::number(alpha, 'g', 6))
         << QObject::tr("Offset: %1").arg(QString::number(offset, 'g', 6))
         << (pointSetInput
                 ? QObject::tr("Input point set: %1 points.").arg(points.size())
                 : QObject::tr("Input triangle soup: %1 vertices, %2 faces.")
                       .arg(points.size()).arg(triangles.size()))
         << QObject::tr("Output mesh: %1 vertices, %2 faces.").arg(output.VN()).arg(output.FN());
    if (skippedFaces > 0)
        info << QObject::tr("Skipped %1 invalid or degenerate input face(s).").arg(skippedFaces);

    return success(info, newIndex);
}

void registerCgalFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<CgalFilterPlugin>());
}
