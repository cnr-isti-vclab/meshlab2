// Create Foldable Print around Core (Print&Fold): the model split into rigid panels around a
// convex core and unfolded flat about the core's edges. The geometry is vcglib's
// (vcg/complex/algorithms/core_split.h); this is the document side. See
// docs/design/proposals/print_and_fold.md.

#include "foldableprint.h"

#include "document.h"
#include "meshscalars.h"
#include <vcg/complex/algorithms/clean.h>
#include <vcg/complex/algorithms/core_split.h>
#include <vcg/complex/algorithms/stat.h>
#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/algorithms/update/position.h>
#include <wrap/io_trimesh/io_mask.h>

#include <cmath>
#include <memory>
#include <vector>

namespace {

using CoreSplit = vcg::tri::CoreSplit<VCGMesh>;

MeshFilterRunResult fail(const QString &message)
{
    MeshFilterRunResult result;
    result.errorMessage = message;
    return result;
}

// A copy of a layer in world coordinates, its matrix applied.
void copyToWorld(const Document::MeshEntry &entry, VCGMesh &out)
{
    vcg::tri::Append<VCGMesh, VCGMesh>::MeshCopyConst(out, entry.mesh);
    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(out);
    if (!entry.transform.isIdentity()) {
        vcg::Matrix44f m;
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                m.ElementAt(r, c) = entry.transform(r, c);
        vcg::tri::UpdatePosition<VCGMesh>::Matrix(out, m, false);
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(out);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(out);
}

// Why `mesh` is not a closed solid MeshLab can cut, or empty when it is one.
QString closedSolidError(VCGMesh &mesh, const QString &name)
{
    VCGMeshFFAdjScope ff(mesh);
    vcg::tri::UpdateTopology<VCGMesh>::FaceFace(mesh);
    int total = 0, borders = 0, nonManifold = 0;
    vcg::tri::Clean<VCGMesh>::CountEdgeNum(mesh, total, borders, nonManifold);
    if (borders > 0)
        return QObject::tr("'%1' is not closed: %2 border edge(s). Close its holes first (Close Holes).")
            .arg(name).arg(borders);
    if (nonManifold > 0)
        return QObject::tr("'%1' has %2 non-manifold edge(s). Repair them first (Repair Non-Manifold Edges).")
            .arg(name).arg(nonManifold);
    if (!vcg::tri::Clean<VCGMesh>::IsCoherentlyOrientedMesh(mesh))
        return QObject::tr("'%1' is not consistently oriented. Orient its faces first (Orient Faces Consistently).")
            .arg(name);
    if (vcg::tri::Stat<VCGMesh>::ComputeMeshVolume(mesh) <= 0)
        return QObject::tr("'%1' faces inward: its volume is negative. Invert its faces first (Invert Faces Orientation).")
            .arg(name);
    return {};
}

// The rotation taking `n` to +Z.
vcg::Matrix44f rotationToUp(const vcg::Point3f &n)
{
    const vcg::Point3f up(0, 0, 1);
    vcg::Point3f axis = n ^ up;
    vcg::Matrix44f r;
    r.SetIdentity();
    if (axis.Norm() > 1e-6f)
        r.SetRotateRad(std::atan2(axis.Norm(), n * up), axis.Normalize());
    else if (n * up < 0)
        r.SetRotateRad(std::acos(-1.0f), vcg::Point3f(1, 0, 0));
    return r;
}

} // namespace

MeshFilterRunResult createFoldablePrint(const FilterParams &params, Document &doc)
{
    const int modelIndex = doc.currentMeshIndex();
    const int coreIndex = params.getMesh(QStringLiteral("coreMesh"));
    if (coreIndex < 0 || coreIndex >= doc.meshCount() || coreIndex == modelIndex)
        return fail(QObject::tr("Choose as Core Mesh a convex layer other than the current one: a box made "
                                "with Create Hexahedron and placed inside the model, for instance."));
    const Document::MeshEntry &modelEntry = doc.mesh(modelIndex);
    const Document::MeshEntry &coreEntry = doc.mesh(coreIndex);
    const double clearance = params.getDouble(QStringLiteral("clearance"), 0.8);
    const bool largestRoot = params.getEnum(QStringLiteral("root")) == QStringLiteral("largest_face");
    const float fraction = float(std::clamp(params.getDouble(QStringLiteral("unfoldedFraction"), 1.0), 0.0, 1.0));

    VCGMesh model, coreMesh;
    copyToWorld(modelEntry, model);
    copyToWorld(coreEntry, coreMesh);
    if (const QString error = closedSolidError(model, modelEntry.name); !error.isEmpty())
        return fail(error);

    CoreSplit::Core core;
    {
        VCGMeshFFAdjScope ff(coreMesh);
        if (!CoreSplit::CoreFromConvexMesh(coreMesh, core))
            return fail(QObject::tr("'%1' is not a closed convex polyhedron facing outward, so it cannot be "
                                    "the core.").arg(coreEntry.name));
    }
    const float measured = CoreSplit::Clearance(model, coreMesh);
    if (measured < 0)
        return fail(QObject::tr("The core '%1' is not inside '%2': their surfaces cross, or the core lies "
                                "outside.").arg(coreEntry.name, modelEntry.name));
    if (measured < clearance)
        return fail(QObject::tr("The core comes %1 from the surface of '%2', less than the Clearance of %3: "
                                "the thinnest panel would be thinner than that. Shrink or move the core, or "
                                "lower Clearance (in the model's units, taken as millimetres).")
                        .arg(measured).arg(modelEntry.name).arg(clearance));

    const int faces = int(core.faces.size());
    int root = 0;
    for (int i = 1; i < faces; ++i) {
        const auto &f = core.faces[i], &best = core.faces[root];
        if (largestRoot ? f.area > best.area : f.plane.Direction().Z() < best.plane.Direction().Z())
            root = i;
    }

    // The panels, each a closed solid.
    std::vector<std::unique_ptr<VCGMesh>> panels(faces);
    // Volumes where the panels are made: a rigid motion keeps them, and Inertia sums in the
    // mesh's float, which rounds more coarsely once the net is laid out away from the origin.
    double printedVolume = 0;
    for (int i = 0; i < faces; ++i) {
        auto panel = std::make_unique<VCGMesh>();
        vcg::tri::PlanarCapReport report;
        bool kept = false;
        {
            VCGMeshFFAdjScope ff(*panel);
            kept = CoreSplit::Panel(model, core, i, *panel, vcg::PlanarRefinement(), &report);
        }
        if (report.open() > 0)
            return fail(QObject::tr("%n outline(s) of panel %1 could not be closed, so it would not be a solid. "
                                    "Repair self-intersections of '%2' first.", nullptr, report.open())
                            .arg(i).arg(modelEntry.name));
        if (kept) {
            printedVolume += vcg::tri::Stat<VCGMesh>::ComputeMeshVolume(*panel);
            panels[i] = std::move(panel);
        }
    }
    if (!panels[root])
        return fail(QObject::tr("The root face of the core has no panel: no part of '%1' lies outside it.")
                        .arg(modelEntry.name));

    // Fold, then stand the root panel on z = 0 with its outer side up, centred on the origin.
    const std::vector<int> tree = CoreSplit::NetTree(core, root);
    const std::vector<vcg::Matrix44f> pose = CoreSplit::Pose(core, tree, fraction);
    const vcg::Matrix44f place = rotationToUp(core.faces[root].plane.Direction());
    vcg::Box3f netBox;
    for (int i = 0; i < faces; ++i) {
        if (!panels[i])
            continue;
        vcg::tri::UpdatePosition<VCGMesh>::Matrix(*panels[i], place * pose[i], true);
        vcg::tri::UpdateBounding<VCGMesh>::Box(*panels[i]);
        netBox.Add(panels[i]->bbox);
    }
    vcg::Matrix44f shift;
    shift.SetTranslate(-netBox.Center().X(), -netBox.Center().Y(), -core.faces[root].plane.Offset());
    for (int i = 0; i < faces; ++i) {
        if (!panels[i])
            continue;
        vcg::tri::UpdatePosition<VCGMesh>::Matrix(*panels[i], shift, false);
        vcg::tri::UpdateBounding<VCGMesh>::Box(*panels[i]);
    }

    // Panels passing through each other at this pose. Folded, neighbouring walls coincide by
    // construction, so there is nothing to learn there.
    int colliding = -1;
    QStringList collisions;
    if (fraction > 0) {
        colliding = 0;
        const auto hinged = [&](int i, int j) {
            for (int f : { i, j })
                if (tree[f] >= 0) {
                    const auto &edge = core.edges[tree[f]];
                    if ((edge.f0 == i && edge.f1 == j) || (edge.f0 == j && edge.f1 == i))
                        return true;
                }
            return false;
        };
        for (int i = 0; i < faces; ++i)
            for (int j = i + 1; j < faces; ++j)
                if (panels[i] && panels[j] && CoreSplit::CountIntersectingFaces(*panels[i], *panels[j]) > 0) {
                    ++colliding;
                    collisions << (hinged(i, j) ? QObject::tr("%1-%2 (hinged)") : QStringLiteral("%1-%2")).arg(i).arg(j);
                }
    }

    VCGMesh out;
    int panelCount = 0;
    for (int i = 0; i < faces; ++i) {
        if (!panels[i])
            continue;
        ++panelCount;
        for (VCGFace &f : panels[i]->face)
            f.Q() = float(i);
        vcg::tri::Append<VCGMesh, VCGMesh>::Mesh(out, *panels[i]);
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(out);
    vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(out);

    using Mask = vcg::tri::io::Mask;
    const int carried = modelEntry.ioMask & (Mask::IOM_VERTCOLOR | Mask::IOM_FACECOLOR | Mask::IOM_VERTQUALITY);
    const int idx = doc.addMesh(out, {}, carried | Mask::IOM_VERTNORMAL | Mask::IOM_FACEQUALITY);
    if (idx < 0)
        return fail(QObject::tr("Failed to add the foldable print layer."));
    MeshScalars::carryNames(doc.mesh(idx), { &doc.mesh(modelIndex) });
    MeshScalars::nameCurrent(doc.mesh(idx), MeshScalars::Element::Face, QStringLiteral("panel"));

    const double modelVolume = vcg::tri::Stat<VCGMesh>::ComputeMeshVolume(model);
    const double coreVolume = vcg::tri::Stat<VCGMesh>::ComputeMeshVolume(coreMesh);
    MeshFilterRunResult result;
    result.success = true;
    result.documentModified = true;
    result.newMeshIndices = { idx };
    result.infoMessages << QObject::tr("%1 panels around a core of %2 faces, unfolded %3%; the core saves %4% of "
                                       "the volume.")
                               .arg(panelCount).arg(faces).arg(int(std::lround(fraction * 100)))
                               .arg(100.0 * coreVolume / modelVolume, 0, 'f', 1);
    if (colliding > 0)
        result.infoMessages << QObject::tr("%n pair(s) of panels pass through each other in this pose: %1.", nullptr,
                                           colliding).arg(collisions.join(QStringLiteral(", ")));
    const vcg::Box3f &box = doc.mesh(idx).mesh.bbox;
    result.outputValues["panels"] = panelCount;
    result.outputValues["core_faces"] = faces;
    result.outputValues["clearance"] = double(measured);
    result.outputValues["model_volume"] = modelVolume;
    result.outputValues["core_volume"] = coreVolume;
    result.outputValues["printed_volume"] = printedVolume;
    result.outputValues["saved_volume_fraction"] = coreVolume / modelVolume;
    result.outputValues["net_size"] = QVariantList{ box.DimX(), box.DimY(), box.DimZ() };
    if (colliding >= 0)
        result.outputValues["colliding_panel_pairs"] = colliding;
    return result;
}
