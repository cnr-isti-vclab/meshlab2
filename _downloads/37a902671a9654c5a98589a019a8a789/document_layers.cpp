#include "document_internal.h"
#include "meshscalars.h"
#include "textureassociationutils.h"

#include <vcg/complex/algorithms/clean.h>

#include <algorithm>

using namespace DocumentInternal;

int Document::indexOfMeshId(std::uint64_t id) const
{
    if (id == 0)
        return -1;
    for (int i = 0; i < meshCount(); ++i) {
        if (mesh(i).meshId == id)
            return i;
    }
    return -1;
}

void Document::removeMesh(int index)
{
    if (index < 0 || index >= meshCount())
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Remove Mesh"));

    const QString meshName = mesh(index).name;
    const std::uint64_t meshId = mesh(index).meshId;
    int newCurrent = m_currentMeshIndex;
    if (m_currentMeshIndex == index) {
        if (meshCount() == 1)
            newCurrent = -1;
        else
            newCurrent = (index < meshCount() - 1) ? index : (meshCount() - 2);
    } else if (m_currentMeshIndex > index) {
        newCurrent = m_currentMeshIndex - 1;
    }

    m_meshes.erase(m_meshes.begin() + index);
    m_gpuCache->purgeMesh(meshId);
    writeLog(tr("Removed mesh '%1'").arg(meshName), LogSource::Application);
    emit meshRemoved(index);
    setCurrentMeshIndexInternal(newCurrent, m_currentLayerKind == CurrentLayerKind::Mesh);
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::moveMesh(int from, int to)
{
    if (from < 0 || from >= meshCount() || to < 0 || to >= meshCount() || from == to)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Move Layer"));

    // The entries are heap objects, so moving the pointers leaves every address -- and the
    // GPU resources and caches keyed by them or by the id -- as it was.
    const std::uint64_t currentId =
        (m_currentMeshIndex >= 0) ? mesh(m_currentMeshIndex).meshId : 0;
    std::unique_ptr<MeshEntry> entry = std::move(m_meshes[std::size_t(from)]);
    const QString name = entry->name;
    m_meshes.erase(m_meshes.begin() + from);
    m_meshes.insert(m_meshes.begin() + to, std::move(entry));

    writeLog(tr("Moved layer '%1' from position %2 to %3").arg(name).arg(from).arg(to),
             LogSource::Application);
    emit meshMoved(from, to);
    if (currentId != 0)
        setCurrentMeshIndexInternal(indexOfMeshId(currentId), m_currentLayerKind == CurrentLayerKind::Mesh);
    if (ownUndoStep)
        endUndoStep(true);
}

// Layer names are how a person tells one layer from another, so two layers must not
// carry the same one. Filters produced duplicates freely before this -- three convex
// hulls were three layers all called "Convex Hull" -- and the naming scheme makes it
// more likely still, since two hulls of the same source genuinely want the same name.
QString Document::uniqueMeshName(const QString &desired, int ignoreIndex) const
{
    const QString base = desired.trimmed();
    if (base.isEmpty())
        return base;

    const auto taken = [this, ignoreIndex](const QString &candidate) {
        for (int i = 0; i < int(m_meshes.size()); ++i) {
            if (i != ignoreIndex && m_meshes[std::size_t(i)]->name == candidate)
                return true;
        }
        return false;
    };

    if (!taken(base))
        return base;
    for (int suffix = 2; suffix < 100000; ++suffix) {
        const QString candidate = QStringLiteral("%1 %2").arg(base).arg(suffix);
        if (!taken(candidate))
            return candidate;
    }
    return base;
}


void Document::setGeneratedMeshName(int index, const QString &name)
{
    if (index < 0 || index >= meshCount())
        return;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;
    MeshEntry &entry = mesh(index);
    if (entry.name == trimmed)
        return;
    entry.name = trimmed;
    emit meshDataChanged(index);
}

int Document::addMesh(const VCGMesh &meshData, const QString &name, int ioMask)
{
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Add Mesh"));

    auto entry = std::make_unique<MeshEntry>();
    // deepCopyMesh copies only live elements, so meshes added through the
    // document API enter already compact.
    deepCopyMesh(meshData, entry->mesh);
    vcg::tri::UpdateBounding<VCGMesh>::Box(entry->mesh);

    entry->meshId = m_nextMeshId++;
    entry->geometryRevision = m_nextGeometryRevision++;
    entry->materialRevision = m_nextGeometryRevision++;
    entry->transform.setToIdentity();
    entry->ioMask = ioMask;
    entry->sourcePath.clear();
    entry->name = uniqueMeshName(
        name.trimmed().isEmpty() ? tr("Mesh %1").arg(meshCount() + 1) : name.trimmed());

    for (const std::string &rawTextureName : entry->mesh.textures) {
        const QString texturePath = QString::fromStdString(rawTextureName).trimmed();
        if (texturePath.isEmpty())
            continue;
        entry->textureFilePaths.push_back(texturePath);
        entry->textureFileNames.push_back(QFileInfo(texturePath).fileName());
    }
    syncTextureAssetsFromLegacyAssociation(*entry);
    entry->materialSet = normalizeMaterialSet(entry->sourcePath, MeshIOMaterialSet{}, entry->mesh);

    const int newIndex = meshCount();
    m_meshes.push_back(std::move(entry));
    refreshMeshPolygonFaceCount(newIndex);
    writeLog(tr("Added mesh '%1' (%2 vertices, %3 faces, %4 edges)")
                 .arg(this->mesh(newIndex).name)
                 .arg(this->mesh(newIndex).mesh.VN())
                 .arg(this->mesh(newIndex).mesh.FN())
                 .arg(this->mesh(newIndex).mesh.EN()),
        LogSource::Application);
    emit meshAdded(newIndex);
    setCurrentMeshIndex(newIndex);

    if (ownUndoStep)
        endUndoStep(true);
    return newIndex;
}

int Document::duplicateMesh(int sourceIndex, const QString &newName)
{
    if (sourceIndex < 0 || sourceIndex >= meshCount())
        return -1;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Duplicate Mesh"));

    const MeshEntry &src = mesh(sourceIndex);
    const QString srcName = src.name;
    auto dst = std::make_unique<MeshEntry>();
    copyMeshEntryMetadata(src, *dst);
    deepCopyMesh(src.mesh, dst->mesh);
    dst->meshId = m_nextMeshId++;
    dst->geometryRevision = m_nextGeometryRevision++;
    dst->materialRevision = m_nextGeometryRevision++;
    dst->sourcePath.clear();
    dst->loadOptions.clear();
    dst->name = newName.trimmed().isEmpty() ? tr("%1 copy").arg(src.name) : newName.trimmed();

    const int newIndex = meshCount();
    m_meshes.push_back(std::move(dst));
    writeLog(
        tr("Duplicated mesh '%1' as '%2'")
            .arg(srcName)
            .arg(mesh(newIndex).name),
        LogSource::Application);
    emit meshAdded(newIndex);
    setCurrentMeshIndex(newIndex);

    if (ownUndoStep)
        endUndoStep(true);
    return newIndex;
}

int Document::loadRasterImage(const QString &filename)
{
    const QString normalizedFilename = filename.trimmed();
    if (normalizedFilename.isEmpty())
        return -1;

    QImage image;
    QString imageError;
    if (!TextureAssociationUtils::readImageFile(normalizedFilename, image, imageError)) {
        writeLog(imageError, LogSource::Application, LogLevel::Warning);
        return -1;
    }

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep) {
        ScriptAction sa;
        sa.kind = QStringLiteral("load_raster");
        sa.filePaths = QStringList{normalizedFilename};
        beginUndoStep(tr("Open Raster"), sa);
    }

    const int index = addRasterImage(
        image,
        QFileInfo(normalizedFilename).fileName(),
        normalizedFilename);

    if (ownUndoStep)
        endUndoStep(index >= 0);

    return index;
}


int Document::addRaster(const RasterEntry &rasterData)
{
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Add Raster"));

    auto entry = std::make_unique<RasterEntry>(rasterData);
    normalizeRasterEntry(*entry, rasterCount());
    entry->rasterId = m_nextRasterId++;
    // Raster revisions draw from the document's counter, as mesh revisions do, so that two
    // undo branches never give one raster the same revision for different contents: a
    // restore keeps a live raster whose revisions match the state's.
    entry->imageRevision = m_nextGeometryRevision++;
    entry->cameraRevision = m_nextGeometryRevision++;

    const int newIndex = rasterCount();
    m_rasters.push_back(std::move(entry));
    if (!m_bulkLoading) {
        emit rasterAdded(newIndex);
        setCurrentRasterIndex(newIndex);
    }

    if (ownUndoStep)
        endUndoStep(true);
    return newIndex;
}

int Document::addRasterImage(
    const QImage &image,
    const QString &name,
    const QString &sourcePath,
    const CameraShot &shot)
{
    if (image.isNull())
        return -1;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Add Raster"));

    RasterPlane plane;
    plane.semantic = RasterPlaneSemantic::RGBA;
    plane.name = name.trimmed().isEmpty()
        ? QFileInfo(sourcePath).fileName()
        : name.trimmed();
    plane.sourcePath = sourcePath.trimmed();
    plane.size = image.size();
    plane.image = image;
    // A caller that names a file hands over the image that file holds.
    if (plane.hasSourcePath())
        plane.sourceImageKey = image.cacheKey();

    RasterEntry entry;
    entry.name = plane.name;
    entry.sourcePath = sourcePath.trimmed();
    entry.visible = true;
    entry.shot = shot;
    entry.currentPlaneIndex = 0;
    entry.planes.push_back(std::move(plane));

    const int index = addRaster(entry);

    if (ownUndoStep)
        endUndoStep(index >= 0);
    return index;
}

void Document::removeRaster(int index)
{
    if (index < 0 || index >= rasterCount())
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Remove Raster"));

    const QString rasterName = raster(index).name;
    int newCurrent = m_currentRasterIndex;
    if (m_currentRasterIndex == index) {
        if (rasterCount() == 1)
            newCurrent = -1;
        else
            newCurrent = (index < rasterCount() - 1) ? index : (rasterCount() - 2);
    } else if (m_currentRasterIndex > index) {
        newCurrent = m_currentRasterIndex - 1;
    }

    m_rasters.erase(m_rasters.begin() + index);
    writeLog(tr("Removed raster '%1'").arg(rasterName), LogSource::Application);
    emit rasterRemoved(index);
    setCurrentRasterIndexInternal(newCurrent, m_currentLayerKind == CurrentLayerKind::Raster);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::moveRaster(int from, int to)
{
    if (from < 0 || from >= rasterCount() || to < 0 || to >= rasterCount() || from == to)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Move Raster"));

    const std::uint64_t currentId =
        (m_currentRasterIndex >= 0) ? raster(m_currentRasterIndex).rasterId : 0;
    std::unique_ptr<RasterEntry> entry = std::move(m_rasters[std::size_t(from)]);
    const QString name = entry->name;
    m_rasters.erase(m_rasters.begin() + from);
    m_rasters.insert(m_rasters.begin() + to, std::move(entry));

    writeLog(tr("Moved raster '%1' from position %2 to %3").arg(name).arg(from).arg(to),
             LogSource::Application);
    emit rasterMoved(from, to);
    if (currentId != 0) {
        for (int i = 0; i < rasterCount(); ++i) {
            if (raster(i).rasterId == currentId) {
                setCurrentRasterIndexInternal(i, m_currentLayerKind == CurrentLayerKind::Raster);
                break;
            }
        }
    }
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::clearAllLayers()
{
    for (const auto &entry : m_meshes)
        m_gpuCache->purgeMesh(entry->meshId);
    m_meshes.clear();
    m_rasters.clear();
    m_currentMeshIndex = -1;
    m_currentRasterIndex = -1;
    m_currentLayerKind = CurrentLayerKind::None;
    // The sets name layers that are no longer there, and are as much the project as they.
    const bool hadSets = !m_visibilitySets.empty();
    m_visibilitySets.clear();
    emit meshRemoved(-1);
    emit rasterRemoved(-1);
    if (hadSets)
        emit visibilitySetsChanged();
    m_projectFilePath.clear();
    setDirectory({});
    m_storedMeshes.clear();
    m_storedImages.clear();
    // And the unit is what was said of those layers.
    if (m_unit != LengthUnit::Unknown) {
        m_unit = LengthUnit::Unknown;
        emit unitChanged();
    }
    // And so is the origin.
    setOrigin(std::nullopt);
}

QMatrix4x4 Document::meshTransform(int index) const
{
    if (index < 0 || index >= meshCount()) {
        QMatrix4x4 identity;
        identity.setToIdentity();
        return identity;
    }
    return mesh(index).transform;
}

void Document::setMeshTransform(
    int index,
    const QMatrix4x4 &transform,
    const QString &contextMessage)
{
    if (index < 0 || index >= meshCount())
        return;
    MeshEntry &entry = mesh(index);
    if (entry.transform == transform)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Modify Mesh Transform"));

    entry.transform = transform;
    if (!contextMessage.trimmed().isEmpty()) {
        writeLog(contextMessage.trimmed(), LogSource::Application);
    } else {
        writeLog(tr("Mesh transform updated: '%1'").arg(entry.name), LogSource::Application);
    }
    emit meshDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setMeshColor(int index, const vcg::Color4b &color)
{
    if (index < 0 || index >= meshCount())
        return;
    MeshEntry &entry = mesh(index);
    if (entry.mesh.C() == color)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Set Mesh Color"));

    entry.mesh.C() = color;
    emit meshDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::transformMeshGeometry(VCGMesh &mesh, const QMatrix4x4 &matrix)
{
    // The inverse transpose, not the linear part: the two agree only for rotations, mirrors
    // and uniform scales, and a point cloud scaled along one axis keeps no other normals.
    const QMatrix3x3 normalMatrix = matrix.normalMatrix();
    for (VCGVertex &v : mesh.vert) {
        if (v.IsD())
            continue;
        const QVector3D p = matrix.map(QVector3D(v.cP()[0], v.cP()[1], v.cP()[2]));
        v.P() = vcg::Point3f(p.x(), p.y(), p.z());
        const vcg::Point3f &n = v.cN();
        const vcg::Point3f moved(
            normalMatrix(0, 0) * n[0] + normalMatrix(0, 1) * n[1] + normalMatrix(0, 2) * n[2],
            normalMatrix(1, 0) * n[0] + normalMatrix(1, 1) * n[1] + normalMatrix(1, 2) * n[2],
            normalMatrix(2, 0) * n[0] + normalMatrix(2, 1) * n[1] + normalMatrix(2, 2) * n[2]);
        const float squaredNorm = moved.SquaredNorm();
        if (squaredNorm > 1e-20f)
            v.N() = moved / std::sqrt(squaredNorm);
    }
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    if (mesh.FN() > 0)
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
}

void Document::freezeMeshTransform(int index, const QString &contextMessage)
{
    if (index < 0 || index >= meshCount())
        return;
    MeshEntry &entry = mesh(index);
    if (entry.transform.isIdentity())
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Freeze Matrix"));

    transformMeshGeometry(entry.mesh, entry.transform);
    // Reset here rather than through setMeshTransform, so the change is logged once, by
    // markMeshGeometryChanged, which emits the same meshDataChanged.
    entry.transform = QMatrix4x4();
    markMeshGeometryChanged(
        index,
        contextMessage.trimmed().isEmpty()
            ? tr("Froze the matrix of '%1' into its vertices").arg(entry.name)
            : contextMessage);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setMeshVisible(int index, bool visible)
{
    if (index < 0 || index >= meshCount())
        return;
    MeshEntry &entry = mesh(index);
    if (entry.visible == visible)
        return;
    entry.visible = visible;
    emit meshVisibilityChanged(index, visible);
}

int Document::indexOfVisibilitySet(const QString &name) const
{
    for (int i = 0; i < int(m_visibilitySets.size()); ++i) {
        if (m_visibilitySets[i].name == name)
            return i;
    }
    return -1;
}

std::vector<int> Document::visibilitySetMeshIndices(int index) const
{
    std::vector<int> indices;
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return indices;
    const std::vector<std::uint64_t> &ids = m_visibilitySets[index].meshIds;
    for (int i = 0; i < meshCount(); ++i) {
        if (std::find(ids.begin(), ids.end(), mesh(i).meshId) != ids.end())
            indices.push_back(i);
    }
    return indices;
}

std::vector<std::uint64_t> Document::visibleMeshIds() const
{
    std::vector<std::uint64_t> ids;
    for (const auto &entry : m_meshes) {
        if (entry->visible)
            ids.push_back(entry->meshId);
    }
    return ids;
}

// The four edits of the sets are undo steps, with the usual guard: one made inside a step that is
// open already (a project load, a script) belongs to that step.
int Document::addVisibilitySet(const QString &name, std::vector<std::uint64_t> meshIds)
{
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Add Visibility Set"));
    m_visibilitySets.push_back({ name, std::move(meshIds) });
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
    return int(m_visibilitySets.size()) - 1;
}

QString Document::uniqueVisibilitySetName(const QString &desired) const
{
    const QString base = desired.trimmed();
    const auto taken = [this](const QString &candidate) {
        return std::any_of(m_visibilitySets.begin(), m_visibilitySets.end(),
                           [&candidate](const VisibilitySet &set) { return set.name == candidate; });
    };
    if (base.isEmpty() || !taken(base))
        return base;
    for (int suffix = 2; suffix < 100000; ++suffix) {
        const QString candidate = QStringLiteral("%1 %2").arg(base).arg(suffix);
        if (!taken(candidate))
            return candidate;
    }
    return base;
}

void Document::updateVisibilitySet(int index)
{
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return;
    const std::vector<std::uint64_t> ids = visibleMeshIds();
    if (m_visibilitySets[index].meshIds == ids)
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Redefine Visibility Set"));
    m_visibilitySets[index].meshIds = ids;
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::addToVisibilitySet(int index, const std::vector<std::uint64_t> &meshIds)
{
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return;
    std::vector<std::uint64_t> ids = m_visibilitySets[index].meshIds;
    for (const std::uint64_t id : meshIds) {
        if (std::find(ids.begin(), ids.end(), id) == ids.end())
            ids.push_back(id);
    }
    if (ids.size() == m_visibilitySets[index].meshIds.size())
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Add to Visibility Set"));
    m_visibilitySets[index].meshIds = std::move(ids);
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::removeFromVisibilitySet(int index, const std::vector<std::uint64_t> &meshIds)
{
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return;
    std::vector<std::uint64_t> ids = m_visibilitySets[index].meshIds;
    ids.erase(std::remove_if(ids.begin(), ids.end(), [&meshIds](std::uint64_t id) {
                  return std::find(meshIds.begin(), meshIds.end(), id) != meshIds.end();
              }),
              ids.end());
    if (ids.size() == m_visibilitySets[index].meshIds.size())
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Remove from Visibility Set"));
    m_visibilitySets[index].meshIds = std::move(ids);
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::renameVisibilitySet(int index, const QString &name)
{
    const QString trimmed = name.trimmed();
    if (index < 0 || index >= int(m_visibilitySets.size()) || trimmed.isEmpty()
        || m_visibilitySets[index].name == trimmed)
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Rename Visibility Set"));
    m_visibilitySets[index].name = trimmed;
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::removeVisibilitySet(int index)
{
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Delete Visibility Set"));
    m_visibilitySets.erase(m_visibilitySets.begin() + index);
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::moveVisibilitySet(int from, int to)
{
    const int count = int(m_visibilitySets.size());
    if (from < 0 || from >= count || to < 0 || to >= count || from == to)
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Move Visibility Set"));
    VisibilitySet moved = std::move(m_visibilitySets[from]);
    m_visibilitySets.erase(m_visibilitySets.begin() + from);
    m_visibilitySets.insert(m_visibilitySets.begin() + to, std::move(moved));
    emit visibilitySetsChanged();
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::showVisibilitySet(int index, bool addToVisible)
{
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return;
    const std::vector<std::uint64_t> &ids = m_visibilitySets[index].meshIds;
    for (int i = 0; i < meshCount(); ++i) {
        const bool inSet = std::find(ids.begin(), ids.end(), mesh(i).meshId) != ids.end();
        setMeshVisible(i, inSet || (addToVisible && mesh(i).visible));
    }
}

bool Document::visibilitySetIsShown(int index) const
{
    if (index < 0 || index >= int(m_visibilitySets.size()))
        return false;
    const std::vector<std::uint64_t> &ids = m_visibilitySets[index].meshIds;
    for (const auto &entry : m_meshes) {
        const bool inSet = std::find(ids.begin(), ids.end(), entry->meshId) != ids.end();
        if (entry->visible != inSet)
            return false;
    }
    return true;
}

void Document::setRasterVisible(int index, bool visible)
{
    if (index < 0 || index >= rasterCount())
        return;
    RasterEntry &entry = raster(index);
    if (entry.visible == visible)
        return;
    entry.visible = visible;
    emit rasterVisibilityChanged(index, visible);
}

void Document::setMeshName(int index, const QString &name)
{
    if (index < 0 || index >= meshCount())
        return;

    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;

    MeshEntry &entry = mesh(index);
    if (entry.name == trimmed)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Rename Mesh"));

    const QString oldName = entry.name;
    entry.name = trimmed;
    writeLog(
        tr("Renamed mesh '%1' to '%2'").arg(oldName, entry.name),
        LogSource::Application);
    emit meshDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setRasterName(int index, const QString &name)
{
    if (index < 0 || index >= rasterCount())
        return;

    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;

    RasterEntry &entry = raster(index);
    if (entry.name == trimmed)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Rename Raster"));

    const QString oldName = entry.name;
    entry.name = trimmed;
    writeLog(
        tr("Renamed raster '%1' to '%2'").arg(oldName, entry.name),
        LogSource::Application);
    emit rasterDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setRasterShot(int index, const CameraShot &shot, const QString &contextMessage)
{
    if (index < 0 || index >= rasterCount())
        return;

    RasterEntry &entry = raster(index);
    if (entry.shot.toVcgShot() == shot.toVcgShot())
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Modify Raster Camera"));

    entry.shot = shot;
    entry.cameraRevision = m_nextGeometryRevision++;
    if (!contextMessage.trimmed().isEmpty()) {
        writeLog(contextMessage.trimmed(), LogSource::Application);
    } else {
        writeLog(tr("Raster camera updated: '%1'").arg(entry.name), LogSource::Application);
    }
    emit rasterDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setRasterLens(int index, const CameraLens &lens, const QString &contextMessage)
{
    if (index < 0 || index >= rasterCount())
        return;

    RasterEntry &entry = raster(index);
    if (entry.lens == lens)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Modify Raster Lens"));

    entry.lens = lens;
    // Planes made in memory, or saved from it, are in the camera's frame and stay as they are
    for (RasterPlane &plane : entry.planes) {
        if (plane.hasSourcePath() && !plane.sourceUndistorted)
            plane.image = QImage();
    }
    entry.cameraRevision = m_nextGeometryRevision++;
    entry.imageRevision = m_nextGeometryRevision++;
    writeLog(contextMessage.trimmed().isEmpty() ? tr("Raster lens updated: '%1'").arg(entry.name)
                                                : contextMessage.trimmed(),
             LogSource::Application);
    emit rasterDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setCurrentRasterIndex(int index)
{
    setCurrentRasterIndexInternal(index, true);
}

void Document::setCurrentRasterPlaneIndex(int rasterIndex, int planeIndex)
{
    if (rasterIndex < 0 || rasterIndex >= rasterCount())
        return;
    RasterEntry &entry = raster(rasterIndex);
    if (planeIndex < 0 || planeIndex >= int(entry.planes.size()))
        return;
    if (entry.currentPlaneIndex == planeIndex)
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Select Raster Plane"));

    entry.currentPlaneIndex = planeIndex;
    writeLog(
        tr("Raster '%1': selected plane %2").arg(entry.name).arg(planeIndex),
        LogSource::Application);
    emit rasterDataChanged(rasterIndex);

    if (ownUndoStep)
        endUndoStep(true);
}

void Document::setCurrentRasterIndexInternal(int index, bool makeCurrentLayer)
{
    const int normalizedIndex = (index >= 0 && index < rasterCount()) ? index : -1;
    const CurrentLayerKind nextLayerKind =
        (normalizedIndex >= 0) ? CurrentLayerKind::Raster : CurrentLayerKind::None;
    const bool rasterChanged = (m_currentRasterIndex != normalizedIndex);
    const bool layerChanged =
        makeCurrentLayer
        && (m_currentLayerKind != nextLayerKind
            || (nextLayerKind == CurrentLayerKind::Raster && m_currentRasterIndex != normalizedIndex));
    if (!rasterChanged && !layerChanged)
        return;
    m_currentRasterIndex = normalizedIndex;
    if (makeCurrentLayer)
        m_currentLayerKind = nextLayerKind;
    if (rasterChanged)
        emit currentRasterChanged(m_currentRasterIndex);
    if (layerChanged)
        emit currentLayerChanged(m_currentLayerKind, m_currentRasterIndex);
}

void Document::ensureRasterPlaneImage(const RasterEntry &raster, RasterPlane &plane)
{
    if (!plane.image.isNull())
        return;
    if (plane.sourcePath.trimmed().isEmpty())
        return;
    QString imageError;
    if (!TextureAssociationUtils::readImageFile(plane.sourcePath, plane.image, imageError))
        return;
    if (!plane.sourceUndistorted)
        plane.image = raster.shot.undistortImage(plane.image, raster.lens);
    plane.size = plane.image.size();
    plane.sourceImageKey = plane.image.cacheKey();
}

void Document::markRasterImageChanged(int index, const QString &contextMessage)
{
    if (index < 0 || index >= rasterCount())
        return;

    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Modify Raster Image"));

    RasterEntry &entry = raster(index);
    entry.imageRevision = m_nextGeometryRevision++;
    if (!contextMessage.trimmed().isEmpty()) {
        writeLog(contextMessage.trimmed(), LogSource::Application);
    } else {
        writeLog(tr("Raster image updated: '%1'").arg(entry.name), LogSource::Application);
    }
    emit rasterDataChanged(index);

    if (ownUndoStep)
        endUndoStep(true);
}

// The key must be namespaced with the owning plugin's id. Two plugins choosing the same
// bare key would otherwise overwrite each other's data with no diagnostic at all.
static bool layerDataKeyIsNamespaced(const QString &ownerKey)
{
    const int slash = ownerKey.indexOf(QLatin1Char('/'));
    return slash > 0 && slash < ownerKey.size() - 1;
}

void Document::setLayerData(int meshIndex, const QString &ownerKey, LayerDataPtr data)
{
    if (meshIndex < 0 || meshIndex >= meshCount())
        return;
    if (!layerDataKeyIsNamespaced(ownerKey)) {
        writeLog(tr("Layer data key '%1' is not namespaced as '<pluginId>/<name>'; ignored.")
                     .arg(ownerKey),
                 LogSource::Application, LogLevel::Warning);
        return;
    }
    if (data)
        mesh(meshIndex).pluginData[ownerKey] = std::move(data);
    else
        mesh(meshIndex).pluginData.erase(ownerKey);
}

LayerDataPtr Document::layerData(int meshIndex, const QString &ownerKey) const
{
    if (meshIndex < 0 || meshIndex >= meshCount())
        return {};
    const auto &map = mesh(meshIndex).pluginData;
    const auto it = map.find(ownerKey);
    return it == map.end() ? LayerDataPtr{} : it->second;
}

void Document::clearLayerData(int meshIndex, const QString &ownerKey)
{
    if (meshIndex < 0 || meshIndex >= meshCount())
        return;
    mesh(meshIndex).pluginData.erase(ownerKey);
}

void Document::markMeshGeometryChanged(int index, const QString &contextMessage)
{
    if (index < 0 || index >= meshCount())
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Modify Mesh Geometry"));
    MeshEntry &entry = mesh(index);
    entry.geometryRevision = m_nextGeometryRevision++;
    // Plugin intermediates are derived from the geometry, so by default they do not
    // outlive a change to it; one that genuinely does says so for itself.
    for (auto it = entry.pluginData.begin(); it != entry.pluginData.end();) {
        if (it->second && it->second->survivesGeometryChange()) {
            ++it;
        } else {
            writeLog(tr("Dropped layer data '%1' on '%2': its geometry changed.")
                         .arg(it->first, entry.name),
                     LogSource::Application, LogLevel::Debug);
            it = entry.pluginData.erase(it);
        }
    }
    if (!contextMessage.trimmed().isEmpty()) {
        writeLog(contextMessage.trimmed(), LogSource::Application);
    } else {
        writeLog(tr("Mesh geometry updated: '%1'").arg(entry.name), LogSource::Application);
    }
    emit meshDataChanged(index);
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::refreshMeshPolygonFaceCount(int index, bool fauxEdgesModified)
{
    if (index < 0 || index >= meshCount())
        return;

    MeshEntry &entry = mesh(index);
    const int polygonBit = vcg::tri::io::Mask::IOM_BITPOLYGONAL;
    if ((entry.ioMask & polygonBit) == 0 && !fauxEdgesModified) {
        entry.polygonFaceCount = -1;
        return;
    }

    // The large-polygon count also credits the vertices hidden inside a polygon (all their edges
    // faux): a polygon stored as a fan around such a vertex, as Voronoi cells are, counts as
    // zero polygons under CountBitPolygons.
    const int count = vcg::tri::Clean<VCGMesh>::CountBitLargePolygons(entry.mesh);
    if (fauxEdgesModified && count == entry.mesh.FN()) {
        entry.ioMask &= ~polygonBit;
        entry.polygonFaceCount = -1;
    } else {
        entry.ioMask |= polygonBit;
        entry.polygonFaceCount = count;
    }
}

void Document::markMeshMaterialChanged(int index, const QString &contextMessage)
{
    if (index < 0 || index >= meshCount())
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(tr("Modify Mesh Material"));
    MeshEntry &entry = mesh(index);
    entry.materialRevision = m_nextGeometryRevision++;
    if (!contextMessage.trimmed().isEmpty()) {
        writeLog(contextMessage.trimmed(), LogSource::Application);
    } else {
        writeLog(tr("Mesh material updated: '%1'").arg(entry.name), LogSource::Application);
    }
    emit meshDataChanged(index);
    if (ownUndoStep)
        endUndoStep(true);
}

void Document::markMeshSelectionChanged(int index, const QString &contextMessage)
{
    markMeshAttributeChanged(index, &MeshEntry::selectionRevision, tr("Change Selection"),
                             contextMessage, tr("Selection changed on '%1'"));
}

void Document::markMeshColorChanged(int index, const QString &contextMessage)
{
    markMeshAttributeChanged(index, &MeshEntry::colorRevision, tr("Change Colors"),
                             contextMessage, tr("Colors changed on '%1'"));
}

void Document::markMeshScalarChanged(int index, const QString &contextMessage)
{
    markMeshAttributeChanged(index, &MeshEntry::scalarRevision, tr("Change Scalars"),
                             contextMessage, tr("Scalars changed on '%1'"));
}

// A change confined to one attribute layer moves only that layer's revision, so the next
// undo state shares the geometry copy and the GPU buffers that do not show it stay.
void Document::markMeshAttributeChanged(int index, std::uint64_t MeshEntry::*revision,
                                        const QString &stepLabel, const QString &contextMessage,
                                        const QString &defaultMessage)
{
    if (index < 0 || index >= meshCount())
        return;
    const bool ownUndoStep = !m_undoManager->isRestoring() && !m_undoManager->isStepActive();
    if (ownUndoStep)
        beginUndoStep(stepLabel);
    MeshEntry &entry = mesh(index);
    entry.*revision = m_nextGeometryRevision++;
    writeLog(contextMessage.trimmed().isEmpty() ? defaultMessage.arg(entry.name)
                                                : contextMessage.trimmed(),
             LogSource::Application);
    // The selection has a signal of its own, which keeps the heavy meshDataChanged
    // consumers (filter menu and panel rebuilds) out of the selection path; colors and
    // scalars are data the views draw.
    if (revision == &MeshEntry::selectionRevision)
        emit meshSelectionChanged(index);
    else
        emit meshDataChanged(index);
    if (ownUndoStep)
        endUndoStep(true);
}

namespace {

// A layer stores an element class only where its values differ from the undo geometry
// copy's, so a vertex-only color step does not also store every face color. An empty
// vector means "the copy's values". The copy has the live mesh's elements: a layer is
// captured and applied only against a copy with the same geometry revision, and live
// meshes are compact, so [0, n) covers every element.
template <typename Elements, typename Get>
bool sameAsCopy(const Elements &live, const Elements &copy, size_t n, Get get)
{
    if (live.size() != copy.size())
        return false;
    for (size_t i = 0; i < n; ++i) {
        if (!(get(live, i) == get(copy, i)))
            return false;
    }
    return true;
}

template <typename T, typename Elements, typename Get>
void captureValues(std::vector<T> &values, const Elements &live, const Elements &copy, size_t n, Get get)
{
    if (sameAsCopy(live, copy, n, get))
        return;
    values.resize(n);
    for (size_t i = 0; i < n; ++i)
        values[i] = get(live, i);
}

// Selection: one bit per element, LSB-first within each word.
template <typename Elements, typename Get>
void captureBits(std::vector<std::uint32_t> &bits, const Elements &live, const Elements &copy, size_t n, Get get)
{
    if (sameAsCopy(live, copy, n, get))
        return;
    bits.assign((n + 31) / 32, 0);
    for (size_t i = 0; i < n; ++i) {
        if (get(live, i))
            bits[i / 32] |= 1u << unsigned(i % 32);
    }
}

template <typename T, typename Elements, typename Get, typename Set>
void applyValues(const std::vector<T> &values, Elements &live, const Elements &copy, size_t n, Get get, Set set)
{
    if (values.empty()) {
        if (live.size() == copy.size()) {
            for (size_t i = 0; i < n; ++i)
                set(live, i, get(copy, i));
        }
        return;
    }
    // Clamp, so a count mismatch would corrupt values rather than memory.
    for (size_t i = 0; i < std::min(n, values.size()); ++i)
        set(live, i, values[i]);
}

template <typename Elements, typename Get, typename Set>
void applyBits(const std::vector<std::uint32_t> &bits, Elements &live, const Elements &copy, size_t n, Get get, Set set)
{
    if (bits.empty()) {
        applyValues(std::vector<bool>(), live, copy, n, get, set);
        return;
    }
    for (size_t i = 0; i < n; ++i)
        set(live, i, i / 32 < bits.size() && (bits[i / 32] & (1u << unsigned(i % 32))));
}

std::uint32_t packColor(const vcg::Color4b &c)
{
    return (std::uint32_t(c[0]) << 24) | (std::uint32_t(c[1]) << 16)
         | (std::uint32_t(c[2]) << 8)  | std::uint32_t(c[3]);
}

vcg::Color4b unpackColor(std::uint32_t v)
{
    return vcg::Color4b(
        (unsigned char)((v >> 24) & 0xFF), (unsigned char)((v >> 16) & 0xFF),
        (unsigned char)((v >> 8) & 0xFF),  (unsigned char)(v & 0xFF));
}

// How each class is read and written, shared by vertices, faces and polyline edges. The
// per-face edge flags of a triangle mesh are three bits per face, indexed 3 * face + edge.
const auto isSelected = [](const auto &e, size_t i) { return e[i].IsS(); };
const auto setSelected = [](auto &e, size_t i, bool s) { s ? e[i].SetS() : e[i].ClearS(); };
const auto isEdgeSelected = [](const auto &f, size_t i) { return f[i / 3].IsFaceEdgeS(int(i % 3)); };
const auto setEdgeSelected = [](auto &f, size_t i, bool s) {
    s ? f[i / 3].SetFaceEdgeS(int(i % 3)) : f[i / 3].ClearFaceEdgeS(int(i % 3));
};
const auto color = [](const auto &e, size_t i) { return packColor(e[i].cC()); };
const auto setColor = [](auto &e, size_t i, std::uint32_t c) { e[i].C() = unpackColor(c); };
const auto scalar = [](const auto &e, size_t i) { return e[i].cQ(); };
const auto setScalar = [](auto &e, size_t i, float q) { e[i].Q() = q; };

// The named scalars that are not current, as captureValues does the current one: each by name,
// its values dropped where they equal the copy's scalar of that name.
void captureNamedScalars(MeshAttributeLayer &layer, const VCGMesh &m, const VCGMesh &copy)
{
    layer.namedScalarsCaptured = true;
    for (const MeshScalars::Element element : MeshScalars::kElements) {
        auto &out = layer.namedScalars[size_t(element)];
        for (const QString &name : MeshScalars::storedNames(m, element)) {
            MeshAttributeLayer::NamedScalar s { name.toStdString(), {} };
            s.values = MeshScalars::storedValues(m, element, s.name);
            if (s.values == MeshScalars::storedValues(copy, element, s.name))
                s.values.clear();
            out.push_back(std::move(s));
        }
    }
}

// Leave `m` with exactly the named scalars the layer lists, or the copy's without a capture.
void applyNamedScalars(VCGMesh &m, const MeshAttributeLayer &layer, const VCGMesh &copy)
{
    for (const MeshScalars::Element element : MeshScalars::kElements) {
        std::vector<MeshAttributeLayer::NamedScalar> wanted;
        if (layer.namedScalarsCaptured) {
            wanted = layer.namedScalars[size_t(element)];
        } else {
            for (const QString &name : MeshScalars::storedNames(copy, element))
                wanted.push_back({ name.toStdString(), {} });
        }
        QStringList keep;
        for (const auto &s : wanted)
            keep << QString::fromStdString(s.name);
        for (const QString &name : MeshScalars::storedNames(m, element)) {
            if (!keep.contains(name))
                MeshScalars::removeStored(m, element, name.toStdString());
        }
        for (const auto &s : wanted) {
            MeshScalars::store(m, element, s.name,
                               s.values.empty() ? MeshScalars::storedValues(copy, element, s.name)
                                                : s.values);
        }
    }
}

} // namespace

MeshAttributeLayer DocumentInternal::captureAttributeValues(const VCGMesh &m, std::uint32_t kinds,
                                                            const VCGMesh &copy)
{
    MeshAttributeLayer layer;
    layer.kinds = kinds;
    const size_t vn = size_t(std::max(0, m.VN()));
    const size_t fn = size_t(std::max(0, m.FN()));
    const size_t en = size_t(std::max(0, m.EN()));

    if (kinds & MeshAttributeSelection) {
        captureBits(layer.vertexSelectionBits, m.vert, copy.vert, vn, isSelected);
        captureBits(layer.faceSelectionBits, m.face, copy.face, fn, isSelected);
        captureBits(layer.edgeSelectionBits, m.edge, copy.edge, en, isSelected);
        captureBits(layer.faceEdgeSelectionBits, m.face, copy.face, 3 * fn, isEdgeSelected);
    }
    if (kinds & MeshAttributeColor) {
        captureValues(layer.vertexColors, m.vert, copy.vert, vn, color);
        captureValues(layer.faceColors, m.face, copy.face, fn, color);
        captureValues(layer.edgeColors, m.edge, copy.edge, en, color);
    }
    if (kinds & MeshAttributeScalar) {
        captureValues(layer.vertexScalars, m.vert, copy.vert, vn, scalar);
        captureValues(layer.faceScalars, m.face, copy.face, fn, scalar);
        captureValues(layer.edgeScalars, m.edge, copy.edge, en, scalar);
        captureNamedScalars(layer, m, copy);
    }
    return layer;
}

void DocumentInternal::applyAttributeValues(VCGMesh &m, const MeshAttributeLayer &layer,
                                            const VCGMesh &copy)
{
    const size_t vn = size_t(std::max(0, m.VN()));
    const size_t fn = size_t(std::max(0, m.FN()));
    const size_t en = size_t(std::max(0, m.EN()));

    if (layer.kinds & MeshAttributeSelection) {
        applyBits(layer.vertexSelectionBits, m.vert, copy.vert, vn, isSelected, setSelected);
        applyBits(layer.faceSelectionBits, m.face, copy.face, fn, isSelected, setSelected);
        applyBits(layer.edgeSelectionBits, m.edge, copy.edge, en, isSelected, setSelected);
        applyBits(layer.faceEdgeSelectionBits, m.face, copy.face, 3 * fn, isEdgeSelected, setEdgeSelected);
    }
    if (layer.kinds & MeshAttributeColor) {
        applyValues(layer.vertexColors, m.vert, copy.vert, vn, color, setColor);
        applyValues(layer.faceColors, m.face, copy.face, fn, color, setColor);
        applyValues(layer.edgeColors, m.edge, copy.edge, en, color, setColor);
    }
    if (layer.kinds & MeshAttributeScalar) {
        applyValues(layer.vertexScalars, m.vert, copy.vert, vn, scalar, setScalar);
        applyValues(layer.faceScalars, m.face, copy.face, fn, scalar, setScalar);
        applyValues(layer.edgeScalars, m.edge, copy.edge, en, scalar, setScalar);
        applyNamedScalars(m, layer, copy);
    }
}

void Document::setCurrentMeshIndex(int index)
{
    setCurrentMeshIndexInternal(index, true);
}

void Document::setCurrentMeshIndexInternal(int index, bool makeCurrentLayer)
{
    const int normalizedIndex = (index >= 0 && index < meshCount()) ? index : -1;
    const CurrentLayerKind nextLayerKind =
        (normalizedIndex >= 0) ? CurrentLayerKind::Mesh : CurrentLayerKind::None;
    const bool meshChanged = (m_currentMeshIndex != normalizedIndex);
    const bool layerChanged =
        makeCurrentLayer
        && (m_currentLayerKind != nextLayerKind
            || (nextLayerKind == CurrentLayerKind::Mesh && m_currentMeshIndex != normalizedIndex));
    if (!meshChanged && !layerChanged)
        return;
    m_currentMeshIndex = normalizedIndex;
    if (makeCurrentLayer)
        m_currentLayerKind = nextLayerKind;
    if (meshChanged)
        emit currentMeshChanged(m_currentMeshIndex);
    if (layerChanged)
        emit currentLayerChanged(m_currentLayerKind, m_currentMeshIndex);
}
