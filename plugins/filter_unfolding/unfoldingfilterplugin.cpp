#include "unfoldingfilterplugin.h"

#include "document.h"
#include "meshfilterpluginmanager.h"
#include "textureresampling.h"
#include "uvpacker.h"
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/parametrization/rigid_unfolding.h>
#include <vcg/complex/algorithms/update/selection.h>
#include <vcg/space/triangle2_net.h>
#include <wrap/callback.h>
#include <wrap/io_trimesh/io_mask.h>

// The vendored solver (upstream/src, see UPSTREAM.md).
#include <Collisions/Solver/2D/TabuSolver.hpp>
#include <Datastructures/Mesh/UnfoldMesh.hpp>
#include <Model/Model2D.hpp>
#include <Unfolding/Unfolder.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <functional>
#include <limits>
#include <mutex>
#include <vector>

namespace {

constexpr QLatin1StringView kFilterUnfold("parametrize_by_rigid_unfolding");
using Mask = vcg::tri::io::Mask;
using Net = vcg::Triangle2Net<double>;
using Unfolding = vcg::tri::RigidUnfolding<VCGMesh>;
using Clock = std::chrono::steady_clock;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult result;
    result.success = false;
    result.documentModified = false;
    result.errorMessage = message;
    return result;
}

// The solver keeps its mesh, its layout basis and its tree in static members (Polygon2D,
// UnfoldTree) and draws its random choices from std::rand, so one search runs at a time, and
// seeding std::rand under this lock is what makes a run repeatable.
std::mutex &solverMutex()
{
    static std::mutex mutex;
    return mutex;
}

// One connected component, unfolded: each face's triangle in the plane, corners in the face's
// own vertex order, and the face it is hinged to (-1 for the root).
struct UnfoldedComponent
{
    std::vector<Net::Triangle2x> triangles;
    std::vector<int> parent;
    unsigned long iterations = 0;
    bool canceled = false;
};

// Runs the Steepest Edge unfolder and then, while faces overlap and `deadline` is ahead, the
// tabu search on one connected component given as vertex positions and triangles. `progress`
// is called on every search step with the number of overlapping pairs left and returns false
// to cancel. The caller holds solverMutex().
UnfoldedComponent unfoldComponent(const Eigen::MatrixXd &positions, const FaceList &faces,
                                  Clock::time_point deadline,
                                  const std::function<bool(size_t)> &progress)
{
    // What Mesh::IO does after reading a file, here on arrays.
    UnfoldMesh mesh;
    mesh.setVertices(positions);
    mesh.setFaces(faces);
    mesh.calculateIsTriangular();
    mesh.calculateNormals();
    mesh.updateBoundingBox();
    mesh.initializeMembers();

    Unfolder unfolder(&mesh);
    unfolder.setUnfoldMethod(Unfolder::UnfoldMethod::SteepestEdge);
    Model2D layout(&mesh);
    layout.setUnfoldTreeList(&unfolder.getUnfoldTreeList());
    unfolder.createNewUnfoldTree();
    layout.generatePolygonList();

    UnfoldedComponent result;
    if (layout.getNumberOfCollisions() > 0 && Clock::now() < deadline) {
        TabuSolver solver(&layout, &unfolder);
        solver.setStopCheck([&](unsigned long iterations, size_t collisions) {
            result.iterations = iterations;
            if (Clock::now() >= deadline)
                return true;
            if (!progress(collisions))
                result.canceled = true;
            return result.canceled;
        });
        // The budget is enforced by the stop check, in wall-clock time.
        solver.solve(std::numeric_limits<unsigned long>::max() / CLOCKS_PER_SEC);
        layout.updatePolygonList();
    }

    const size_t faceCount = faces.size();
    result.triangles.resize(faceCount);
    result.parent.assign(faceCount, -1);
    for (const Polygon2D &polygon : layout.getPolygonList()) {
        const size_t f = size_t(polygon.m_faceIndex);
        for (int k = 0; k < 3; ++k)
            result.triangles[f].P(k) = vcg::Point2d(polygon.m_vertexList[size_t(k)][0],
                                                    polygon.m_vertexList[size_t(k)][1]);
    }
    for (const std::unique_ptr<UnfoldTree> &node : unfolder.getUnfoldTreeList())
        if (node && node->m_parent)
            result.parent[size_t(node->m_ref)] = node->m_parent->m_ref;
    return result;
}

} // namespace

QString UnfoldingFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.unfolding");
}

QString UnfoldingFilterPlugin::name() const
{
    return QObject::tr("Rigid Unfolding");
}

MeshFilterRunResult UnfoldingFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    if (filterId != QString::fromLatin1(kFilterUnfold))
        return fail(QObject::tr("Unknown filter id: %1").arg(filterId));

    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    VCGMesh &mesh = entry.mesh;
    if (mesh.FN() <= 0)
        return fail(QObject::tr("'%1' has no faces to unfold.").arg(entry.name));

    // The rule for the cuts: shortest_cuts (searching only if they overlap), steepest_edge (the
    // solver's own random first net, then the search) or selected_edges.
    const QString cutRule = params.getEnum(QStringLiteral("cuts"));
    const bool alongSelection = cutRule == QStringLiteral("selected_edges");
    const bool tryShortest = cutRule == QStringLiteral("shortest_cuts");
    const double cutRandomness = params.getDouble(QStringLiteral("cutRandomness"), 0.0);
    const bool allowPieces = params.getBool(QStringLiteral("allowMultiplePieces"), true);
    const double budget = params.getDouble(QStringLiteral("timeBudget"), 60.0);
    const int textureSize = params.getInt(QStringLiteral("textureSize"), 1024);
    const int gutter = params.getInt(QStringLiteral("gutter"), 4);
    if (!(budget >= 0.0))
        return fail(QObject::tr("The time budget must not be negative."));

    // What the solver cannot unfold, said before it runs (FF adjacency is prepared by the framework).
    int degenerate = 0;
    for (const VCGFace &f : mesh.face)
        if (!f.IsD() && vcg::DoubleArea(f) <= 0)
            ++degenerate;
    if (degenerate > 0)
        return fail(QObject::tr("%1 face(s) have no area; remove them before unfolding.").arg(degenerate));
    const int nonManifoldEdges = vcg::tri::Clean<VCGMesh>::CountNonManifoldEdgeFF(mesh);
    const int nonManifoldVertices = vcg::tri::Clean<VCGMesh>::CountNonManifoldVertexFF(mesh, false, false);
    if (nonManifoldEdges > 0 || nonManifoldVertices > 0)
        return fail(QObject::tr("The mesh must be manifold: %1 non-manifold edge(s) and %2 non-manifold vertex(es).")
                        .arg(nonManifoldEdges).arg(nonManifoldVertices));
    if (!vcg::tri::Clean<VCGMesh>::IsCoherentlyOrientedMesh(mesh))
        return fail(QObject::tr("The faces are not coherently oriented; reorient them first."));

    std::vector<std::pair<int, VCGFace *>> componentSizes;
    std::vector<int> faceComponent;
    const int componentCount =
        vcg::tri::Clean<VCGMesh>::ConnectedComponents(mesh, componentSizes, &faceComponent);
    if (componentCount > 1 && !allowPieces && !alongSelection)
        return fail(QObject::tr("A single net needs a single connected component, and '%1' has %2; "
                                "turn on Allow Multiple Pieces.").arg(entry.name).arg(componentCount));

    // Every live face, by its index in mesh.face, and its component's faces in that order.
    std::vector<int> liveFaces;
    for (size_t i = 0; i < mesh.face.size(); ++i)
        if (!mesh.face[i].IsD())
            liveFaces.push_back(int(i));
    const size_t faceCount = liveFaces.size();
    std::vector<Net::Triangle2x> triangles(faceCount);
    std::vector<int> parent(faceCount, -1);

    // The tolerance of the overlap test the patched solver uses, 1e-7 of a face, here of the
    // mean edge length; the layout keeps the mesh's lengths, so it serves in the plane too.
    double edgeSum = 0;
    for (const int i : liveFaces)
        for (int k = 0; k < 3; ++k)
            edgeSum += vcg::Distance(mesh.face[size_t(i)].cP(k), mesh.face[size_t(i)].cP((k + 1) % 3));
    const double tolerance = 1e-7 * edgeSum / double(3 * faceCount);
    // Two sides of an edge closer than this are one fold. The solver's layout drifts by a few
    // 1e-7 of an edge along a chain of faces (3.6e-7 on a 16 x 8 torus), while a real cut opens
    // by the angle defect times the distance to its vertex: 1e-5 of an edge keeps them apart.
    const double foldTolerance = 100 * tolerance;
    // RigidUnfolding indexes faces as mesh.face does, deleted ones included.
    const auto byFaceIndex = [&](const auto &perLive, auto fill) {
        std::vector<std::decay_t<decltype(fill)>> all(mesh.face.size(), fill);
        for (size_t k = 0; k < faceCount; ++k)
            all[size_t(liveFaces[k])] = perLive[k];
        return all;
    };

    const RandomSeed seed = params.getRandomSeed();
    unsigned long iterations = 0;
    double searchSeconds = 0;
    int closingCuts = 0;
    const size_t selectedEdges = vcg::tri::UpdateSelection<VCGMesh>::FaceEdgeCount(mesh);
    // Lays the faces out along the face-edge selection, into triangles and parent.
    const auto layOutAlongSelection = [&] {
        std::vector<Net::Triangle2x> all;
        std::vector<int> allParent, liveIndex(mesh.face.size(), -1);
        closingCuts = Unfolding::UnfoldAlongSelectedFaceEdges(mesh, all, allParent, foldTolerance);
        for (size_t k = 0; k < faceCount; ++k)
            liveIndex[size_t(liveFaces[k])] = int(k);
        for (size_t k = 0; k < faceCount; ++k) {
            triangles[k] = all[size_t(liveFaces[k])];
            const int p = allParent[size_t(liveFaces[k])];
            parent[k] = p < 0 ? -1 : liveIndex[size_t(p)];
        }
    };
    // Shortest Cuts first tries the shortest cut tree, which needs no search when it unfolds every
    // component into one overlap-free piece. It goes through the selection, which is put back
    // if the net is not used, or if the run fails before writing the cuts.
    std::vector<bool> savedSelection;
    const auto restoreSelection = [&] {
        size_t bit = 0;
        for (VCGFace &f : mesh.face)
            for (int i = 0; i < 3 && !savedSelection.empty(); ++i)
                savedSelection[bit++] ? f.SetFaceEdgeS(i) : f.ClearFaceEdgeS(i);
    };
    bool shortestNet = false;
    try {
        if (alongSelection) {
            layOutAlongSelection();
        } else if (tryShortest) {
            for (const VCGFace &f : mesh.face)
                for (int i = 0; i < 3; ++i)
                    savedSelection.push_back(f.IsFaceEdgeS(i));
            // Flat within 1e-4 radians: float coordinates put a flat vertex's angle sum some
            // 1e-6 off, and a vertex taken as flat that is not gets a closing cut anyway.
            Unfolding::SelectShortestCutTree(mesh, 1e-4, cutRandomness, seed.value);
            layOutAlongSelection();
            std::vector<int> pieces;
            shortestNet = Net::LabelPieces(parent, pieces) == componentCount
                          && Net::OverlappingPairs(triangles, tolerance, &pieces).empty();
            if (!shortestNet) {
                restoreSelection();
                closingCuts = 0;
            }
        }
    } catch (const std::exception &e) {
        restoreSelection();
        return fail(QObject::tr("The unfolding failed: %1").arg(QString::fromLocal8Bit(e.what())));
    }
    if (!alongSelection && !shortestNet) {
        vcg::CallBackPos *cb = doc.progressCallback();
        const Clock::time_point start = Clock::now();
        const Clock::time_point deadline =
            start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(budget));
        try {
            std::lock_guard<std::mutex> lock(solverMutex());
            for (int c = 0; c < componentCount; ++c) {
                // The component as arrays, its vertices renumbered from 0.
                std::vector<int> faceOf, vertexIndex(mesh.vert.size(), -1);
                std::vector<const VCGVertex *> vertices;
                FaceList faces;
                for (size_t k = 0; k < faceCount; ++k) {
                    const VCGFace &f = mesh.face[size_t(liveFaces[k])];
                    if (faceComponent[size_t(liveFaces[k])] != c)
                        continue;
                    std::vector<unsigned int> corners(3);
                    for (int j = 0; j < 3; ++j) {
                        int &vi = vertexIndex[size_t(vcg::tri::Index(mesh, f.cV(j)))];
                        if (vi < 0) {
                            vi = int(vertices.size());
                            vertices.push_back(f.cV(j));
                        }
                        corners[size_t(j)] = unsigned(vi);
                    }
                    faces.push_back(corners);
                    faceOf.push_back(int(k));
                }
                Eigen::MatrixXd positions(Eigen::Index(vertices.size()), 3);
                for (size_t v = 0; v < vertices.size(); ++v)
                    for (int j = 0; j < 3; ++j)
                        positions(Eigen::Index(v), j) = double(vertices[v]->cP()[j]);

                std::srand(seed.value + unsigned(c));
                const UnfoldedComponent unfolded = unfoldComponent(positions, faces, deadline, [&](size_t overlaps) {
                    if (cb == nullptr)
                        return true;
                    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
                    const int percent = budget > 0 ? std::clamp(int(100 * elapsed / budget), 0, 99) : 99;
                    return (*cb)(percent, QObject::tr("Unfolding: %1 overlapping face pairs left")
                                              .arg(qulonglong(overlaps)).toUtf8().constData());
                });
                if (unfolded.canceled)
                    return fail(QObject::tr("Operation canceled."));
                iterations += unfolded.iterations;
                for (size_t i = 0; i < faceOf.size(); ++i) {
                    triangles[size_t(faceOf[i])] = unfolded.triangles[i];
                    parent[size_t(faceOf[i])] = unfolded.parent[i] < 0 ? -1 : faceOf[size_t(unfolded.parent[i])];
                }
            }
        } catch (const std::exception &e) {
            return fail(QObject::tr("The unfolding failed: %1").arg(QString::fromLocal8Bit(e.what())));
        }
        searchSeconds = std::chrono::duration<double>(Clock::now() - start).count();
    }

    // Overlaps inside each piece of the net (the search's pieces are the connected components).
    std::vector<int> pieceOf;
    Net::LabelPieces(parent, pieceOf);
    const size_t overlapsAfterSearch = Net::OverlappingPairs(triangles, tolerance, &pieceOf).size();
    if (overlapsAfterSearch > 0 && !allowPieces && !alongSelection)
        return fail(QObject::tr("No net found within the search budget: %1 pair(s) of faces still overlap. "
                                "Raise the Time Budget or turn on Allow Multiple Pieces.")
                        .arg(qulonglong(overlapsAfterSearch)));
    const int rootsBefore = int(std::count(parent.begin(), parent.end(), -1));
    // Along a selection the pieces are the user's, kept as they are, overlaps and all.
    const int pieceCount = alongSelection ? rootsBefore
                                          : Net::SplitOverlappingNet(triangles, parent, tolerance, pieceOf);

    // A piece laid out mirrored (the solver's projection basis may flip it) is mirrored back,
    // so the UV triangles keep the faces' orientation.
    std::vector<double> pieceArea(static_cast<size_t>(pieceCount), 0.0);
    for (size_t k = 0; k < faceCount; ++k) {
        const Net::Triangle2x &t = triangles[k];
        pieceArea[size_t(pieceOf[k])] += (t.P(1) - t.P(0)) ^ (t.P(2) - t.P(0));
    }
    std::vector<uvpacker::Outline> outlines(static_cast<size_t>(pieceCount));
    {
        std::vector<std::vector<vcg::Point2f>> points(static_cast<size_t>(pieceCount));
        for (size_t k = 0; k < faceCount; ++k) {
            Net::Triangle2x &t = triangles[k];
            if (pieceArea[size_t(pieceOf[k])] < 0)
                for (int j = 0; j < 3; ++j)
                    t.P(j).X() = -t.P(j).X();
            for (int j = 0; j < 3; ++j)
                points[size_t(pieceOf[k])].push_back(vcg::Point2f::Construct(t.P(j)));
        }
        for (int p = 0; p < pieceCount; ++p)
            outlines[size_t(p)] = uvpacker::convexHull(std::move(points[size_t(p)]));
    }

    // The pieces side by side in the unit square, with one common scale.
    uvpacker::Params packing;
    packing.algorithm = QStringLiteral("object_oriented_rect");
    packing.textureSize = textureSize;
    packing.gutterWidth = gutter;
    std::vector<vcg::Similarity2f> transforms;
    std::vector<int> pieceToContainer;
    if (uvpacker::packOutlines(std::move(outlines), packing, transforms, pieceToContainer) != pieceCount) {
        restoreSelection();
        return fail(QObject::tr("The %1 piece(s) do not fit an atlas of %2 texels with a gutter of %3; "
                                "raise the Atlas Size or lower the Gutter.").arg(pieceCount).arg(textureSize).arg(gutter));
    }

    // The layout's cuts replace the face-edge selection, and the corners that meet across a fold,
    // equal up to rounding, are made exactly equal so that the UVs show a fold there.
    std::vector<Net::Triangle2x> all = byFaceIndex(triangles, Net::Triangle2x());
    const int cutEdges = Unfolding::WeldAndSelectCuts(mesh, all, byFaceIndex(pieceOf, -1), foldTolerance);
    for (size_t k = 0; k < faceCount; ++k)
        triangles[k] = all[size_t(liveFaces[k])];

    const TextureResampling::ParametrizationChange textures =
        TextureResampling::beginParametrizationChange(entry, params.getBool(QStringLiteral("resampleTextures"), true));
    mesh.face.EnableWedgeTexCoord();
    const float toUnit = 1.0f / float(textureSize);
    for (size_t k = 0; k < faceCount; ++k) {
        VCGFace &f = mesh.face[size_t(liveFaces[k])];
        const vcg::Similarity2f &tr = transforms[size_t(pieceOf[k])];
        for (int j = 0; j < 3; ++j) {
            const vcg::Point2f uv = (tr * vcg::Point2f::Construct(triangles[k].P(j))) * toUnit;
            f.WT(j) = VCGFace::TexCoordType(uv.X(), uv.Y());
            f.WT(j).N() = 0;
        }
    }
    QStringList textureInfo;
    QString textureError;
    if (!TextureResampling::finishParametrizationChange(entry, textures,
            [&](int) { return QSize(textureSize, textureSize); }, textureInfo, textureError))
        return fail(textureError);
    entry.ioMask |= Mask::IOM_WEDGTEXCOORD;
    // Per-wedge UVs live in the VCGMesh, which undo interns by geometryRevision.
    doc.markMeshGeometryChanged(meshIndex,
        QObject::tr("Unfolded '%1' into %2 piece(s).").arg(entry.name).arg(pieceCount));

    const bool singleNet = overlapsAfterSearch == 0 && pieceCount == componentCount;
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages
        << (pieceCount == 1
                ? QObject::tr("Unfolded '%1' into a single net.").arg(entry.name)
                : QObject::tr("Unfolded '%1' into %2 pieces.").arg(entry.name).arg(pieceCount));
    if (alongSelection) {
        result.infoMessages << QObject::tr("Laid out along %1 selected edge(s); %2 more cut(s) where the surface "
                                           "does not close flat.").arg(qulonglong(selectedEdges)).arg(closingCuts);
        if (overlapsAfterSearch > 0)
            result.infoMessages << QObject::tr("%1 pair(s) of faces overlap in the layout; select more edges to cut "
                                                  "them apart.").arg(qulonglong(overlapsAfterSearch));
    } else if (shortestNet) {
        result.infoMessages << QObject::tr("The shortest cut tree unfolds without overlaps; no search needed.");
        if (cutRandomness > 0)
            result.infoMessages << seed.message();
    } else {
        result.infoMessages << (tryShortest ? QObject::tr("The shortest cut tree overlaps; Steepest Edge and tabu search: "
                                                          "%1 step(s) in %2 s.")
                                            : QObject::tr("Steepest Edge and tabu search: %1 step(s) in %2 s."))
                                   .arg(iterations).arg(searchSeconds, 0, 'f', 2)
                            << seed.message();
    }
    if (!alongSelection && overlapsAfterSearch > 0)
        result.infoMessages << QObject::tr("%1 pair(s) of faces still overlapped after the search; %2 extra cut(s) separated them.")
                                   .arg(qulonglong(overlapsAfterSearch)).arg(pieceCount - rootsBefore);
    result.infoMessages << QObject::tr("The %1 cut edge(s) are now the face-edge selection.").arg(cutEdges)
                        << textureInfo;
    result.outputValues["pieces"] = pieceCount;
    result.outputValues["single_net"] = singleNet;
    result.outputValues["overlapping_pairs_after_search"] = qlonglong(overlapsAfterSearch);
    result.outputValues["extra_cuts"] = pieceCount - rootsBefore;
    result.outputValues["closing_cuts"] = closingCuts;
    result.outputValues["cut_edges"] = cutEdges;
    result.outputValues["first_net"] = alongSelection ? QStringLiteral("selected_edges")
                                       : shortestNet  ? QStringLiteral("shortest_cuts")
                                                      : QStringLiteral("steepest_edge");
    result.outputValues["iterations"] = qlonglong(iterations);
    result.outputValues["search_seconds"] = searchSeconds;
    result.outputValues["uv_scale"] = double(transforms.front().sca) * double(toUnit);
    return result;
}

void registerUnfoldingFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<UnfoldingFilterPlugin>());
}
