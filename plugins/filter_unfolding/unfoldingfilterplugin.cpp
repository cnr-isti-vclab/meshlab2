#include "unfoldingfilterplugin.h"

#include "foldableprint.h"

#include "document.h"
#include "meshfilterpluginmanager.h"
#include "textureresampling.h"
#include "uvpacker.h"
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/parametrization/rigid_unfolding.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/selection.h>
#include <vcg/space/triangle2_net.h>
#include <wrap/callback.h>
#include <wrap/io_trimesh/io_mask.h>

// The vendored solver (upstream/src, see UPSTREAM.md).
#include <Collisions/Solver/2D/TabuSolver.hpp>
#include <Collisions/Solver/Holistic/Geometric/CollisionSolverHolisticGeometric.hpp>
#include <Datastructures/Mesh/UnfoldMesh.hpp>
#include <Model/Model2D.hpp>
#include <Model/Model3D.hpp>
#include <Transformer/AngleEqualizeTransformer.hpp>
#include <Transformer/CCF/CCFLaplaceTransformer.hpp>
#include <Transformer/CCF/CCFWillmoreTransformer.hpp>
#include <Transformer/CCF/CCFZeroTransformer.hpp>
#include <Transformer/ConformalizedMeanCurvatureTransformer.hpp>
#include <Transformer/EdgeNormalAlignTransformer.hpp>
#include <Transformer/MassSpringTransformer.hpp>
#include <Unfolding/Unfolder.hpp>

#include <Eigen/Geometry>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <vector>

namespace {

constexpr QLatin1StringView kFilterUnfold("parametrize_by_rigid_unfolding");
constexpr QLatin1StringView kFilterFlows("parametrize_by_approximate_unfolding");
constexpr QLatin1StringView kFilterFoldable("create_foldable_print_around_core");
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

Clock::time_point deadlineAfter(Clock::time_point start, double seconds)
{
    return start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
}

// What neither filter can unfold, said before anything runs (FF adjacency is prepared by the
// framework). An empty string when the mesh is fine.
QString unfoldabilityError(VCGMesh &mesh)
{
    int degenerate = 0;
    for (const VCGFace &f : mesh.face)
        if (!f.IsD() && vcg::DoubleArea(f) <= 0)
            ++degenerate;
    if (degenerate > 0)
        return QObject::tr("%1 face(s) have no area; remove them before unfolding.").arg(degenerate);
    const int nonManifoldEdges = vcg::tri::Clean<VCGMesh>::CountNonManifoldEdgeFF(mesh);
    const int nonManifoldVertices = vcg::tri::Clean<VCGMesh>::CountNonManifoldVertexFF(mesh, false, false);
    if (nonManifoldEdges > 0 || nonManifoldVertices > 0)
        return QObject::tr("The mesh must be manifold: %1 non-manifold edge(s) and %2 non-manifold vertex(es).")
            .arg(nonManifoldEdges).arg(nonManifoldVertices);
    if (!vcg::tri::Clean<VCGMesh>::IsCoherentlyOrientedMesh(mesh))
        return QObject::tr("The faces are not coherently oriented; reorient them first.");
    return {};
}

// A layout in the making: every live face by its index in mesh.face, its triangle in the plane
// (corners in the face's own vertex order) and the face it is hinged to (-1 for a root).
struct NetLayout
{
    std::vector<int> liveFaces;
    std::vector<Net::Triangle2x> triangles;
    std::vector<int> parent;
    // The tolerance of the overlap test the patched solver uses, 1e-7 of a face, here of the
    // mean edge length; the layout keeps the mesh's lengths, so it serves in the plane too. The
    // compaction search uses it as well, so that what it accepts stays clear at foldTolerance.
    double tolerance = 0;
    // Two sides of an edge closer than this are one fold, and two faces that overlap by less than
    // this only touch: the overlaps of a finished layout are counted with it. A layout drifts by
    // a few 1e-7 of an edge along a chain of faces (3.6e-7 on a 16 x 8 torus), so the same cuts
    // laid out again may move faces that touch into each other by that much, while a real cut
    // opens by the angle defect times the distance to its vertex: 1e-5 of an edge keeps them apart.
    double foldTolerance = 0;

    explicit NetLayout(const VCGMesh &mesh)
    {
        for (size_t i = 0; i < mesh.face.size(); ++i)
            if (!mesh.face[i].IsD())
                liveFaces.push_back(int(i));
        triangles.resize(liveFaces.size());
        parent.assign(liveFaces.size(), -1);
        double edgeSum = 0;
        for (const int i : liveFaces)
            for (int k = 0; k < 3; ++k)
                edgeSum += vcg::Distance(mesh.face[size_t(i)].cP(k), mesh.face[size_t(i)].cP((k + 1) % 3));
        tolerance = 1e-7 * edgeSum / double(3 * liveFaces.size());
        foldTolerance = 100 * tolerance;
    }
    size_t size() const { return liveFaces.size(); }
};

// One connected component as the solver takes it: vertex positions renumbered from 0, its
// triangles, and for each the index of the live face (in NetLayout order) it came from.
struct ComponentArrays
{
    Eigen::MatrixXd positions;
    FaceList faces;
    std::vector<int> faceOf;
    std::vector<VCGVertex *> vertices;
};

ComponentArrays componentArrays(VCGMesh &mesh, const NetLayout &net, const std::vector<int> &faceComponent, int c)
{
    ComponentArrays arrays;
    std::vector<int> vertexIndex(mesh.vert.size(), -1);
    for (size_t k = 0; k < net.size(); ++k) {
        VCGFace &f = mesh.face[size_t(net.liveFaces[k])];
        if (faceComponent[size_t(net.liveFaces[k])] != c)
            continue;
        std::vector<unsigned int> corners(3);
        for (int j = 0; j < 3; ++j) {
            int &vi = vertexIndex[size_t(vcg::tri::Index(mesh, f.V(j)))];
            if (vi < 0) {
                vi = int(arrays.vertices.size());
                arrays.vertices.push_back(f.V(j));
            }
            corners[size_t(j)] = unsigned(vi);
        }
        arrays.faces.push_back(corners);
        arrays.faceOf.push_back(int(k));
    }
    arrays.positions.resize(Eigen::Index(arrays.vertices.size()), 3);
    for (size_t v = 0; v < arrays.vertices.size(); ++v)
        for (int j = 0; j < 3; ++j)
            arrays.positions(Eigen::Index(v), j) = double(arrays.vertices[v]->cP()[j]);
    return arrays;
}

// What Mesh::IO does after reading a file, here on arrays.
void loadUnfoldMesh(UnfoldMesh &mesh, const ComponentArrays &arrays)
{
    mesh.setVertices(arrays.positions);
    mesh.setFaces(arrays.faces);
    mesh.calculateIsTriangular();
    mesh.calculateNormals();
    mesh.updateBoundingBox();
    mesh.initializeMembers();
}

// Copies the solver's current layout of a component into the net, by the component's faces.
void readLayout(const Model2D &layout, const Unfolder &unfolder, const ComponentArrays &arrays, NetLayout &net)
{
    for (const Polygon2D &polygon : layout.getPolygonList()) {
        Net::Triangle2x &t = net.triangles[size_t(arrays.faceOf[size_t(polygon.m_faceIndex)])];
        for (int k = 0; k < 3; ++k)
            t.P(k) = vcg::Point2d(polygon.m_vertexList[size_t(k)][0], polygon.m_vertexList[size_t(k)][1]);
    }
    for (const std::unique_ptr<UnfoldTree> &node : unfolder.getUnfoldTreeList())
        if (node)
            net.parent[size_t(arrays.faceOf[size_t(node->m_ref)])] =
                node->m_parent ? arrays.faceOf[size_t(node->m_parent->m_ref)] : -1;
}

// The solver's stop check: the wall-clock deadline, and the progress bar, which also cancels.
// `canceled` is set when the user cancels.
std::function<bool(unsigned long, size_t)> stopCheck(vcg::CallBackPos *cb, Clock::time_point start, double budget,
                                                     const QString &what, bool &canceled)
{
    const Clock::time_point deadline = deadlineAfter(start, budget);
    return [=, &canceled](unsigned long, size_t overlaps) {
        if (Clock::now() >= deadline)
            return true;
        if (cb != nullptr) {
            const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
            const int percent = budget > 0 ? std::clamp(int(100 * elapsed / budget), 0, 99) : 99;
            const QString message = overlaps > 0 ? QObject::tr("%1: %2 overlapping face pairs left").arg(what).arg(qulonglong(overlaps))
                                                 : what;
            if (!(*cb)(percent, message.toUtf8().constData()))
                canceled = true;
        }
        return canceled;
    };
}

// Runs the Steepest Edge unfolder and then, while faces overlap and the budget lasts, the tabu
// search on one connected component; writes the layout into the net. Returns the search steps.
// The caller holds solverMutex().
unsigned long unfoldComponent(const ComponentArrays &arrays, NetLayout &net,
                              const std::function<bool(unsigned long, size_t)> &stop)
{
    UnfoldMesh mesh;
    loadUnfoldMesh(mesh, arrays);
    Unfolder unfolder(&mesh);
    unfolder.setUnfoldMethod(Unfolder::UnfoldMethod::SteepestEdge);
    Model2D layout(&mesh);
    layout.setUnfoldTreeList(&unfolder.getUnfoldTreeList());
    unfolder.createNewUnfoldTree();
    layout.generatePolygonList();

    unsigned long iterations = 0;
    if (layout.getNumberOfCollisions() > 0 && !stop(0, layout.getNumberOfCollisions())) {
        TabuSolver solver(&layout, &unfolder);
        solver.setStopCheck([&](unsigned long done, size_t collisions) {
            iterations = done;
            return stop(done, collisions);
        });
        // The budget is enforced by the stop check, in wall-clock time.
        solver.solve(std::numeric_limits<unsigned long>::max() / CLOCKS_PER_SEC);
        layout.updatePolygonList();
    }
    readLayout(layout, unfolder, arrays, net);
    return iterations;
}

// The fraction of paper the layout covers, piece by piece (Triangle2Net::Coverage).
double layoutCoverage(const NetLayout &net)
{
    std::vector<int> pieceOf;
    Net::LabelPieces(net.parent, pieceOf);
    return Net::Coverage(net.triangles, pieceOf);
}

// The compaction search on an overlap-free layout (RigidUnfolding::CompactNet): `moves` moves
// drawn by `seed`, the layout keeping its pieces, the cut growing at most by `cutGrowth`. Returns false when the user canceled, the
// layout being then the most compact found so far. Pass the layout's own `mesh`: only its
// connectivity is read, so the triangles may be of a flowed shape.
bool compactLayout(VCGMesh &mesh, NetLayout &net, int moves, unsigned seed, double cutGrowth, vcg::CallBackPos *cb)
{
    // CompactNet indexes faces as mesh.face does, deleted ones included.
    std::vector<Net::Triangle2x> all(mesh.face.size());
    std::vector<int> allParent(mesh.face.size(), -1), liveIndex(mesh.face.size(), -1);
    for (size_t k = 0; k < net.size(); ++k) {
        all[size_t(net.liveFaces[k])] = net.triangles[k];
        liveIndex[size_t(net.liveFaces[k])] = int(k);
        if (net.parent[k] >= 0)
            allParent[size_t(net.liveFaces[k])] = net.liveFaces[size_t(net.parent[k])];
    }
    const int result = Unfolding::CompactNet(mesh, all, allParent, net.tolerance, moves, seed, cutGrowth, 0.01, cb);
    for (size_t k = 0; k < net.size(); ++k) {
        net.triangles[k] = all[size_t(net.liveFaces[k])];
        const int p = allParent[size_t(net.liveFaces[k])];
        net.parent[k] = p < 0 ? -1 : liveIndex[size_t(p)];
    }
    return result >= 0;
}

// What writeNet leaves behind, for the caller's messages and output values.
struct WrittenNet
{
    int pieceCount = 0;
    int extraCuts = 0;
    size_t overlaps = 0;
    int cutEdges = 0;
    double uvScale = 0;
    double initialCoverage = 0; // before the compaction
    double coverage = 0;
    double compactionSeconds = 0;
    double cutLength = 0;
    QStringList textureInfo;
};

// Turns a finished layout into the layer's UVs:
//   - counts the overlaps inside each piece; with `refuseOverlaps` set, any overlap is an error;
//   - unless `keepPieces`, cuts every piece that overlaps itself into overlap-free pieces, and
//     rearranges them to waste less paper (Compaction Moves, drawn by `seed`);
//   - mirrors back pieces laid out mirrored, and packs the pieces in the unit square;
//   - calls `commit` (the last point where the run can still fail without changing anything);
//   - replaces the face-edge selection with the cuts, writes the UVs, resamples textures and
//     marks the mesh changed.
// Returns an error message, or nothing on success.
std::optional<QString> writeNet(Document &doc, int meshIndex, const FilterParams &params, NetLayout &net,
                                bool refuseOverlaps, bool keepPieces, unsigned seed,
                                const std::function<void()> &commit, WrittenNet &out)
{
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    VCGMesh &mesh = entry.mesh;
    const int textureSize = params.getInt(QStringLiteral("textureSize"), 1024);
    const int gutter = params.getInt(QStringLiteral("gutter"), 4);
    const size_t faceCount = net.size();

    std::vector<int> pieceOf;
    Net::LabelPieces(net.parent, pieceOf);
    out.overlaps = Net::OverlappingPairs(net.triangles, net.foldTolerance, &pieceOf).size();
    if (out.overlaps > 0 && refuseOverlaps)
        return QObject::tr("No net found within the search budget: %1 pair(s) of faces still overlap. "
                           "Raise the Time Budget or turn on Allow Multiple Pieces.").arg(qulonglong(out.overlaps));
    const int rootsBefore = int(std::count(net.parent.begin(), net.parent.end(), -1));
    out.pieceCount = keepPieces ? rootsBefore
                                : Net::SplitOverlappingNet(net.triangles, net.parent, net.foldTolerance, pieceOf);
    out.extraCuts = out.pieceCount - rootsBefore;
    out.initialCoverage = layoutCoverage(net);
    const int moves = params.getInt(QStringLiteral("compactionMoves"), 2000);
    if (!keepPieces && moves > 0) {
        const Clock::time_point start = Clock::now();
        if (!compactLayout(mesh, net, moves, seed, params.getDouble(QStringLiteral("compactionCutGrowth"), 1.0),
                           doc.progressCallback()))
            return QObject::tr("Operation canceled.");
        out.compactionSeconds = std::chrono::duration<double>(Clock::now() - start).count();
    }

    // A piece laid out mirrored (the solver's projection basis may flip it) is mirrored back,
    // so the UV triangles keep the faces' orientation.
    std::vector<double> pieceArea(size_t(out.pieceCount), 0.0);
    for (size_t k = 0; k < faceCount; ++k) {
        const Net::Triangle2x &t = net.triangles[k];
        pieceArea[size_t(pieceOf[k])] += (t.P(1) - t.P(0)) ^ (t.P(2) - t.P(0));
    }
    out.coverage = Net::Coverage(net.triangles, pieceOf);
    std::vector<uvpacker::Outline> outlines(size_t(out.pieceCount));
    {
        std::vector<std::vector<vcg::Point2f>> points(size_t(out.pieceCount));
        for (size_t k = 0; k < faceCount; ++k) {
            Net::Triangle2x &t = net.triangles[k];
            if (pieceArea[size_t(pieceOf[k])] < 0)
                for (int j = 0; j < 3; ++j)
                    t.P(j).X() = -t.P(j).X();
            for (int j = 0; j < 3; ++j)
                points[size_t(pieceOf[k])].push_back(vcg::Point2f::Construct(t.P(j)));
        }
        for (int p = 0; p < out.pieceCount; ++p)
            outlines[size_t(p)] = uvpacker::convexHull(std::move(points[size_t(p)]));
    }

    // The pieces side by side in the unit square, with one common scale.
    uvpacker::Params packing;
    packing.algorithm = QStringLiteral("object_oriented_rect");
    packing.textureSize = textureSize;
    packing.gutterWidth = gutter;
    std::vector<vcg::Similarity2f> transforms;
    std::vector<int> pieceToContainer;
    if (uvpacker::packOutlines(std::move(outlines), packing, transforms, pieceToContainer) != out.pieceCount)
        return QObject::tr("The %1 piece(s) do not fit an atlas of %2 texels with a gutter of %3; "
                           "raise the Atlas Size or lower the Gutter.").arg(out.pieceCount).arg(textureSize).arg(gutter);
    commit();

    // The layout's cuts replace the face-edge selection, and the corners that meet across a fold,
    // equal up to rounding, are made exactly equal so that the UVs show a fold there.
    // RigidUnfolding indexes faces as mesh.face does, deleted ones included.
    std::vector<Net::Triangle2x> all(mesh.face.size());
    std::vector<int> allPieces(mesh.face.size(), -1);
    for (size_t k = 0; k < faceCount; ++k) {
        all[size_t(net.liveFaces[k])] = net.triangles[k];
        allPieces[size_t(net.liveFaces[k])] = pieceOf[k];
    }
    out.cutEdges = Unfolding::WeldAndSelectCuts(mesh, all, allPieces, net.foldTolerance);
    for (const VCGFace &f : mesh.face)
        for (int i = 0; !f.IsD() && i < 3; ++i)
            if (f.IsFaceEdgeS(i) && &f < f.cFFp(i))
                out.cutLength += double(vcg::Distance(f.cP(i), f.cP((i + 1) % 3)));
    for (size_t k = 0; k < faceCount; ++k)
        net.triangles[k] = all[size_t(net.liveFaces[k])];

    const TextureResampling::ParametrizationChange textures =
        TextureResampling::beginParametrizationChange(entry, params.getBool(QStringLiteral("resampleTextures"), true));
    mesh.face.EnableWedgeTexCoord();
    const float toUnit = 1.0f / float(textureSize);
    for (size_t k = 0; k < faceCount; ++k) {
        VCGFace &f = mesh.face[size_t(net.liveFaces[k])];
        const vcg::Similarity2f &tr = transforms[size_t(pieceOf[k])];
        for (int j = 0; j < 3; ++j) {
            const vcg::Point2f uv = (tr * vcg::Point2f::Construct(net.triangles[k].P(j))) * toUnit;
            f.WT(j) = VCGFace::TexCoordType(uv.X(), uv.Y());
            f.WT(j).N() = 0;
        }
    }
    QString textureError;
    if (!TextureResampling::finishParametrizationChange(entry, textures,
            [&](int) { return QSize(textureSize, textureSize); }, out.textureInfo, textureError))
        return textureError;
    entry.ioMask |= Mask::IOM_WEDGTEXCOORD;
    // Per-wedge UVs (and, for an approximate unfolding, positions) live in the VCGMesh, which
    // undo interns by geometryRevision.
    doc.markMeshGeometryChanged(meshIndex,
        QObject::tr("Unfolded '%1' into %2 piece(s).").arg(entry.name).arg(out.pieceCount));
    out.uvScale = double(transforms.front().sca) * double(toUnit);
    return std::nullopt;
}

void addNetOutputs(MeshFilterRunResult &result, const WrittenNet &written)
{
    if (written.coverage > written.initialCoverage)
        result.infoMessages << QObject::tr("Compaction raised the paper coverage from %1% to %2% in %3 s.")
                                   .arg(100 * written.initialCoverage, 0, 'f', 1).arg(100 * written.coverage, 0, 'f', 1)
                                   .arg(written.compactionSeconds, 0, 'f', 2);
    else
        result.infoMessages << QObject::tr("The pieces cover %1% of their bounding rectangles.")
                                   .arg(100 * written.coverage, 0, 'f', 1);
    result.outputValues["pieces"] = written.pieceCount;
    result.outputValues["cut_edges"] = written.cutEdges;
    result.outputValues["uv_scale"] = written.uvScale;
    result.outputValues["paper_coverage"] = written.coverage;
    result.outputValues["cut_length"] = written.cutLength;
    result.outputValues["initial_paper_coverage"] = written.initialCoverage;
    result.outputValues["compaction_seconds"] = written.compactionSeconds;
}

MeshFilterRunResult unfoldRigidly(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    VCGMesh &mesh = entry.mesh;

    // The rule for the cuts: shortest_cuts (searching only if they overlap), steepest_edge (the
    // solver's own random first net, then the search) or selected_edges.
    const QString cutRule = params.getEnum(QStringLiteral("cuts"));
    const bool alongSelection = cutRule == QStringLiteral("selected_edges");
    const bool tryShortest = cutRule == QStringLiteral("shortest_cuts");
    const double cutRandomness = params.getDouble(QStringLiteral("cutRandomness"), 0.0);
    const bool allowPieces = params.getBool(QStringLiteral("allowMultiplePieces"), true);
    const double budget = params.getDouble(QStringLiteral("timeBudget"), 60.0);
    if (!(budget >= 0.0))
        return fail(QObject::tr("The time budget must not be negative."));
    if (const QString error = unfoldabilityError(mesh); !error.isEmpty())
        return fail(error);

    std::vector<std::pair<int, VCGFace *>> componentSizes;
    std::vector<int> faceComponent;
    const int componentCount =
        vcg::tri::Clean<VCGMesh>::ConnectedComponents(mesh, componentSizes, &faceComponent);
    if (componentCount > 1 && !allowPieces && !alongSelection)
        return fail(QObject::tr("A single net needs a single connected component, and '%1' has %2; "
                                "turn on Allow Multiple Pieces.").arg(entry.name).arg(componentCount));

    NetLayout net(mesh);
    const RandomSeed seed = params.getRandomSeed();
    unsigned long iterations = 0;
    double searchSeconds = 0;
    int closingCuts = 0;
    const size_t selectedEdges = vcg::tri::UpdateSelection<VCGMesh>::FaceEdgeCount(mesh);
    // Lays the faces out along the face-edge selection.
    const auto layOutAlongSelection = [&] {
        std::vector<Net::Triangle2x> all;
        std::vector<int> allParent, liveIndex(mesh.face.size(), -1);
        closingCuts = Unfolding::UnfoldAlongSelectedFaceEdges(mesh, all, allParent, net.foldTolerance);
        for (size_t k = 0; k < net.size(); ++k)
            liveIndex[size_t(net.liveFaces[k])] = int(k);
        for (size_t k = 0; k < net.size(); ++k) {
            net.triangles[k] = all[size_t(net.liveFaces[k])];
            const int p = allParent[size_t(net.liveFaces[k])];
            net.parent[k] = p < 0 ? -1 : liveIndex[size_t(p)];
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
            shortestNet = Net::LabelPieces(net.parent, pieces) == componentCount
                          && Net::OverlappingPairs(net.triangles, net.foldTolerance, &pieces).empty();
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
        const Clock::time_point start = Clock::now();
        bool canceled = false;
        const auto stop = stopCheck(doc.progressCallback(), start, budget, QObject::tr("Unfolding"), canceled);
        try {
            std::lock_guard<std::mutex> lock(solverMutex());
            for (int c = 0; c < componentCount; ++c) {
                std::srand(seed.value + unsigned(c));
                iterations += unfoldComponent(componentArrays(mesh, net, faceComponent, c), net, stop);
                if (canceled)
                    return fail(QObject::tr("Operation canceled."));
            }
        } catch (const std::exception &e) {
            return fail(QObject::tr("The unfolding failed: %1").arg(QString::fromLocal8Bit(e.what())));
        }
        searchSeconds = std::chrono::duration<double>(Clock::now() - start).count();
    }

    // The search's pieces are the connected components; along a selection the pieces are the
    // user's, kept as they are, overlaps and all.
    WrittenNet written;
    if (const auto error = writeNet(doc, meshIndex, params, net, !allowPieces && !alongSelection, alongSelection,
                                    seed.value, [] {}, written)) {
        restoreSelection();
        return fail(*error);
    }

    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages
        << (written.pieceCount == 1
                ? QObject::tr("Unfolded '%1' into a single net.").arg(entry.name)
                : QObject::tr("Unfolded '%1' into %2 pieces.").arg(entry.name).arg(written.pieceCount));
    if (alongSelection) {
        result.infoMessages << QObject::tr("Laid out along %1 selected edge(s); %2 more cut(s) where the surface "
                                           "does not close flat.").arg(qulonglong(selectedEdges)).arg(closingCuts);
        if (written.overlaps > 0)
            result.infoMessages << QObject::tr("%1 pair(s) of faces overlap in the layout; select more edges to cut "
                                               "them apart.").arg(qulonglong(written.overlaps));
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
    if (!alongSelection && written.overlaps > 0)
        result.infoMessages << QObject::tr("%1 pair(s) of faces still overlapped after the search; %2 extra cut(s) separated them.")
                                   .arg(qulonglong(written.overlaps)).arg(written.extraCuts);
    result.infoMessages << QObject::tr("The %1 cut edge(s) are now the face-edge selection.").arg(written.cutEdges)
                        << written.textureInfo;
    addNetOutputs(result, written);
    result.outputValues["single_net"] = written.overlaps == 0 && written.pieceCount == componentCount;
    result.outputValues["overlapping_pairs_after_search"] = qlonglong(written.overlaps);
    result.outputValues["extra_cuts"] = written.extraCuts;
    result.outputValues["closing_cuts"] = closingCuts;
    result.outputValues["first_net"] = alongSelection ? QStringLiteral("selected_edges")
                                       : shortestNet  ? QStringLiteral("shortest_cuts")
                                                      : QStringLiteral("steepest_edge");
    result.outputValues["iterations"] = qlonglong(iterations);
    result.outputValues["search_seconds"] = searchSeconds;
    return result;
}

// The vendored Surface Flows solver, with the length of its timeline exposed: how many flow
// steps it took, and how many it had left to undo when it stopped.
class FlowSolver final : public CollisionSolverHolisticGeometric
{
public:
    using CollisionSolverHolisticGeometric::CollisionSolverHolisticGeometric;
    size_t flowSteps = 0;
    size_t stepsLeft() const { return m_timeline.size(); }

protected:
    bool transformMesh(const unsigned long seconds) override
    {
        const bool ok = CollisionSolverHolisticGeometric::transformMesh(seconds);
        flowSteps = m_timeline.empty() ? 0 : m_timeline.size() - 1;
        return ok;
    }
};

// The flows, by the ids of the filter's `flow` parameter, in the order of the paper's figures.
GenericTransformer *makeFlow(const QString &id, UnfoldMesh *mesh)
{
    if (id == QStringLiteral("ccf0")) return new CCFZeroTransformer(mesh);
    if (id == QStringLiteral("ccf1")) return new CCFLaplaceTransformer(mesh);
    if (id == QStringLiteral("ccf2")) return new CCFWillmoreTransformer(mesh);
    if (id == QStringLiteral("cmcf")) return new ConformalizedMeanCurvatureTransformer(mesh);
    if (id == QStringLiteral("iif")) return new MassSpringTransformer(mesh);
    if (id == QStringLiteral("enaf")) return new EdgeNormalAlignTransformer(mesh);
    if (id == QStringLiteral("aef")) return new AngleEqualizeTransformer(mesh);
    return nullptr;
}

MeshFilterRunResult unfoldByFlows(const FilterParams &params, Document &doc)
{
    const int meshIndex = doc.currentMeshIndex();
    Document::MeshEntry &entry = doc.mesh(meshIndex);
    VCGMesh &mesh = entry.mesh;
    const QString flow = params.getEnum(QStringLiteral("flow"));
    const bool allowShapeChange = params.getBool(QStringLiteral("allowShapeChange"), true);
    const double budget = params.getDouble(QStringLiteral("timeBudget"), 120.0);
    if (!(budget >= 0.0))
        return fail(QObject::tr("The time budget must not be negative."));
    if (const QString error = unfoldabilityError(mesh); !error.isEmpty())
        return fail(error);
    // The flows work on closed surfaces of genus 0, as in the paper.
    std::vector<std::pair<int, VCGFace *>> componentSizes;
    std::vector<int> faceComponent;
    const int componentCount =
        vcg::tri::Clean<VCGMesh>::ConnectedComponents(mesh, componentSizes, &faceComponent);
    if (componentCount != 1)
        return fail(QObject::tr("Surface Flows unfolds one connected component, and '%1' has %2; "
                                "use Parametrize by Rigid Unfolding.").arg(entry.name).arg(componentCount));
    if (!vcg::tri::Clean<VCGMesh>::IsWaterTight(mesh))
        return fail(QObject::tr("Surface Flows needs a closed surface, and '%1' has borders; "
                                "close the holes or use Parametrize by Rigid Unfolding.").arg(entry.name));
    if (const int genus = vcg::tri::Clean<VCGMesh>::MeshGenus(mesh); genus != 0)
        return fail(QObject::tr("Surface Flows needs a surface of genus 0, and '%1' has genus %2; "
                                "use Parametrize by Rigid Unfolding.").arg(entry.name).arg(genus));

    NetLayout net(mesh);
    const ComponentArrays arrays = componentArrays(mesh, net, faceComponent, 0);
    const RandomSeed seed = params.getRandomSeed();
    const Clock::time_point start = Clock::now();
    bool canceled = false;
    int outcome = 0;          // the solver's: 0 a net of the input, 1 of a flowed shape, -1 none
    bool firstNetClean = false;
    size_t flowSteps = 0, stepsLeft = 0;
    Eigen::MatrixXd shape;    // the flowed shape that unfolds, when it is not the input
    try {
        std::lock_guard<std::mutex> lock(solverMutex());
        std::srand(seed.value);
        Model3D model3D;
        UnfoldMesh *flowed = model3D.getUnfoldMesh();
        loadUnfoldMesh(*flowed, arrays);
        Unfolder unfolder(flowed);
        unfolder.setUnfoldMethod(Unfolder::UnfoldMethod::SteepestEdge);
        Model2D layout(flowed);
        layout.setUnfoldTreeList(&unfolder.getUnfoldTreeList());
        unfolder.createNewUnfoldTree();
        layout.generatePolygonList();
        // As upstream: a first net that is already overlap-free needs no flow.
        firstNetClean = layout.getNumberOfCollisions() == 0;
        if (!firstNetClean) {
            // The net of the flowed shape follows the faces that changed least (Section 4.3).
            unfolder.setUnfoldMethod(Unfolder::UnfoldMethod::MSTQuotient);
            FlowSolver solver(&layout, &model3D, &unfolder, makeFlow(flow, flowed));
            solver.setStopCheck(stopCheck(doc.progressCallback(), start, budget, QObject::tr("Surface Flows"), canceled));
            // The budget is enforced by the stop check, in wall-clock time.
            outcome = solver.solve(std::numeric_limits<unsigned long>::max() / CLOCKS_PER_SEC);
            flowSteps = solver.flowSteps;
            stepsLeft = outcome == 1 ? solver.stepsLeft() : 0;
            if (outcome == 1)
                shape = flowed->getVertices();
        }
        if (canceled)
            return fail(QObject::tr("Operation canceled."));
        if (outcome < 0)
            return fail(QObject::tr("Surface Flows found no net within the time budget, not even of the flowed shape. "
                                    "Raise the Time Budget, try another Flow, or use Parametrize by Rigid Unfolding."));
        readLayout(layout, unfolder, arrays, net);
    } catch (const std::exception &e) {
        return fail(QObject::tr("The unfolding failed: %1").arg(QString::fromLocal8Bit(e.what())));
    }
    const double searchSeconds = std::chrono::duration<double>(Clock::now() - start).count();

    // A flowed shape is normalized (unit volume, centered) and may be turned. It is placed on the
    // input by the similarity that fits it best in the least-squares sense (Umeyama: rotation,
    // uniform scale and translation), and its distance from the input is measured there. Scaling
    // back by volume, as the flows normalize, fails on spiky shapes whose flow passes close to
    // zero volume.
    double meanDeviation = 0, maxDeviation = 0;
    if (outcome == 1) {
        const Eigen::Matrix4d fit = Eigen::umeyama(shape.transpose(), arrays.positions.transpose(), true);
        const double scale = fit.block<3, 1>(0, 0).norm();
        shape = ((shape * fit.block<3, 3>(0, 0).transpose()).rowwise() + fit.block<3, 1>(0, 3).transpose()).eval();
        // The net was laid out at the flow's scale, and follows the shape to the input's.
        for (Net::Triangle2x &t : net.triangles)
            for (int k = 0; k < 3; ++k)
                t.P(k) *= scale;
        const double diagonal = (arrays.positions.colwise().maxCoeff() - arrays.positions.colwise().minCoeff()).norm();
        for (Eigen::Index v = 0; v < shape.rows(); ++v) {
            const double d = (shape.row(v) - arrays.positions.row(v)).norm() / diagonal;
            meanDeviation += d / double(shape.rows());
            maxDeviation = std::max(maxDeviation, d);
        }
        if (!allowShapeChange)
            return fail(QObject::tr("No net of '%1' found within the time budget; the closest shape that unfolds is %2 "
                                    "step(s) of the flow away, %3% of the diagonal on average. Turn on Allow Shape Change "
                                    "to take it, or raise the Time Budget.")
                            .arg(entry.name).arg(stepsLeft).arg(100 * meanDeviation, 0, 'f', 2));
    }
    // The layout is of the returned shape, so its lengths set the tolerances.
    if (outcome == 1) {
        double edgeSum = 0;
        for (const Net::Triangle2x &t : net.triangles)
            for (int k = 0; k < 3; ++k)
                edgeSum += vcg::Distance(t.P(k), t.P((k + 1) % 3));
        net.tolerance = 1e-7 * edgeSum / double(3 * net.size());
        net.foldTolerance = 100 * net.tolerance;
    }

    WrittenNet written;
    const auto takeShape = [&] {
        if (outcome != 1)
            return;
        for (size_t v = 0; v < arrays.vertices.size(); ++v)
            arrays.vertices[v]->P() = VCGMesh::CoordType::Construct(vcg::Point3d(
                shape(Eigen::Index(v), 0), shape(Eigen::Index(v), 1), shape(Eigen::Index(v), 2)));
        vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
    };
    // The compaction reads only the connectivity, so the input mesh serves for a flowed shape.
    if (const auto error = writeNet(doc, meshIndex, params, net, false, false, seed.value, takeShape, written))
        return fail(*error);

    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.infoMessages
        << (written.pieceCount == 1
                ? QObject::tr("Unfolded '%1' into a single net.").arg(entry.name)
                : QObject::tr("Unfolded '%1' into %2 pieces.").arg(entry.name).arg(written.pieceCount));
    if (firstNetClean)
        result.infoMessages << QObject::tr("The first net has no overlaps; no flow needed.");
    else if (outcome == 0)
        result.infoMessages << QObject::tr("Flowed %1 step(s) and back in %2 s; the shape is unchanged.")
                                   .arg(flowSteps).arg(searchSeconds, 0, 'f', 2);
    else
        result.infoMessages << QObject::tr("Flowed %1 step(s) and came back %2 of them in %3 s: the shape was changed to the "
                                           "closest one that unfolds, %4% of the diagonal from the input on average and %5% "
                                           "at most.")
                                   .arg(flowSteps).arg(flowSteps - std::min(flowSteps, stepsLeft))
                                   .arg(searchSeconds, 0, 'f', 2).arg(100 * meanDeviation, 0, 'f', 2)
                                   .arg(100 * maxDeviation, 0, 'f', 2);
    if (written.overlaps > 0)
        result.infoMessages << QObject::tr("%1 pair(s) of faces overlapped in the solver's net; %2 extra cut(s) separated them.")
                                   .arg(qulonglong(written.overlaps)).arg(written.extraCuts);
    result.infoMessages << seed.message()
                        << QObject::tr("The %1 cut edge(s) are now the face-edge selection.").arg(written.cutEdges)
                        << written.textureInfo;
    addNetOutputs(result, written);
    result.outputValues["shape_changed"] = outcome == 1;
    result.outputValues["flow_steps"] = qlonglong(flowSteps);
    result.outputValues["steps_left"] = qlonglong(stepsLeft);
    result.outputValues["mean_deviation"] = meanDeviation;
    result.outputValues["max_deviation"] = maxDeviation;
    result.outputValues["search_seconds"] = searchSeconds;
    return result;
}

} // namespace

QString UnfoldingFilterPlugin::pluginId() const
{
    return QStringLiteral("meshlab2.filter.unfolding");
}

QString UnfoldingFilterPlugin::name() const
{
    return QObject::tr("Unfolding");
}

MeshFilterRunResult UnfoldingFilterPlugin::runFilter(
    const QString &filterId,
    const FilterParams &params,
    Document &doc) const
{
    const bool rigid = filterId == QString::fromLatin1(kFilterUnfold);
    const bool foldable = filterId == QString::fromLatin1(kFilterFoldable);
    if (!rigid && !foldable && filterId != QString::fromLatin1(kFilterFlows))
        return fail(QObject::tr("Unknown filter id: %1").arg(filterId));
    const int meshIndex = doc.currentMeshIndex();
    if (meshIndex < 0 || meshIndex >= doc.meshCount())
        return fail(QObject::tr("No current mesh selected."));
    if (doc.mesh(meshIndex).mesh.FN() <= 0)
        return fail(QObject::tr("'%1' has no faces to unfold.").arg(doc.mesh(meshIndex).name));
    if (foldable)
        return createFoldablePrint(params, doc);
    return rigid ? unfoldRigidly(params, doc) : unfoldByFlows(params, doc);
}

void registerUnfoldingFilterPlugin(MeshFilterPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<UnfoldingFilterPlugin>());
}
