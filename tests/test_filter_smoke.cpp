#include <QtTest/QtTest>

#include <QImage>

#include "document.h"
#include "meshscalars.h"

#include <vcg/complex/algorithms/create/platonic.h>
#include <vcg/complex/append.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/selection.h>

#include <wrap/io_trimesh/io_mask.h>

#include <array>
#include <cstdint>
#include <cmath>

// Smoke sweep: every SingleMesh filter, run with its default parameters, one row
// per filter.  The contract is not "produces the right answer" -- that is what
// the behavioural tests in test_filters.cpp are for -- it is the weaker but
// completely uncovered one:
//
//     a filter either runs, or refuses with an explanation. Never anything else.
//
// "Anything else" means crashing, hanging, or returning success while producing
// nothing, all of which have happened here and none of which any suite noticed:
// sample_offset_surface_recursively spent its whole life aborting on a missing
// OCF component, hidden behind a parameter range that made it unreachable.
//
// Filters are not all runnable on the same input, so each one is tried against a
// ladder of fixtures, poorest first, and the first that works is the answer. The
// ladder is ordered so that the level a filter needs *is* its real input
// requirement, which makes this suite's own output the evidence for declaring
// those requirements in the manifests (see docs/design/adding_a_filter.md#1-filtersjson-the-declaration).
//
// A filter that fails on every rung must be listed in kExpectedRefusals with a
// reason. That table is the to-do list, not a suppression file: a listed filter
// that starts passing fails the run too, so the table cannot rot.

namespace {

// The raster rung's project. initTestCase points it at a copy in a scratch directory: the
// sweep runs every filter with its defaults, and default output files go next to the layer
// they were made from, which for the original would be the source tree.
QString g_rasterProject = QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/gargoyle_small/gargoyle.mlp");

// Ordered poorest to richest. Not a chain of supersets -- Open swaps the closed
// sphere for a bounded grid -- but a search order.
enum class Fixture {
    Triangle,      // not a rung: one open, flat triangle, for survivesDegenerateInput
    Bare,          // vertices, faces, normals
    Attributed,    // + vertex/face colour and a varying quality range
    Parametrized,  // + per-vertex and per-wedge texture coordinates
    Textured,      // + an associated texture image
    Selected,      // + every vertex and face selected
    Open,          // a bounded grid instead of a closed sphere, otherwise as Selected
    Rasters,       // a real photogrammetry project: scan mesh + four calibrated views
    Polyline       // an edge mesh: vertices and edges, no faces
};

const std::array<Fixture, 8> &fixtureLadder()
{
    static const std::array<Fixture, 8> ladder = {
        Fixture::Bare, Fixture::Attributed, Fixture::Parametrized,
        Fixture::Textured, Fixture::Selected, Fixture::Open, Fixture::Rasters,
        Fixture::Polyline
    };
    return ladder;
}

QString fixtureName(Fixture f)
{
    switch (f) {
    case Fixture::Triangle:     return QStringLiteral("triangle");
    case Fixture::Bare:         return QStringLiteral("bare");
    case Fixture::Attributed:   return QStringLiteral("attributed");
    case Fixture::Parametrized: return QStringLiteral("parametrized");
    case Fixture::Textured:     return QStringLiteral("textured");
    case Fixture::Selected:     return QStringLiteral("selected");
    case Fixture::Open:         return QStringLiteral("open");
    case Fixture::Rasters:      return QStringLiteral("rasters");
    case Fixture::Polyline:     return QStringLiteral("polyline");
    }
    return QStringLiteral("?");
}

int ioMaskFor(Fixture f)
{
    using vcg::tri::io::Mask;
    // Not a rung of the ladder but a different shape of mesh, so it declares its own
    // set rather than extending the surface one: no faces, but real edges carrying
    // colour of their own.
    if (f == Fixture::Polyline) {
        return Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_VERTCOLOR
             | Mask::IOM_VERTQUALITY | Mask::IOM_EDGEINDEX | Mask::IOM_EDGECOLOR
             | Mask::IOM_EDGEQUALITY;
    }
    int mask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL
             | Mask::IOM_FACEINDEX | Mask::IOM_FACENORMAL;
    if (f <= Fixture::Bare)
        return mask;
    mask |= Mask::IOM_VERTCOLOR | Mask::IOM_VERTQUALITY
          | Mask::IOM_FACECOLOR | Mask::IOM_FACEQUALITY;
    if (f == Fixture::Attributed)
        return mask;
    mask |= Mask::IOM_VERTTEXCOORD | Mask::IOM_WEDGTEXCOORD;
    return mask;
}

// Everything above plain geometry: colour, a quality range, UVs, selection. Split
// out of the geometry so the loaded photogrammetry mesh can be dressed the same way
// as the generated ones and the raster rung stays a superset of the others.
void decorateFixtureMesh(VCGMesh &mesh, Fixture f);

void buildFixtureMesh(VCGMesh &mesh, Fixture f)
{
    mesh.Clear();
    if (f == Fixture::Polyline) {
        // Two disjoint chains, because a single one cannot tell a filter that walks
        // connected components from one that just iterates edges. The helix keeps
        // every edge a different length and direction, so length- and
        // direction-based expressions produce a range rather than one value.
        constexpr int kPerChain = 12;
        for (int chain = 0; chain < 2; ++chain) {
            const int base = int(mesh.vert.size());
            vcg::tri::Allocator<VCGMesh>::AddVertices(mesh, kPerChain);
            for (int i = 0; i < kPerChain; ++i) {
                const float t = float(i) / float(kPerChain - 1);
                const float angle = t * 3.0f * float(M_PI) + float(chain);
                mesh.vert[std::size_t(base + i)].P() = vcg::Point3f(
                    std::cos(angle) * (0.4f + 0.6f * t),
                    std::sin(angle) * (0.4f + 0.6f * t),
                    -1.0f + 2.0f * t + 0.3f * float(chain));
            }
            vcg::tri::Allocator<VCGMesh>::AddEdges(mesh, kPerChain - 1);
            for (int i = 0; i < kPerChain - 1; ++i) {
                auto &e = mesh.edge[std::size_t(mesh.edge.size()) - std::size_t(kPerChain - 1 - i)];
                e.V(0) = &mesh.vert[std::size_t(base + i)];
                e.V(1) = &mesh.vert[std::size_t(base + i + 1)];
                e.C() = vcg::Color4b(40 + 15 * i, 90, 200 - 10 * i, 255);
                e.Q() = float(i) / float(kPerChain - 2);
            }
        }
        decorateFixtureMesh(mesh, f);
        return;
    }
    if (f == Fixture::Triangle) {
        vcg::tri::Allocator<VCGMesh>::AddFace(mesh, vcg::Point3f(0, 0, 0),
                                              vcg::Point3f(1, 0, 0), vcg::Point3f(0, 1, 0));
        decorateFixtureMesh(mesh, f);
        return;
    }
    if (f == Fixture::Open) {
        vcg::tri::Grid<VCGMesh>(mesh, 12, 12, 2.0f, 2.0f);
        // Domed rather than flat. A perfectly coplanar patch is a degenerate input
        // for anything that builds a 3D triangulation of the vertices -- CGAL's
        // alpha shape segfaults on one -- and no real open mesh is planar, so the
        // flat version would be testing a case the ladder does not mean to cover.
        for (auto &v : mesh.vert) {
            const float x = v.P().X() - 1.0f;
            const float y = v.P().Y() - 1.0f;
            v.P().Z() = 0.35f * (1.0f - x * x - y * y);
        }
    } else {
        vcg::tri::Sphere(mesh, 3);
        // Dithered, for the same reason the open fixture is domed rather than flat. An
        // analytic sphere puts every vertex exactly on one sphere, which is degenerate
        // for anything building a 3D triangulation: CGAL's Poisson surface mesher spins
        // forever on it, taking the whole suite past its watchdog. A millionth of the
        // radius is far below what any filter can be measuring and breaks the symmetry.
        // Deterministic, so the fixture is the same mesh on every run.
        for (std::size_t i = 0; i < mesh.vert.size(); ++i) {
            std::uint32_t h = std::uint32_t(i) * 2654435761u;
            const auto next = [&h]() {
                h ^= h >> 15;
                h *= 2246822519u;
                h ^= h >> 13;
                return float(double(h) / 2147483647.5 - 1.0);
            };
            mesh.vert[i].P() += vcg::Point3f(next(), next(), next()) * 1e-6f;
        }
    }

    decorateFixtureMesh(mesh, f);
}

void decorateFixtureMesh(VCGMesh &mesh, Fixture f)
{
    if (f >= Fixture::Parametrized) {
        mesh.vert.EnableTexCoord();
        mesh.face.EnableWedgeTexCoord();
    }

    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);

    const float spanX = std::max(1e-6f, mesh.bbox.DimX());
    for (auto &v : mesh.vert) {
        if (f >= Fixture::Attributed) {
            v.C() = vcg::Color4b(200, 180, 160, 255);
            // A genuine interval, so @qualityVMin/@qualityVMax bind to a range
            // rather than to a single value.
            v.Q() = (v.P().X() - mesh.bbox.min.X()) / spanX;
        }
        if (f >= Fixture::Parametrized) {
            v.T().U() = 0.5f + 0.4f * v.P().X();
            v.T().V() = 0.5f + 0.4f * v.P().Y();
        }
    }
    const size_t faceCount = mesh.face.size();
    const int cellsPerSide = std::max(1, int(std::ceil(std::sqrt(double(faceCount)))));
    const float cellStep = 1.0f / float(cellsPerSide);
    for (size_t i = 0; i < faceCount; ++i) {
        auto &face = mesh.face[i];
        if (f >= Fixture::Attributed) {
            face.C() = vcg::Color4b(160, 180, 200, 255);
            face.Q() = float(i) / float(std::max<size_t>(1, faceCount - 1));
        }
        if (f >= Fixture::Parametrized) {
            // A trivial per-triangle layout: each face gets its own cell of a square
            // grid. Giving every face the same full-size UV triangle instead would
            // be a parametrization no mesh ever has -- hundreds of identical
            // overlapping charts -- and it turns atlas packing into a problem that
            // takes minutes to solve.
            const int cell = int(i % size_t(cellsPerSide));
            const int row = int(i / size_t(cellsPerSide));
            const float u = float(cell) * cellStep;
            const float v = float(row) * cellStep;
            const float inner = cellStep * 0.8f;
            face.WT(0) = VCGFace::TexCoordType(u, v);
            face.WT(1) = VCGFace::TexCoordType(u + inner, v);
            face.WT(2) = VCGFace::TexCoordType(u, v + inner);
            // Half the faces reference the second texture, so the multi-texture
            // paths (atlas packing, defragmentation) get a real atlas rather than
            // the single-image special case they all short-circuit on.
            const short slot = (f >= Fixture::Textured && i >= faceCount / 2) ? 1 : 0;
            for (int corner = 0; corner < 3; ++corner)
                face.WT(corner).N() = slot;
        }
    }

    if (f >= Fixture::Selected) {
        vcg::tri::UpdateSelection<VCGMesh>::VertexAll(mesh);
        vcg::tri::UpdateSelection<VCGMesh>::FaceAll(mesh);
        // Edge elements carry their own selection bit, so the "only on selection"
        // path of the edge filters is unreachable without this.
        vcg::tri::UpdateSelection<VCGMesh>::EdgeAll(mesh);
        // Per-face edge selection is a separate set of bits from face selection, and
        // the filters that read it (polyline extraction, crease handling) see nothing
        // if only faces are selected.
        for (auto &face : mesh.face) {
            for (int corner = 0; corner < 3; ++corner)
                face.SetFaceEdgeS(corner);
        }
    } else {
        vcg::tri::UpdateSelection<VCGMesh>::VertexClear(mesh);
        vcg::tri::UpdateSelection<VCGMesh>::FaceClear(mesh);
        vcg::tri::UpdateSelection<VCGMesh>::EdgeClear(mesh);
    }
}

void attachTexture(Document::MeshEntry &entry, int slot, const QColor &fill)
{
    QImage image(64, 64, QImage::Format_RGBA8888);
    image.fill(fill);
    MeshIOTextureAsset asset;
    asset.name = QStringLiteral("fixture%1.png").arg(slot);
    asset.image = image;
    entry.textureAssets.push_back(asset);
    entry.textureFileNames << asset.name;
    entry.mesh.textures.push_back(asset.name.toStdString());
}

void attachTextures(Document::MeshEntry &entry)
{
    attachTexture(entry, 0, QColor(180, 140, 100));
    attachTexture(entry, 1, QColor(100, 140, 180));
}

// Two layers: filters taking a second mesh parameter default to the other one,
// and the copy is offset by half a radius so booleans and intersection curves
// have a genuine overlap to work with rather than a coincident twin.
std::unique_ptr<Document> buildDocument(Fixture f)
{
    auto doc = std::make_unique<Document>();
    doc->setSuppressUndo(true);

    if (f == Fixture::Rasters) {
        // A real photogrammetry project: a decimated scan of the gargoyle plus four
        // calibrated views of it, spread ~100 degrees apart. Generated geometry
        // cannot stand in here -- the shots are calibrated against this mesh in this
        // coordinate frame, and the filters that need them project through them for
        // real.
        if (doc->loadMeshLabProject(g_rasterProject) != 0 || doc->meshCount() == 0)
            return doc;
        // Dressed like the richest generated rung, so a filter reaching this rung
        // wanted the rasters and not some attribute the earlier rungs carry.
        decorateFixtureMesh(doc->mesh(0).mesh, Fixture::Selected);
        doc->mesh(0).ioMask |= ioMaskFor(f);
        doc->markMeshGeometryChanged(0);
        attachTextures(doc->mesh(0));

        VCGMesh offsetCopy;
        offsetCopy.vert.EnableTexCoord();
        offsetCopy.face.EnableWedgeTexCoord();
        vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(offsetCopy, doc->mesh(0).mesh);
        vcg::tri::UpdateBounding<VCGMesh>::Box(offsetCopy);
        const float shift = 0.5f * offsetCopy.bbox.DimX();
        for (auto &v : offsetCopy.vert)
            v.P().X() += shift;
        vcg::tri::UpdateBounding<VCGMesh>::Box(offsetCopy);
        const int offset =
            doc->addMesh(offsetCopy, QStringLiteral("fixture offset"), ioMaskFor(f));
        attachTextures(doc->mesh(offset));
        doc->setCurrentMeshIndex(0);
        return doc;
    }

    VCGMesh mesh;
    buildFixtureMesh(mesh, f);
    const int first = doc->addMesh(mesh, QStringLiteral("fixture"), ioMaskFor(f));

    for (auto &v : mesh.vert)
        v.P().X() += 0.5f;
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    const int second = doc->addMesh(mesh, QStringLiteral("fixture offset"), ioMaskFor(f));

    if (f >= Fixture::Textured) {
        attachTextures(doc->mesh(first));
        attachTextures(doc->mesh(second));
    }
    doc->setCurrentMeshIndex(first);
    return doc;
}

// Filters that cannot be driven by any rung of the ladder, each with the reason.
// Every entry is a gap in what the fixtures or the descriptors can express, not an
// excuse. The raster rung emptied out two whole groups that used to live here -- the
// thirteen camera/projection filters, and three reconstructors whose defaults are
// sized for scan data and produced nothing on an analytic sphere.
const QHash<QString, QString> &expectedRefusals()
{
    static const QHash<QString, QString> table = {

        // Needs a mesh shape the ladder does not build.
        {QStringLiteral("remove_selected_edges"),                          QStringLiteral("needs selected edges, and the polyline rung has none (FilterTests::screenSelectionTakesEdgesByTheirMidpoint drives it)")},
        {QStringLiteral("create_polyline_from_self_intersections_trueform"), QStringLiteral("needs a self-intersecting mesh")},
        {QStringLiteral("close_holes_trueform"), QStringLiteral("needs a hole: the open rung's only rim is the sheet's own 44-edge outline, which the 30-edge default leaves alone by design (FilterTests::trueFormCloseHolesSealsInPlace drives it)")},
        {QStringLiteral("set_texture_from_file"),                          QStringLiteral("needs an image file to load (FilterTests::setTextureAcceptsPerVertexTexCoords writes one and drives it)")},
        {QStringLiteral("export_uv_flat_pattern_to_svg"),                        QStringLiteral("needs an output file name, which has no default (FilterTests::exportUvFlatPatternIsFoldable drives it)")},
        {QStringLiteral("smooth_polyline_on_surface"),                     QStringLiteral("needs a surface layer beside the polyline; every rung is one layer (FilterTests::smoothPolylineOnSurfaceStaysOnItAndShortens drives it)")},
        {QStringLiteral("create_surface_from_polyline_loop_hrbf"),         QStringLiteral("needs a surface layer beside the polyline loop; every rung is one layer (FilterTests::surfaceFromPolylineLoopSpansIt drives it)")},
        {QStringLiteral("parametrize_surface_along_polyline_local_flattening"), QStringLiteral("needs a polyline layer beside the surface; every rung is one layer (FilterTests::localFlatteningUnrollsACylinderIsometrically drives it)")},
        {QStringLiteral("embed_polyline_in_surface"),                      QStringLiteral("needs a polyline layer beside the surface; every rung is one layer (FilterTests::embedPolylineThenCutSplitsTheSurface drives it)")},
        {QStringLiteral("create_handle_and_tunnel_loops"),                 QStringLiteral("needs a surface of nonzero genus; every rung has genus 0 (FilterTests::torusHasOneHandleAndOneTunnelLoop drives it)")},

        // Needs a mesh shape the ladder does not build: every rung has faces.
        // Needs a chart-based atlas and rasters together. The raster rung has the rasters,
        // but its UVs are one triangle per chart, which the filter refuses up front: the
        // stitcher took minutes and over 10 GB on exactly that layout.
        // It paints one texture, and the raster rung's faces use two (half of them the second,
        // for the multi-texture paths), which it refuses, naming Pack Texture Images.
        {QStringLiteral("transfer_color_from_visible_rasters_to_texture"), QStringLiteral("paints one texture; the raster rung's faces use two, which it refuses (FilterTests::projectingRastersRefusesSeveralTextures; makePhotoTexturedGargoyle drives it on a single xatlas atlas)")},
        {QStringLiteral("transfer_color_from_visible_rasters_to_texture_texture_consolidation"), QStringLiteral("needs rasters and a chart-based atlas; the raster rung's per-triangle UVs are refused (FilterTests::textureConsolidationBuildsTextureFromRasters drives it)")},
        {QStringLiteral("trim_point_cloud_by_plane"),                      QStringLiteral("needs a point cloud; every rung has faces (FilterTests::trimPointCloudByPlaneDropsThePointsBehindIt drives it)")},

        // Needs principal curvature directions, which no rung stores: another filter computes them.
        {QStringLiteral("transfer_curvature_directions_from_vertex_to_face"), QStringLiteral("needs vertex curvature directions (FilterTests::principalCurvatureDirectionsPerFaceAndTransfers drives it)")},
        {QStringLiteral("transfer_curvature_directions_from_face_to_vertex"), QStringLiteral("needs face curvature directions (FilterTests::principalCurvatureDirectionsPerFaceAndTransfers drives it)")},
        {QStringLiteral("sample_point_cloud_by_plane_structuring_cgal"), QStringLiteral("needs the vertex scalar `plane`, which Compute Point Cloud Planes by Efficient RANSAC writes and no rung carries (FilterTests::cgalPointSetProcessingStage3 drives it)")},
        {QStringLiteral("colorize_texture_by_principal_directions_line_integral_convolution"), QStringLiteral("needs curvature directions and texture coordinates together (FilterTests::textureSignalProcessingColorizesByPrincipalDirections drives it)")},

        // Needs a parameter no default can give.
        {QStringLiteral("rename_texture"),                                 QStringLiteral("needs the new name, which has no sensible default (FilterTests::textureFiltersWriteNoFile drives it)")},

        // Needs a selection the ladder does not build: its rungs select everything or nothing.
        {QStringLiteral("select_coplanar_faces"),                          QStringLiteral("needs a face selection lying on one plane")},

        // Needs a value no default can supply: a formula, a name, a viewport.
        {QStringLiteral("rename_current_mesh_layer"),                      QStringLiteral("needs a new name")},
        {QStringLiteral("rename_scalar"),                                  QStringLiteral("needs the new name (FilterTests::namedScalarsAreKeptSwappedAndUndone drives it)")},
        {QStringLiteral("set_current_scalar"),                             QStringLiteral("needs the name of a scalar that is not current, which no rung holds (FilterTests::namedScalarsAreKeptSwappedAndUndone drives it)")},
        {QStringLiteral("project_vertices_onto_line_of_sight"),            QStringLiteral("needs an attribute name")},
        {QStringLiteral("create_bas_relief_cignoni"), QStringLiteral("needs a camera state (FilterTests::basReliefCreatesAClosedPlate drives it)")},
        {QStringLiteral("create_bas_relief_weyrich"), QStringLiteral("needs a camera state (FilterTests::basReliefCreatesAClosedPlate drives it)")},
        {QStringLiteral("create_bas_relief_kerber_range"), QStringLiteral("needs a camera state (FilterTests::basReliefCreatesAClosedPlate drives it)")},
        {QStringLiteral("create_bas_relief_kerber_gradient"), QStringLiteral("needs a camera state (FilterTests::basReliefCreatesAClosedPlate drives it)")},
        {QStringLiteral("select_by_screen_rectangle"),                     QStringLiteral("needs a live camera state")},
        {QStringLiteral("select_by_screen_point"),                         QStringLiteral("needs a live camera state (FilterTests::screenPointTogglesTheElementUnderIt drives it)")},
        {QStringLiteral("select_by_screen_polygon"),                       QStringLiteral("needs a live camera state (FilterTests::polygonSelectionTakesWhatTheLassoEncloses drives it)")},
        {QStringLiteral("select_edges_by_shortest_path"),                  QStringLiteral("needs two distinct endpoints; both default to the origin (FilterTests::shortestPathSelectsAChainOfEdges drives it)")},
        {QStringLiteral("create_polyline_from_geodesic_path"),             QStringLiteral("needs two distinct endpoints; both default to the origin (FilterTests::geodesicPathFollowsMeshEdgesBetweenTwoPoints drives it)")},
        {QStringLiteral("reconstruct_surface_by_ball_pivoting_gruber"),    QStringLiteral("needs a ball radius; this backend has no guess of its own, unlike the vcglib one")},


        // Needs a prior filter's output on the layer, which the ladder does not build.
        {QStringLiteral("measure_abstract_domain"),                        QStringLiteral("needs an abstract domain from Parametrize by Abstract Domain")},
        {QStringLiteral("remesh_by_abstract_domain"),                      QStringLiteral("needs an abstract domain from Parametrize by Abstract Domain")},
        {QStringLiteral("create_atlased_mesh_from_abstract_domain"),       QStringLiteral("needs an abstract domain from Parametrize by Abstract Domain")},
        {QStringLiteral("transfer_abstract_domain_from_another_layer"),      QStringLiteral("needs an abstract domain on a second layer")},
        // Needs a second layer the ladder does not have.
    };
    return table;
}

// Filters whose outcome depends on how the build was made, so either result is correct and
// neither direction of the table above applies. QuadWild runs a helper program built beside
// the executable: a build without it must refuse with a message, a build with it must run.
const QSet<QString> &buildDependent()
{
    static const QSet<QString> set = {QStringLiteral("remesh_to_quads_quadwild_bimdf")};
    return set;
}

// Filters survivesDegenerateInput cannot run in reasonable time, each with the reason.
// Unlike the tables above this one cannot check itself -- a skipped filter is never
// timed -- so an entry must name what would let it go.
const QHash<QString, QString> &slowOnDegenerateInput()
{
    static const QHash<QString, QString> table = {
        {QStringLiteral("remesh_to_quads_quadwild_bimdf"), QStringLiteral("QuadWild sizes its remesh by enclosed volume, which an open sheet lacks: one triangle becomes ~450k faces before the field is computed. Remove once the sizing handles open surfaces")},
    };
    return table;
}

// ---------------------------------------------------------------------------
// Attribute sweep: what an in-place filter that changes connectivity (FV) does to the
// attributes it does not compute (docs/design/proposals/attribute_preservation.md). Every
// attribute of the layer is a known function of position, so after the run each can be
// compared with what it should be where its element now is. One that is neither computed
// (outputModifies) nor dropped (outputDrops) must be kept or carried; one that is dropped must
// be gone; none may be left claimed with values that are not derived from the input.
// ---------------------------------------------------------------------------

enum class AttributeFixture { Sphere, Defects, Grid };

unsigned char channel(float v) { return (unsigned char)std::lround(std::clamp(127.5f + 127.5f * v, 0.f, 255.f)); }
vcg::Point3f centroid(const VCGFace &f) { return (f.cP(0) + f.cP(1) + f.cP(2)) / 3.f; }
float uOf(const vcg::Point3f &p) { return 0.5f + 0.4f * p.X(); }

void buildAttributeMesh(VCGMesh &m, AttributeFixture kind)
{
    using A = vcg::tri::Allocator<VCGMesh>;
    if (kind == AttributeFixture::Grid) {
        vcg::tri::Grid<VCGMesh>(m, 12, 12, 2.0f, 2.0f);
        for (auto &v : m.vert) {
            v.P() -= vcg::Point3f(1, 1, 0);
            v.P().Z() = 0.35f * (1.0f - v.P().X() * v.P().X() - v.P().Y() * v.P().Y());
        }
    } else {
        vcg::tri::Sphere(m, 3);
        std::uint32_t h = 1;
        const auto next = [&h]() { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return float(double(h) / 2147483647.5 - 1.0); };
        for (auto &v : m.vert)
            v.P() += vcg::Point3f(next(), next(), next()) * 1e-6f;
    }
    if (kind == AttributeFixture::Defects) {
        // A hole around vertex 0, left unreferenced; ten duplicate vertices; five duplicate
        // faces; a zero-area face; a separate tetrahedron; three faces turned over.
        for (VCGFace &f : m.face)
            for (int k = 0; k < 3; ++k)
                if (!f.IsD() && f.V(k) == &m.vert[0])
                    A::DeleteFace(m, f);
        for (size_t fi = 700; fi < 770; fi += 7) {
            auto vi = A::AddVertices(m, 1);
            vi->P() = m.face[fi].V(0)->P();
            m.face[fi].V(0) = &*vi;
        }
        for (size_t fi = 300; fi < 355; fi += 11)
            if (!m.face[fi].IsD())
                A::AddFace(m, m.face[fi].V(0), m.face[fi].V(1), m.face[fi].V(2));
        A::AddFace(m, &m.vert[200], &m.vert[200], &m.vert[201]);
        const size_t b = m.vert.size();
        A::AddVertices(m, 4);
        m.vert[b].P() = vcg::Point3f(3, 3, 3);
        m.vert[b + 1].P() = vcg::Point3f(3.1f, 3, 3);
        m.vert[b + 2].P() = vcg::Point3f(3, 3.1f, 3);
        m.vert[b + 3].P() = vcg::Point3f(3, 3, 3.1f);
        for (const auto &t : { std::array<size_t, 3>{ 0, 2, 1 }, { 0, 1, 3 }, { 0, 3, 2 }, { 1, 2, 3 } })
            A::AddFace(m, &m.vert[b + t[0]], &m.vert[b + t[1]], &m.vert[b + t[2]]);
        for (size_t fi = 500; fi < 539; fi += 13)
            std::swap(m.face[fi].V(1), m.face[fi].V(2));
        A::CompactEveryVector(m);
    }

    m.vert.EnableTexCoord();
    m.face.EnableWedgeTexCoord();
    vcg::tri::UpdateBounding<VCGMesh>::Box(m);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(m);
    std::vector<float> vstored, fstored;
    for (VCGVertex &v : m.vert) {
        const vcg::Point3f &p = v.cP();
        v.C() = vcg::Color4b(channel(p.X()), channel(p.Y()), channel(p.Z()), 255);
        v.Q() = p.X();
        v.T() = vcg::TexCoord2f(uOf(p), 0.5f + 0.4f * p.Y());
        v.ClearS();
        if (p.X() > 0)
            v.SetS();
        vstored.push_back(-p.X());
    }
    for (VCGFace &f : m.face) {
        const vcg::Point3f c = centroid(f);
        f.C() = vcg::Color4b(channel(c.X()), channel(c.Y()), channel(c.Z()), 255);
        f.Q() = c.Y();
        f.ClearS();
        if (c.X() > 0)
            f.SetS();
        for (int k = 0; k < 3; ++k) {
            f.WT(k) = vcg::TexCoord2f(uOf(f.cP(k)), 0.5f + 0.4f * f.cP(k).Y());
            f.WT(k).N() = 0;
            // A texture seam and a near seam for the merging filters, on the defect fixture.
            if (kind == AttributeFixture::Defects)
                f.WT(k).U() += c.X() > 0.5f ? 0.002f : c.Y() > 0.5f ? 1e-5f : 0.f;
            // A loop of selected face edges around the equator, for the cutting filters.
            if (std::abs(f.cP(k).Z()) < 0.12f && std::abs(f.cP((k + 1) % 3).Z()) < 0.12f)
                f.SetFaceEdgeS(k);
        }
        fstored.push_back(-c.Y());
    }
    MeshScalars::store(m, MeshScalars::Element::Vertex, "vstored", vstored);
    MeshScalars::store(m, MeshScalars::Element::Face, "fstored", fstored);
}

std::unique_ptr<Document> buildAttributeDocument(AttributeFixture kind)
{
    using vcg::tri::io::Mask;
    constexpr int mask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | Mask::IOM_FACEINDEX
        | Mask::IOM_FACENORMAL | Mask::IOM_VERTCOLOR | Mask::IOM_VERTQUALITY | Mask::IOM_FACECOLOR
        | Mask::IOM_FACEQUALITY | Mask::IOM_VERTTEXCOORD | Mask::IOM_WEDGTEXCOORD;
    auto doc = std::make_unique<Document>();
    doc->setSuppressUndo(true);
    VCGMesh mesh;
    buildAttributeMesh(mesh, kind);
    const int first = doc->addMesh(mesh, QStringLiteral("fixture"), mask);
    for (auto &v : mesh.vert)
        v.P().X() += 0.5f;
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    doc->addMesh(mesh, QStringLiteral("fixture offset"), mask);
    attachTexture(doc->mesh(0), 0, QColor(180, 140, 100));
    attachTexture(doc->mesh(1), 0, QColor(180, 140, 100));
    doc->setCurrentMeshIndex(first);
    return doc;
}

// Values against what they should be: empty when they follow it (equal to within 1% of the
// range, or correlated above 0.9 -- interpolated, resampled), else what is wrong with them.
QString attributeProblem(const std::vector<double> &got, const std::vector<double> &want)
{
    if (got.empty())
        return {};
    const auto [gmin, gmax] = std::minmax_element(got.begin(), got.end());
    const auto [wmin, wmax] = std::minmax_element(want.begin(), want.end());
    if (*gmax - *gmin < 1e-9 && *wmax - *wmin > 1e-6)
        return QStringLiteral("reset to %1").arg(*gmin);
    const double range = std::max(1e-9, *wmax - *wmin);
    double err = 0, mg = 0, mw = 0;
    int far = 0;
    for (size_t i = 0; i < got.size(); ++i) {
        err += std::abs(got[i] - want[i]);
        mg += got[i];
        mw += want[i];
        // An element a few hundred others hide in the averages below: one a filter added and left
        // with whatever the allocation gave it.
        far += std::abs(got[i] - want[i]) > 0.2 * range;
    }
    if (far > 0)
        return QStringLiteral("%1 of %2 elements far from their value").arg(far).arg(got.size());
    const double n = double(got.size());
    mg /= n;
    mw /= n;
    if (err / (n * range) < 0.01)
        return {};
    double sgw = 0, sgg = 0, sww = 0;
    for (size_t i = 0; i < got.size(); ++i) {
        sgw += (got[i] - mg) * (want[i] - mw);
        sgg += (got[i] - mg) * (got[i] - mg);
        sww += (want[i] - mw) * (want[i] - mw);
    }
    const double r = sgw / std::sqrt(std::max(1e-30, sgg * sww));
    return r > 0.9 ? QString() : QStringLiteral("not derived from the input (r = %1)").arg(r, 0, 'f', 2);
}

// Where a default does nothing to a 642-vertex sphere, a value that does.
const QHash<QString, MeshFilterParameterValues> &attributeSweepParameters()
{
    static const QHash<QString, MeshFilterParameterValues> table = {
        { QStringLiteral("remesh_by_intrinsic_delaunay_sampling_rematching"), { { QStringLiteral("targetVertexCount"), 200 } } },
        { QStringLiteral("cut_along_crease_edges"), { { QStringLiteral("angleDeg"), 5.0 } } },
        { QStringLiteral("reconstruct_surface_by_ball_pivoting_gruber"), { { QStringLiteral("ballRadius"), 0.15 } } },
        { QStringLiteral("split_vertices_by_attribute_seam"), { { QStringLiteral("TexcoordMode"), QStringLiteral("wedge") } } },
    };
    return table;
}

// FV filters no fixture of the sweep makes act, each with the reason. Like
// expectedRefusals(), it fails in both directions: a listed filter that acts is reported.
const QHash<QString, QString> &attributeSweepExempt()
{
    static const QHash<QString, QString> table = {
        { QStringLiteral("remove_isolated_folded_faces_by_edge_flip"),
          QStringLiteral("refuses any mesh with wedge texture coordinates, which every fixture has") },
        { QStringLiteral("orient_faces_consistently_vcglib"),
          QStringLiteral("consistent on the sphere and grid; refuses the non-manifold defect fixture") },
        { QStringLiteral("close_holes"),
          QStringLiteral("no hole in the sphere; refuses the non-manifold defect fixture") },
        { QStringLiteral("convert_to_pure_triangles"), QStringLiteral("needs a polygonal mesh") },
        { QStringLiteral("embed_polyline_in_surface"), QStringLiteral("needs a polyline layer") },
        { QStringLiteral("flip_edges_by_curvature"), QStringLiteral("no flip improves the fixtures at the defaults") },
        { QStringLiteral("simplify_marching_cubes_mesh_by_edge_collapse"),
          QStringLiteral("refuses every fixture: none lies on a marching-cubes grid") },
    };
    return table;
}

} // namespace

class FilterSmokeTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void runsOrRefuses_data();
    void runsOrRefuses();
    void survivesDegenerateInput_data() { runsOrRefuses_data(); }
    void survivesDegenerateInput();
    void keepsOrDropsAttributes_data();
    void keepsOrDropsAttributes();
    void cleanupTestCase();

private:
    // Outcome of one attempt on one rung.
    struct Attempt {
        bool success = false;
        bool refused = false; // the filter itself declined, and said why
        QString error;
        QString undoError;    // it ran, but undo did not restore it or lost a custom attribute
    };
    Attempt attempt(Fixture f, const QString &filterId);

    // Filter keys are plugin id + filter id, so they do not depend on the document.
    // Resolving them once matters: filterInfos() rebuilds and re-resolves every
    // descriptor in the registry, which at six attempts per filter dominated the
    // run time of the whole sweep.
    QHash<QString, QString> m_keyById;
    QHash<QString, MeshFilterOutputDomain> m_outputDomainById;
    QHash<QString, QStringList> m_modifiesById, m_dropsById;

    QStringList m_ladderReport;
    int m_ran = 0;
    int m_refused = 0;
    // Where the filters' default output files land: the working directory, for the
    // generated rungs, and the raster rung's copied project.
    QTemporaryDir m_scratch;
    QString m_startDirectory;
};

void FilterSmokeTests::initTestCase()
{
    QVERIFY(m_scratch.isValid());
    const QDir fixture(QStringLiteral(TEST_SOURCE_DIR "/tests/sample_mesh/gargoyle_small"));
    for (const QString &name : fixture.entryList(QDir::Files))
        QVERIFY(QFile::copy(fixture.filePath(name), m_scratch.filePath(name)));
    g_rasterProject = m_scratch.filePath(QStringLiteral("gargoyle.mlp"));
    m_startDirectory = QDir::currentPath();
    QVERIFY(QDir::setCurrent(m_scratch.path()));

    Document probe;
    const std::vector<Document::FilterInfo> infos = probe.filterInfos();
    QVERIFY2(!infos.empty(), "filter registry is empty");
    for (const auto &info : infos) {
        m_keyById.insert(info.descriptor.id, info.key);
        m_outputDomainById.insert(info.descriptor.id, info.descriptor.outputDomain);
        m_modifiesById.insert(info.descriptor.id, info.descriptor.outputModifies);
        m_dropsById.insert(info.descriptor.id, info.descriptor.outputDrops);
    }
}

void FilterSmokeTests::runsOrRefuses_data()
{
    QTest::addColumn<QString>("filterId");

    Document probe;
    for (const auto &info : probe.filterInfos()) {
        if (info.descriptor.inputDomain != MeshFilterInputDomain::SingleMesh)
            continue;
        QTest::newRow(qPrintable(info.descriptor.id)) << info.descriptor.id;
    }
}

// One attempt: a fresh document at this rung, the filter run with defaults, and the
// result checked against what its descriptor promises to produce.
FilterSmokeTests::Attempt FilterSmokeTests::attempt(Fixture f, const QString &filterId)
{
    Attempt out;
    const QString key = m_keyById.value(filterId);
    if (key.isEmpty()) {
        out.error = QStringLiteral("not registered");
        return out;
    }
    const MeshFilterOutputDomain outputDomain =
        m_outputDomainById.value(filterId, MeshFilterOutputDomain::Information);

    std::unique_ptr<Document> doc = buildDocument(f);
    // Custom attributes live in the mesh but outside its elements, so neither an attribute
    // layer nor a snapshot whose cache key did not move sees them: undo has to take them
    // away and redo bring them back, which needs VA/FA declared and a type deepCopyMesh carries.
    doc->setSuppressUndo(false);
    const auto attributeNames = [&doc] {
        QStringList names;
        for (int i = 0; i < doc->meshCount(); ++i) {
            const VCGMesh &m = doc->mesh(i).mesh;
            for (const auto *set : {&m.vert_attr, &m.face_attr, &m.edge_attr, &m.mesh_attr}) {
                const char kind = set == &m.vert_attr ? 'V' : set == &m.face_attr ? 'F'
                                : set == &m.edge_attr ? 'E' : 'M';
                for (const vcg::PointerToAttribute &a : *set)
                    if (!a._name.empty())
                        names << QStringLiteral("%1:%2:%3").arg(i).arg(QLatin1Char(kind))
                                     .arg(QString::fromStdString(a._name));
            }
        }
        return names.join(QLatin1Char(' '));
    };
    const QString attributesBefore = attributeNames();
    // What undo must put back: every layer's elements and the values they carry, hashed
    // apart per kind so a failure names it. Undo learns what a filter changed only from the
    // markers it calls, so a filter that rewrites normals and announces only scalars keeps
    // them rewritten after undo; this is where that shows.
    enum Part { Flags, Positions, Normals, Colors, Scalars, Topology, TexCoords, PartCount };
    const auto contents = [&doc] {
        std::array<std::uint64_t, PartCount> h;
        h.fill(1469598103934665603ull);
        // By value and field by field: TexCoord2 has padding bytes, which are not content.
        const auto mix = [&h](Part part, auto value) {
            const auto *bytes = reinterpret_cast<const unsigned char *>(&value);
            for (size_t i = 0; i < sizeof value; ++i)
                h[part] = (h[part] ^ bytes[i]) * 1099511628211ull;
        };
        const auto mixUv = [&mix](const vcg::TexCoord2f &t) {
            mix(TexCoords, t.U()); mix(TexCoords, t.V()); mix(TexCoords, t.N());
        };
        for (int i = 0; i < doc->meshCount(); ++i) {
            const VCGMesh &m = doc->mesh(i).mesh;
            const bool vt = m.vert.IsTexCoordEnabled(), wt = m.face.IsWedgeTexCoordEnabled();
            for (const VCGVertex &v : m.vert) {
                mix(Flags, v.IsD()); mix(Flags, v.IsS());
                mix(Positions, v.cP()); mix(Normals, v.cN()); mix(Colors, v.cC()); mix(Scalars, v.cQ());
                if (vt) mixUv(v.cT());
            }
            for (const VCGFace &f : m.face) {
                mix(Flags, f.IsD()); mix(Flags, f.IsS());
                mix(Normals, f.cN()); mix(Colors, f.cC()); mix(Scalars, f.cQ());
                for (int k = 0; k < 3 && !f.IsD(); ++k) {
                    mix(Topology, vcg::tri::Index(m, f.cV(k)));
                    if (wt) mixUv(f.cWT(k));
                }
            }
            for (const VCGEdge &e : m.edge) {
                mix(Colors, e.cC()); mix(Scalars, e.cQ());
            }
        }
        return h;
    };
    const auto contentsBefore = contents();
    const int currentBefore = doc->currentMeshIndex();
    const int verticesBefore = (currentBefore >= 0 && currentBefore < doc->meshCount())
        ? doc->mesh(currentBefore).mesh.VN()
        : 0;
    // runFilter validates the input domain itself and refuses with the same message
    // the menu would grey the entry out with, so the applicability check is left to it.
    const MeshFilterRunResult result = doc->runFilter(key, {});
    if (!result.success) {
        out.error = result.errorMessage;
        out.refused = !out.error.trimmed().isEmpty();
        if (out.error.trimmed().isEmpty())
            out.error = QStringLiteral("<refused without an error message>");
        return out;
    }

    // A filter that says it creates meshes has to have created one with something
    // in it; "succeeded and produced nothing" is the failure mode this catches.
    if (outputDomain == MeshFilterOutputDomain::NewMeshes) {
        if (result.newMeshIndices.isEmpty()) {
            out.error = QStringLiteral("reported success but created no layer");
            return out;
        }
        int vertices = 0;
        for (int index : result.newMeshIndices) {
            if (index >= 0 && index < doc->meshCount())
                vertices += doc->mesh(index).mesh.VN();
        }
        if (vertices <= 0) {
            out.error = QStringLiteral("reported success but the new layer is empty");
            return out;
        }
    }

    // The same failure mode from the other direction: a filter that edits the current
    // layer must not quietly consume it. `trim_surface_by_scalar_isovalue` did exactly
    // that on a mesh with no per-vertex scalar -- every vertex read 0.0, the default
    // threshold is 0.0, and the layer was emptied and reported as a success. A filter
    // whose honest answer is "nothing survives" should refuse and say so.
    if (outputDomain == MeshFilterOutputDomain::ModifyCurrentMesh && verticesBefore > 0) {
        const int currentAfter = doc->currentMeshIndex();
        const int verticesAfter = (currentAfter >= 0 && currentAfter < doc->meshCount())
            ? doc->mesh(currentAfter).mesh.VN()
            : 0;
        if (verticesAfter <= 0) {
            out.error = QStringLiteral("reported success but emptied the current layer");
            return out;
        }
    }

    out.success = true;
    if (doc->canUndo()) {
        doc->undo();
        const auto undone = contents();
        static const char *names[PartCount] = {"selection or deletion", "positions", "normals",
                                               "colors", "scalars", "topology", "texture coordinates"};
        QStringList differ;
        for (size_t k = 0; k < undone.size(); ++k)
            if (undone[k] != contentsBefore[k])
                differ << QLatin1String(names[k]);
        if (!differ.isEmpty())
            out.undoError = QStringLiteral("undo did not restore the %1: the filter changed "
                                           "them without a marker that says so")
                                .arg(differ.join(QStringLiteral(", ")));
        doc->redo();
    }
    const QString attributesAfter = attributeNames();
    if (attributesAfter != attributesBefore) {
        doc->undo();
        const QString undone = attributeNames();
        doc->redo();
        const QString redone = attributeNames();
        if (undone != attributesBefore || redone != attributesAfter)
            out.undoError = QStringLiteral("custom attributes before [%1], after the run [%2], "
                                           "after undo [%3], after redo [%4]")
                                .arg(attributesBefore, attributesAfter, undone, redone);
    }
    return out;
}

void FilterSmokeTests::runsOrRefuses()
{
    QFETCH(QString, filterId);

    // A sweep that runs three hundred algorithms will eventually meet one that
    // crashes, and Qt Test names the function but not the data row, so the run
    // dies without saying which filter or which input did it. Set
    // MESHLAB2_SMOKE_TRACE=1 to get a breadcrumb before every attempt.
    const bool trace = qEnvironmentVariableIsSet("MESHLAB2_SMOKE_TRACE");

    QStringList refusals;
    for (Fixture f : fixtureLadder()) {
        if (trace) {
            QTextStream(stderr) << "attempting " << filterId << " on "
                                << fixtureName(f) << '\n' << Qt::flush;
        }
        const Attempt a = attempt(f, filterId);
        if (a.success) {
            m_ladderReport << QStringLiteral("%1\t%2").arg(fixtureName(f), filterId);
            ++m_ran;
            QVERIFY2(a.undoError.isEmpty(),
                     qPrintable(QStringLiteral("%1 on the '%2' fixture: %3")
                                    .arg(filterId, fixtureName(f), a.undoError)));
            // A filter listed as un-runnable that now runs means the table is stale.
            QVERIFY2(!expectedRefusals().contains(filterId),
                     qPrintable(QStringLiteral("%1 is listed in kExpectedRefusals (\"%2\") but "
                                               "runs on the '%3' fixture; remove the entry")
                                    .arg(filterId, expectedRefusals().value(filterId),
                                         fixtureName(f))));
            return;
        }
        refusals << QStringLiteral("%1: %2").arg(fixtureName(f), a.error.simplified());
    }

    ++m_refused;
    m_ladderReport << QStringLiteral("none\t%1").arg(filterId);
    QVERIFY2(expectedRefusals().contains(filterId) || buildDependent().contains(filterId),
             qPrintable(QStringLiteral("%1 runs on no fixture and is not listed in "
                                       "kExpectedRefusals. Either build it an input, or add it "
                                       "with a reason.\n  %2")
                            .arg(filterId, refusals.join(QStringLiteral("\n  ")))));
}

// Every filter once more, on the poorest input there is: one open, flat triangle.
// Not a rung -- running here proves no requirement, so nothing is recorded -- but
// the half of the contract that holds for any input is checked: run, or refuse with
// a message, and never crash, hang, or report success having produced nothing. The
// closed sphere the ladder starts from hid all of these: Doo-Sabin segfaulted,
// Remove Isolated Components by Face Count leaked a missing-component error, and
// both volume samplers looped forever on a mesh with no inside.
void FilterSmokeTests::survivesDegenerateInput()
{
    QFETCH(QString, filterId);
    if (qEnvironmentVariableIsSet("MESHLAB2_SMOKE_TRACE"))
        QTextStream(stderr) << "attempting " << filterId << " on triangle\n" << Qt::flush;
    if (slowOnDegenerateInput().contains(filterId))
        QSKIP(qPrintable(slowOnDegenerateInput().value(filterId)));

    const Attempt a = attempt(Fixture::Triangle, filterId);
    QVERIFY2(a.success || a.refused,
             qPrintable(QStringLiteral("%1 on a single triangle: %2").arg(filterId, a.error)));
}

void FilterSmokeTests::keepsOrDropsAttributes_data()
{
    QTest::addColumn<QString>("filterId");
    Document probe;
    for (const auto &info : probe.filterInfos()) {
        const MeshFilterDescriptor &d = info.descriptor;
        if (d.outputDomain == MeshFilterOutputDomain::ModifyCurrentMesh && d.outputModifies.contains(QStringLiteral("FV")))
            QTest::newRow(qPrintable(d.id)) << d.id;
    }
}

// Every FV filter on the attribute fixtures, the first that it changes: each attribute it neither
// computes nor drops must follow the function it was written from, each it drops must be gone.
void FilterSmokeTests::keepsOrDropsAttributes()
{
    QFETCH(QString, filterId);
    const auto signature = [](const VCGMesh &m) {
        std::uint64_t h = 1469598103934665603ull;
        const auto mix = [&h](auto value) {
            const auto *b = reinterpret_cast<const unsigned char *>(&value);
            for (size_t i = 0; i < sizeof value; ++i)
                h = (h ^ b[i]) * 1099511628211ull;
        };
        for (const VCGVertex &v : m.vert)
            if (!v.IsD())
                mix(v.cP());
        for (const VCGFace &f : m.face)
            if (!f.IsD())
                for (int k = 0; k < 3; ++k)
                    mix(vcg::tri::Index(m, f.cV(k)));
        return h;
    };

    std::unique_ptr<Document> doc;
    QString fixture;
    QStringList attempts;
    bool acted = false;
    for (const AttributeFixture kind : { AttributeFixture::Sphere, AttributeFixture::Defects, AttributeFixture::Grid }) {
        fixture = kind == AttributeFixture::Sphere ? QStringLiteral("sphere")
            : kind == AttributeFixture::Defects    ? QStringLiteral("defects")
                                                   : QStringLiteral("grid");
        doc = buildAttributeDocument(kind);
        const std::uint64_t before = signature(doc->mesh(0).mesh);
        const MeshFilterRunResult r = doc->runFilter(m_keyById.value(filterId), attributeSweepParameters().value(filterId));
        if (!r.success) {
            attempts << QStringLiteral("%1: %2").arg(fixture, r.errorMessage.simplified());
            continue;
        }
        if ((acted = signature(doc->mesh(0).mesh) != before))
            break;
        attempts << QStringLiteral("%1: no change").arg(fixture);
    }
    if (attributeSweepExempt().contains(filterId)) {
        QVERIFY2(!acted, qPrintable(QStringLiteral("%1 is listed in attributeSweepExempt() but changes the '%2' "
                                                   "fixture; remove the entry").arg(filterId, fixture)));
        QSKIP(qPrintable(attributeSweepExempt().value(filterId)));
    }
    QVERIFY2(acted, qPrintable(QStringLiteral("%1 changes no fixture of the attribute sweep: build it one, or "
                                              "list it in attributeSweepExempt() with a reason.\n  %2")
                                   .arg(filterId, attempts.join(QStringLiteral("\n  ")))));

    using vcg::tri::io::Mask;
    using E = MeshScalars::Element;
    const Document::MeshEntry &e = doc->mesh(0);
    const VCGMesh &m = e.mesh;
    const QStringList &computed = m_modifiesById.value(filterId), &dropped = m_dropsById.value(filterId);
    QStringList problems;
    // flag: the layer claims the attribute; storage: its values exist.
    const auto check = [&](const QString &code, bool flag, bool storage, auto values) {
        if (computed.contains(code))
            return;
        if (dropped.contains(code)) {
            if (flag || storage)
                problems << code + QStringLiteral(": declared in outputDrops but still on the layer");
            return;
        }
        if (!flag || !storage) {
            problems << code + (flag || storage ? QStringLiteral(": the flag and the storage disagree")
                                                : QStringLiteral(": removed without being declared in outputDrops"));
            return;
        }
        std::vector<double> got, want;
        values(got, want);
        const QString problem = attributeProblem(got, want);
        if (!problem.isEmpty())
            problems << code + QStringLiteral(": ") + problem;
    };
    const auto vertices = [&m](auto f) { for (const VCGVertex &v : m.vert) if (!v.IsD()) f(v); };
    const auto faces = [&m](auto f) { for (const VCGFace &fc : m.face) if (!fc.IsD()) f(fc); };
    const auto stored = [&m](E element, const char *name, auto wantOf) {
        return [&m, element, name, wantOf](std::vector<double> &got, std::vector<double> &want) {
            const std::vector<float> values = MeshScalars::storedValues(m, element, name);
            for (size_t i = 0; i < values.size(); ++i) {
                const bool deleted = element == E::Vertex ? m.vert[i].IsD() : m.face[i].IsD();
                if (!deleted) {
                    got.push_back(values[i]);
                    want.push_back(wantOf(i));
                }
            }
        };
    };

    const bool vc = e.ioMask & Mask::IOM_VERTCOLOR, fc = e.ioMask & Mask::IOM_FACECOLOR;
    check(QStringLiteral("VC"), vc, vc, [&](auto &got, auto &want) { vertices([&](const VCGVertex &v) {
        got.push_back(v.cC()[0]); want.push_back(channel(v.cP().X())); }); });
    const bool vq = MeshScalars::hasCurrent(e, E::Vertex), fq = MeshScalars::hasCurrent(e, E::Face);
    check(QStringLiteral("VQ"), vq, vq, [&](auto &got, auto &want) { vertices([&](const VCGVertex &v) {
        got.push_back(v.cQ()); want.push_back(v.cP().X()); }); });
    const bool va = MeshScalars::storedNames(m, E::Vertex).contains(QStringLiteral("vstored"));
    check(QStringLiteral("VA"), va, va, stored(E::Vertex, "vstored", [&m](size_t i) { return -m.vert[i].cP().X(); }));
    check(QStringLiteral("VT"), e.ioMask & Mask::IOM_VERTTEXCOORD, m.vert.IsTexCoordEnabled(),
          [&](auto &got, auto &want) { vertices([&](const VCGVertex &v) {
              got.push_back(v.cT().U()); want.push_back(uOf(v.cP())); }); });
    check(QStringLiteral("FC"), fc, fc, [&](auto &got, auto &want) { faces([&](const VCGFace &f) {
        got.push_back(f.cC()[0]); want.push_back(channel(centroid(f).X())); }); });
    check(QStringLiteral("FQ"), fq, fq, [&](auto &got, auto &want) { faces([&](const VCGFace &f) {
        got.push_back(f.cQ()); want.push_back(centroid(f).Y()); }); });
    const bool fa = MeshScalars::storedNames(m, E::Face).contains(QStringLiteral("fstored"));
    check(QStringLiteral("FA"), fa, fa, stored(E::Face, "fstored", [&m](size_t i) { return -centroid(m.face[i]).Y(); }));
    check(QStringLiteral("WT"), e.ioMask & Mask::IOM_WEDGTEXCOORD, m.face.IsWedgeTexCoordEnabled(),
          [&](auto &got, auto &want) { faces([&](const VCGFace &f) {
              for (int k = 0; k < 3; ++k) {
                  got.push_back(f.cWT(k).U());
                  want.push_back(uOf(f.cP(k)));
              } }); });

    // Selection: kept on the elements that survive, new ones unselected -- so nothing selected
    // that the fixture did not select, give or take the elements a remesh moved across x = 0.
    const auto selection = [&](const QString &code, auto forEach, auto wanted) {
        if (computed.contains(code))
            return;
        int total = 0, selected = 0, wrong = 0;
        forEach([&](const auto &el) {
            ++total;
            selected += el.IsS();
            wrong += el.IsS() && !wanted(el);
        });
        if (dropped.contains(code) && selected > 0)
            problems << code + QStringLiteral(": declared in outputDrops but %1 elements are still selected").arg(selected);
        else if (wrong > std::max(2, total / 10))
            problems << code + QStringLiteral(": %1 of %2 elements selected that were not").arg(wrong).arg(total);
    };
    selection(QStringLiteral("VS"), vertices, [](const VCGVertex &v) { return v.cP().X() > 0; });
    selection(QStringLiteral("FS"), faces, [](const VCGFace &f) { return centroid(f).X() > 0; });

    QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("%1 on the '%2' fixture:\n  %3")
                                                .arg(filterId, fixture, problems.join(QStringLiteral("\n  ")))));
}

// The rung each filter needed is the evidence for declaring its real input
// requirement in the manifest, so it is printed rather than thrown away.
void FilterSmokeTests::cleanupTestCase()
{
    // Out of the scratch directory before it is removed; Windows cannot delete a working directory.
    QDir::setCurrent(m_startDirectory);
    std::sort(m_ladderReport.begin(), m_ladderReport.end());
    // Written straight to stdout rather than through qInfo(): some of the filters
    // this sweep runs reconfigure Qt logging on the way past, and the report is the
    // one piece of output worth more than the pass/fail line.
    QTextStream report(stdout);
    report << "\nfixture\tfilter\n" << m_ladderReport.join(QLatin1Char('\n')) << '\n'
           << m_ran << " filters ran, " << m_refused << " refused on every fixture\n"
           << Qt::flush;
}

QTEST_MAIN(FilterSmokeTests)
#include "test_filter_smoke.moc"
