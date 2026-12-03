#include "document_internal.h"

namespace DocumentInternal {

Document *g_callbackDocument = nullptr;

QString summarizeLoadMask(int mask)
{
    using Mask = vcg::tri::io::Mask;

    QStringList attrs;
    auto addIf = [&attrs, mask](int bit, const QString &name) {
        if ((mask & bit) != 0)
            attrs.append(name);
    };

    addIf(Mask::IOM_VERTCOLOR, QStringLiteral("vertex color"));
    addIf(Mask::IOM_EDGECOLOR, QStringLiteral("edge color"));
    addIf(Mask::IOM_EDGEQUALITY, QStringLiteral("edge scalar"));
    addIf(Mask::IOM_FACECOLOR, QStringLiteral("face color"));
    addIf(Mask::IOM_VERTNORMAL, QStringLiteral("vertex normal"));
    addIf(Mask::IOM_FACENORMAL, QStringLiteral("face normal"));
    addIf(Mask::IOM_VERTTEXCOORD, QStringLiteral("vertex texcoord"));
    addIf(Mask::IOM_WEDGTEXCOORD, QStringLiteral("wedge texcoord"));
    addIf(Mask::IOM_WEDGTEXMULTI, QStringLiteral("multi texture index"));
    addIf(Mask::IOM_WEDGCOLOR, QStringLiteral("wedge color"));
    addIf(Mask::IOM_WEDGNORMAL, QStringLiteral("wedge normal"));
    addIf(Mask::IOM_VERTQUALITY, QStringLiteral("vertex scalar"));
    addIf(Mask::IOM_FACEQUALITY, QStringLiteral("face scalar"));
    addIf(Mask::IOM_VERTRADIUS, QStringLiteral("vertex radius"));
    addIf(Mask::IOM_EDGEINDEX, QStringLiteral("edge index"));
    addIf(Mask::IOM_BITPOLYGONAL, QStringLiteral("polygonal faces"));
    addIf(Mask::IOM_CAMERA, QStringLiteral("camera"));

    if (attrs.isEmpty())
        return QObject::tr("none");
    return attrs.join(QStringLiteral(", "));
}

QString resolveProjectEntryPath(const QString &projectFilePath, const QString &entryPath)
{
    const QString normalized = QDir::fromNativeSeparators(entryPath.trimmed());
    if (normalized.isEmpty())
        return {};
    const QFileInfo info(normalized);
    if (info.isAbsolute())
        return info.absoluteFilePath();
    // The writer makes the path relative as text (QDir::relativeFilePath), so it is undone as
    // text: left to the file system, the ".." would climb from wherever a symlinked folder
    // really is -- /var is /private/var on macOS -- and miss the file.
    return QDir::cleanPath(QFileInfo(projectFilePath).dir().filePath(normalized));
}

bool parseFloatList(const QString &text, int expectedCount, std::vector<float> &values)
{
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (parts.size() < expectedCount)
        return false;
    values.clear();
    values.reserve(size_t(expectedCount));
    for (int i = 0; i < expectedCount; ++i) {
        bool ok = false;
        const float value = parts.at(i).toFloat(&ok);
        if (!ok)
            return false;
        values.push_back(value);
    }
    return true;
}

QMatrix4x4 meshLabProjectMatrixToQt(const std::vector<float> &values)
{
    return QMatrix4x4(
        values[0], values[1], values[2], values[3],
        values[4], values[5], values[6], values[7],
        values[8], values[9], values[10], values[11],
        values[12], values[13], values[14], values[15]);
}

RasterPlaneSemantic rasterPlaneSemanticFromProject(const QString &semanticText)
{
    const QString semantic = semanticText.trimmed().toLower();
    if (semantic.isEmpty() || semantic == QStringLiteral("rgba") || semantic == QStringLiteral("rgb")
        || semantic == QStringLiteral("image") || semantic == QStringLiteral("color")) {
        return RasterPlaneSemantic::RGBA;
    }
    if (semantic == QStringLiteral("mask") || semantic == QStringLiteral("maskuint8"))
        return RasterPlaneSemantic::MaskUInt8;
    if (semantic == QStringLiteral("maskfloat"))
        return RasterPlaneSemantic::MaskFloat;
    if (semantic == QStringLiteral("depth") || semantic == QStringLiteral("depthfloat"))
        return RasterPlaneSemantic::DepthFloat;
    return RasterPlaneSemantic::RGBA;
}

bool parseMeshLabProjectFile(
    const QString &filename,
    std::vector<MeshLabProjectMeshEntry> &meshes,
    std::vector<MeshLabProjectRasterEntry> &rasters,
    std::vector<MeshLabProjectVisibilitySetEntry> &visibilitySets,
    LengthUnit &unit,
    std::optional<vcg::Point3d> &origin,
    QString &errorMessage)
{
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        errorMessage = QObject::tr("Cannot open project file '%1'").arg(filename);
        return false;
    }

    QXmlStreamReader xml(&file);
    MeshLabProjectMeshEntry *currentMesh = nullptr;
    MeshLabProjectRasterEntry *currentRaster = nullptr;

    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QStringView name = xml.name();
            if (name == QStringLiteral("MLMesh")) {
                MeshLabProjectMeshEntry mesh;
                const auto attrs = xml.attributes();
                mesh.label = attrs.value(QStringLiteral("label")).toString().trimmed();
                mesh.sourcePath = resolveProjectEntryPath(
                    filename,
                    attrs.value(QStringLiteral("filename")).toString());
                mesh.visible = attrs.value(QStringLiteral("visible")) != QStringLiteral("0");
                meshes.push_back(std::move(mesh));
                currentMesh = &meshes.back();
            } else if (name == QStringLiteral("MLMatrix44")) {
                if (currentMesh) {
                    std::vector<float> values;
                    const QString matrixText = xml.readElementText(QXmlStreamReader::SkipChildElements);
                    if (!parseFloatList(matrixText, 16, values)) {
                        errorMessage = QObject::tr("Invalid MLMatrix44 in project '%1'").arg(filename);
                        return false;
                    }
                    currentMesh->transform = meshLabProjectMatrixToQt(values);
                    currentMesh->hasTransform = true;
                }
            } else if (name == QStringLiteral("VisibilitySet")) {
                MeshLabProjectVisibilitySetEntry set;
                const auto attrs = xml.attributes();
                set.name = attrs.value(QStringLiteral("name")).toString().trimmed();
                const QStringList ordinals =
                    attrs.value(QStringLiteral("meshes")).toString().split(
                        QLatin1Char(' '), Qt::SkipEmptyParts);
                for (const QString &ordinal : ordinals) {
                    bool ok = false;
                    const int value = ordinal.toInt(&ok);
                    if (ok && value >= 0)
                        set.meshOrdinals.push_back(value);
                }
                visibilitySets.push_back(std::move(set));
            } else if (name == QStringLiteral("LengthUnit")) {
                unit = LengthUnits::fromSymbol(xml.attributes().value(QStringLiteral("name")).toString());
            } else if (name == QStringLiteral("Origin")) {
                const QXmlStreamAttributes attributes = xml.attributes();
                bool ok[3] = {};
                const vcg::Point3d point(attributes.value(QStringLiteral("x")).toDouble(&ok[0]),
                    attributes.value(QStringLiteral("y")).toDouble(&ok[1]),
                    attributes.value(QStringLiteral("z")).toDouble(&ok[2]));
                if (ok[0] && ok[1] && ok[2])
                    origin = point;
            } else if (name == QStringLiteral("MLRaster")) {
                MeshLabProjectRasterEntry raster;
                raster.label = xml.attributes().value(QStringLiteral("label")).toString().trimmed();
                rasters.push_back(std::move(raster));
                currentRaster = &rasters.back();
            } else if (name == QStringLiteral("VCGCamera")) {
                if (currentRaster) {
                    QString cameraError;
                    if (!CameraShot::readVcgCameraXml(
                            xml.attributes(), currentRaster->shot, currentRaster->lens, &cameraError)) {
                        errorMessage =
                            QObject::tr("Invalid VCGCamera in project '%1': %2")
                                .arg(filename, cameraError);
                        return false;
                    }
                }
            } else if (name == QStringLiteral("Plane")) {
                if (currentRaster) {
                    MeshLabProjectPlaneEntry plane;
                    const auto attrs = xml.attributes();
                    plane.name = attrs.value(QStringLiteral("fileName")).toString().trimmed();
                    plane.sourcePath = resolveProjectEntryPath(
                        filename,
                        attrs.value(QStringLiteral("fileName")).toString());
                    plane.semantic =
                        rasterPlaneSemanticFromProject(attrs.value(QStringLiteral("semantic")).toString());
                    plane.undistorted = attrs.value(QStringLiteral("undistorted")) == QStringLiteral("1");
                    currentRaster->planes.push_back(std::move(plane));
                }
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QStringView name = xml.name();
            if (name == QStringLiteral("MLMesh"))
                currentMesh = nullptr;
            else if (name == QStringLiteral("MLRaster"))
                currentRaster = nullptr;
        }
    }

    if (xml.hasError()) {
        errorMessage = QObject::tr("XML parse error in '%1': %2").arg(filename, xml.errorString());
        return false;
    }
    return true;
}

QString resolveTexturePath(const QString &meshFilePath, const QString &declaredTextureName, QStringList *guesses)
{
    bool guessed = false;
    if (const QString found = findTextureFile(meshFilePath, declaredTextureName, &guessed); !found.isEmpty()) {
        if (guessed && guesses)
            *guesses << QObject::tr("texture '%1' was not where the file says; found '%2'.")
                            .arg(declaredTextureName, QDir::toNativeSeparators(found));
        return found;
    }
    // Not found: where the file says, so that the missing file is named as it was declared.
    const QString normalizedName = QDir::fromNativeSeparators(declaredTextureName);
    QFileInfo textureInfo(normalizedName);
    if (textureInfo.isAbsolute())
        return textureInfo.absoluteFilePath();

    const QFileInfo meshInfo(meshFilePath);
    return meshInfo.dir().filePath(normalizedName);
}

MeshIOMaterialTextureRef normalizeMaterialTextureRef(
    const QString &meshFilePath,
    const MeshIOMaterialTextureRef &src,
    QStringList *guesses)
{
    MeshIOMaterialTextureRef dst = src;
    const QString name = src.fileName.trimmed();
    const QString path = src.filePath.trimmed();
    if (src.assetIndex >= 0 && path.isEmpty()) {
        dst.fileName = name;
        dst.filePath.clear();
        return dst;
    }
    const QString source = !path.isEmpty() ? path : name;
    if (!source.isEmpty()) {
        if (meshFilePath.trimmed().isEmpty())
            dst.filePath = QDir::fromNativeSeparators(source);
        else
            dst.filePath = resolveTexturePath(meshFilePath, source, guesses);
        if (dst.fileName.trimmed().isEmpty())
            dst.fileName = QFileInfo(source).fileName();
    } else {
        dst.filePath.clear();
        if (dst.fileName.trimmed().isEmpty())
            dst.fileName.clear();
    }
    return dst;
}

MeshIOMaterialSet normalizeMaterialSet(
    const QString &meshFilePath,
    const MeshIOMaterialSet &src,
    const VCGMesh &mesh,
    QStringList *guesses)
{
    MeshIOMaterialSet dst;
    dst.entries.reserve(src.entries.size());
    for (size_t i = 0; i < src.entries.size(); ++i) {
        MeshIOMaterialSlot slot = src.entries[i];
        if (slot.name.trimmed().isEmpty())
            slot.name = QObject::tr("Material %1").arg(i + 1);
        forEachTextureRef(slot, [&](MeshIOTextureRole, MeshIOMaterialTextureRef &ref) {
            ref = normalizeMaterialTextureRef(meshFilePath, ref, guesses);
        });
        dst.entries.push_back(std::move(slot));
    }

    if (dst.entries.empty() && !mesh.textures.empty()) {
        dst.entries.reserve(mesh.textures.size());
        for (size_t i = 0; i < mesh.textures.size(); ++i) {
            const QString texName = QString::fromStdString(mesh.textures[i]).trimmed();
            if (texName.isEmpty())
                continue;
            MeshIOMaterialSlot slot;
            slot.name = QObject::tr("Material %1").arg(i + 1);
            slot.baseColorTexture.fileName = QFileInfo(texName).fileName();
            slot.baseColorTexture.filePath = resolveTexturePath(meshFilePath, texName, guesses);
            dst.entries.push_back(std::move(slot));
        }
    }

    return dst;
}

std::vector<MeshIOTextureAsset> buildTextureAssetsFromLegacyAssociation(
    const QStringList &textureFileNames,
    const QStringList &textureFilePaths,
    const std::vector<std::string> &meshTextures,
    const std::vector<MeshIOTextureAsset> &importedAssets)
{
    int count = std::max(textureFileNames.size(), textureFilePaths.size());
    count = std::max(count, int(meshTextures.size()));
    count = std::max(count, int(importedAssets.size()));

    std::vector<MeshIOTextureAsset> assets;
    assets.reserve(std::max(0, count));
    for (int i = 0; i < count; ++i) {
        MeshIOTextureAsset asset = i < int(importedAssets.size())
            ? importedAssets[size_t(i)]
            : MeshIOTextureAsset{};
        if (asset.name.trimmed().isEmpty() && i < textureFileNames.size())
            asset.name = textureFileNames.at(i).trimmed();
        if (!asset.hasImage() && asset.sourcePath.trimmed().isEmpty() && i < textureFilePaths.size())
            asset.sourcePath = QDir::toNativeSeparators(textureFilePaths.at(i).trimmed());
        if (!asset.hasImage() && asset.sourcePath.isEmpty() && i >= 0 && i < int(meshTextures.size()))
            asset.sourcePath = QDir::toNativeSeparators(QString::fromStdString(meshTextures[size_t(i)]).trimmed());
        if (asset.name.isEmpty() && !asset.sourcePath.isEmpty())
            asset.name = QFileInfo(asset.sourcePath).fileName();
        assets.push_back(std::move(asset));
    }
    return assets;
}

void syncTextureAssetsFromLegacyAssociation(Document::MeshEntry &entry)
{
    entry.textureAssets = buildTextureAssetsFromLegacyAssociation(
        entry.textureFileNames,
        entry.textureFilePaths,
        entry.mesh.textures);
}

QSize rasterPlaneStorageSize(const RasterPlane &plane)
{
    if (!plane.image.isNull())
        return plane.image.size();
    return plane.size;
}

QString rasterPlaneFallbackName(const RasterPlane &plane, int planeIndex)
{
    const QString explicitName = plane.name.trimmed();
    if (!explicitName.isEmpty())
        return explicitName;
    const QString sourcePath = plane.sourcePath.trimmed();
    if (!sourcePath.isEmpty())
        return QFileInfo(sourcePath).fileName();
    return QObject::tr("Plane %1").arg(planeIndex + 1);
}

QString rasterEntryDisplayName(const Document::RasterEntry &entry, int fallbackIndex)
{
    const QString explicitName = entry.name.trimmed();
    if (!explicitName.isEmpty())
        return explicitName;
    const QString sourcePath = entry.sourcePath.trimmed();
    if (!sourcePath.isEmpty())
        return QFileInfo(sourcePath).fileName();
    if (const RasterPlane *plane = entry.currentPlane()) {
        const QString planeName = rasterPlaneFallbackName(*plane, entry.currentPlaneIndex);
        if (!planeName.trimmed().isEmpty())
            return planeName;
    }
    return QObject::tr("Raster %1").arg(fallbackIndex + 1);
}

void normalizeRasterEntry(Document::RasterEntry &entry, int fallbackIndex)
{
    if (entry.currentPlaneIndex < 0 || entry.currentPlaneIndex >= int(entry.planes.size()))
        entry.currentPlaneIndex = entry.planes.empty() ? -1 : 0;

    entry.name = rasterEntryDisplayName(entry, fallbackIndex);
    if (entry.sourcePath.trimmed().isEmpty()) {
        if (const RasterPlane *plane = entry.currentPlane())
            entry.sourcePath = plane->sourcePath.trimmed();
    }

    for (int i = 0; i < int(entry.planes.size()); ++i) {
        RasterPlane &plane = entry.planes[size_t(i)];
        plane.name = rasterPlaneFallbackName(plane, i);
        plane.size = rasterPlaneStorageSize(plane);
    }
}

bool meshNeedsCompaction(const VCGMesh &mesh)
{
    return mesh.VN() != int(mesh.vert.size())
        || mesh.EN() != int(mesh.edge.size())
        || mesh.FN() != int(mesh.face.size());
}

// Drop deleted elements from storage. Compaction moves elements, so the bounding box is
// refreshed with it; a mesh with nothing left gets a null one.
void compactMeshStorageInvariant(VCGMesh &mesh)
{
    if (!meshNeedsCompaction(mesh))
        return;

    vcg::tri::Allocator<VCGMesh>::CompactEveryVector(mesh);
    if (mesh.VN() > 0)
        vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    else
        mesh.bbox.SetNull();
}

// Framework invariant: every mesh entering the document from IO has valid face normals.
// Imported vertex normals are kept exactly as the file gives them and smooth ones are
// generated only when missing; face normals are computed whenever the file has none,
// since filters, closest-point queries and the Python API read them without asking.
void computeMissingNormals(VCGMesh &mesh, int loadMask)
{
    if (mesh.FN() == 0)
        return;
    if (!(loadMask & vcg::tri::io::Mask::IOM_VERTNORMAL))
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);
    else if (!(loadMask & vcg::tri::io::Mask::IOM_FACENORMAL))
        vcg::tri::UpdateNormal<VCGMesh>::PerFaceNormalized(mesh);
}

void copyMeshEntryMetadata(const Document::MeshEntry &src, Document::MeshEntry &dst)
{
    dst.meshId = src.meshId;
    dst.geometryRevision = src.geometryRevision;
    dst.materialRevision = src.materialRevision;
    dst.transform = src.transform;
    dst.name = src.name;
    dst.sourcePath = src.sourcePath;
    dst.textureFileNames = src.textureFileNames;
    dst.textureFilePaths = src.textureFilePaths;
    dst.textureAssets = src.textureAssets;
    dst.materialSet = src.materialSet;
    dst.visible = src.visible;
    dst.ioMask = src.ioMask;
    dst.loadOptions = src.loadOptions;
    dst.polygonFaceCount = src.polygonFaceCount;
    dst.currentScalarNames = src.currentScalarNames;
    // Shared, not copied: the payloads are immutable, so a duplicate and its original
    // pointing at one instance cannot interfere. The copy is O(entries).
    dst.pluginData = src.pluginData;
}

namespace {

// A custom attribute is type-erased in vcglib: the mesh holds a name and a
// std::type_index, never a C++ type, so nothing generic can copy one. A copy therefore has
// to name the types it can carry: the two MeshLab's own filters create -- Define Custom
// Vertex/Face Scalar Attribute (float) and the Point attribute pair (Point3f) -- plus int,
// for identifiers and labels (branch ids, part tags, correspondence indices) that must stay
// exact where a float would round past 2^24. A filter that introduces another type has to
// be added here, or its attribute silently fails to survive undo, Duplicate Layer, and
// being handed to addMesh.
//
// Values are remapped, not copied wholesale: deepCopyMesh drops deleted elements and
// renumbers what is left, so each value has to follow its own element.
template <typename In, typename Out>
void remapAttributeValues(const In &in, Out &out, const std::vector<int> &indexMap)
{
    for (std::size_t i = 0; i < indexMap.size(); ++i) {
        if (indexMap[i] >= 0)
            out[std::size_t(indexMap[i])] = in[i];
    }
}

template <typename T>
void copyVertexAttribute(const VCGMesh &src, VCGMesh &dst, const std::string &name,
                         const std::vector<int> &indexMap)
{
    using Alloc = vcg::tri::Allocator<VCGMesh>;
    const auto in = Alloc::template FindPerVertexAttribute<T>(src, name);
    if (in._handle == nullptr)
        return;
    auto out = Alloc::template GetPerVertexAttribute<T>(dst, name);
    remapAttributeValues(in, out, indexMap);
}

template <typename T>
void copyFaceAttribute(const VCGMesh &src, VCGMesh &dst, const std::string &name,
                       const std::vector<int> &indexMap)
{
    using Alloc = vcg::tri::Allocator<VCGMesh>;
    const auto in = Alloc::template FindPerFaceAttribute<T>(src, name);
    if (in._handle == nullptr)
        return;
    auto out = Alloc::template GetPerFaceAttribute<T>(dst, name);
    remapAttributeValues(in, out, indexMap);
}

template <typename T>
void copyEdgeAttribute(const VCGMesh &src, VCGMesh &dst, const std::string &name,
                       const std::vector<int> &indexMap)
{
    using Alloc = vcg::tri::Allocator<VCGMesh>;
    const auto in = Alloc::template FindPerEdgeAttribute<T>(src, name);
    if (in._handle == nullptr)
        return;
    auto out = Alloc::template GetPerEdgeAttribute<T>(dst, name);
    remapAttributeValues(in, out, indexMap);
}

// An unnamed attribute is vcglib's own transient scratch space, which no caller can ask
// for again and which belongs to whichever algorithm is mid-run; it is deliberately left
// behind. Per-mesh attributes are left behind for the same reason: the only ones in the
// tree hold per-element bookkeeping owned by a vendored algorithm, and carrying that
// across a renumbering would preserve something already wrong.
bool isCopyableAttribute(const vcg::PointerToAttribute &attr)
{
    return !attr._name.empty();
}

template <typename T>
bool isOfType(const vcg::PointerToAttribute &attr)
{
    return attr._type == std::type_index(typeid(T));
}

} // namespace

void deepCopyMesh(const VCGMesh &src, VCGMesh &dst)
{
    dst.Clear();

    // Enable storable OCF fields in dst to match src.
    // Ancillary fields (FFAdj, VFAdj, Mark) are never copied — they are
    // transient and must be re-computed after use.
    const bool copyVertTexCoord   = src.vert.IsTexCoordEnabled();
    const bool copyVertCurvDir    = src.vert.IsCurvatureDirEnabled();
    const bool copyFaceWedgeTex   = src.face.IsWedgeTexCoordEnabled();
    const bool copyFaceCurvDir    = src.face.IsCurvatureDirEnabled();
    if (copyVertTexCoord)  dst.vert.EnableTexCoord();
    if (copyVertCurvDir)   dst.vert.EnableCurvatureDir();
    if (copyFaceWedgeTex)  dst.face.EnableWedgeTexCoord();
    if (copyFaceCurvDir)   dst.face.EnableCurvatureDir();

    std::vector<int> vertexMap(src.vert.size(), -1);
    if (src.VN() > 0) {
        vcg::tri::Allocator<VCGMesh>::AddVertices(dst, src.VN());
        int dstVertexIndex = 0;
        for (size_t i = 0; i < src.vert.size(); ++i) {
            const VCGVertex &sv = src.vert[i];
            if (sv.IsD())
                continue;
            VCGVertex &dv = dst.vert[static_cast<size_t>(dstVertexIndex)];
            dv.P() = sv.cP();
            dv.N() = sv.cN();
            dv.C() = sv.cC();
            dv.Q() = sv.cQ();
            dv.Flags() = sv.Flags();
            if (copyVertTexCoord) dv.T()   = sv.cT();
            if (copyVertCurvDir)  { dv.PD1() = sv.cPD1(); dv.PD2() = sv.cPD2();
                                    dv.K1()  = sv.cK1();  dv.K2()  = sv.cK2(); }
            vertexMap[i] = dstVertexIndex;
            ++dstVertexIndex;
        }
    }

    const VCGVertex *srcVertexBase = src.vert.empty() ? nullptr : &src.vert.front();
    std::vector<int> faceMap(src.face.size(), -1);
    if (src.FN() > 0) {
        vcg::tri::Allocator<VCGMesh>::AddFaces(dst, src.FN());
        int dstFaceIndex = 0;
        for (size_t srcFaceIndex = 0; srcFaceIndex < src.face.size(); ++srcFaceIndex) {
            const VCGFace &sf = src.face[srcFaceIndex];
            if (sf.IsD())
                continue;
            faceMap[srcFaceIndex] = dstFaceIndex;
            VCGFace &df = dst.face[static_cast<size_t>(dstFaceIndex)];
            for (int k = 0; k < 3; ++k) {
                const VCGVertex *sv = sf.cV(k);
                VCGVertex *dv = nullptr;
                if (sv && srcVertexBase) {
                    const ptrdiff_t srcIdx = sv - srcVertexBase;
                    if (srcIdx >= 0 && static_cast<size_t>(srcIdx) < vertexMap.size()) {
                        const int dstIdx = vertexMap[static_cast<size_t>(srcIdx)];
                        if (dstIdx >= 0)
                            dv = &dst.vert[static_cast<size_t>(dstIdx)];
                    }
                }
                df.V(k) = dv;
                if (copyFaceWedgeTex) df.WT(k) = sf.cWT(k);
            }
            df.N() = sf.cN();
            df.C() = sf.cC();
            df.Q() = sf.cQ();
            df.Flags() = sf.Flags();
            if (copyFaceCurvDir) { df.PD1() = sf.cPD1(); df.PD2() = sf.cPD2();
                                   df.K1()  = sf.cK1();  df.K2()  = sf.cK2(); }
            ++dstFaceIndex;
        }
    }

    std::vector<int> edgeMap(src.edge.size(), -1);
    if (src.EN() > 0) {
        vcg::tri::Allocator<VCGMesh>::AddEdges(dst, src.EN());
        int dstEdgeIndex = 0;
        for (size_t srcEdgeIndex = 0; srcEdgeIndex < src.edge.size(); ++srcEdgeIndex) {
            const VCGEdge &se = src.edge[srcEdgeIndex];
            if (se.IsD())
                continue;
            edgeMap[srcEdgeIndex] = dstEdgeIndex;
            VCGEdge &de = dst.edge[static_cast<size_t>(dstEdgeIndex)];
            for (int k = 0; k < 2; ++k) {
                const VCGVertex *sv = se.cV(k);
                VCGVertex *dv = nullptr;
                if (sv && srcVertexBase) {
                    const ptrdiff_t srcIdx = sv - srcVertexBase;
                    if (srcIdx >= 0 && static_cast<size_t>(srcIdx) < vertexMap.size()) {
                        const int dstIdx = vertexMap[static_cast<size_t>(srcIdx)];
                        if (dstIdx >= 0)
                            dv = &dst.vert[static_cast<size_t>(dstIdx)];
                    }
                }
                de.V(k) = dv;
            }
            de.C() = se.cC();
            de.Q() = se.cQ();
            de.Flags() = se.Flags();
            ++dstEdgeIndex;
        }
    }

    dst.bbox = src.bbox;
    dst.textures = src.textures;
    // The colour of the mesh as a whole, which Set Mesh Color and Set Random Layer Color
    // write and the renderer reads for the PerMesh fill source. It is a single Color4b on
    // the mesh rather than an element attribute, so it is easy to miss when copying
    // element by element -- and missing it meant any undo or redo that restored a layer
    // reset it to VCGMesh's default grey, including an undo of something unrelated.
    dst.C() = src.C();

    for (const vcg::PointerToAttribute &attr : src.vert_attr) {
        if (!isCopyableAttribute(attr))
            continue;
        if (isOfType<float>(attr))
            copyVertexAttribute<float>(src, dst, attr._name, vertexMap);
        else if (isOfType<vcg::Point3f>(attr))
            copyVertexAttribute<vcg::Point3f>(src, dst, attr._name, vertexMap);
        else if (isOfType<int>(attr))
            copyVertexAttribute<int>(src, dst, attr._name, vertexMap);
    }
    for (const vcg::PointerToAttribute &attr : src.face_attr) {
        if (!isCopyableAttribute(attr))
            continue;
        if (isOfType<float>(attr))
            copyFaceAttribute<float>(src, dst, attr._name, faceMap);
        else if (isOfType<vcg::Point3f>(attr))
            copyFaceAttribute<vcg::Point3f>(src, dst, attr._name, faceMap);
        else if (isOfType<int>(attr))
            copyFaceAttribute<int>(src, dst, attr._name, faceMap);
    }
    for (const vcg::PointerToAttribute &attr : src.edge_attr) {
        if (!isCopyableAttribute(attr))
            continue;
        if (isOfType<float>(attr))
            copyEdgeAttribute<float>(src, dst, attr._name, edgeMap);
        else if (isOfType<vcg::Point3f>(attr))
            copyEdgeAttribute<vcg::Point3f>(src, dst, attr._name, edgeMap);
        else if (isOfType<int>(attr))
            copyEdgeAttribute<int>(src, dst, attr._name, edgeMap);
    }
}

qint64 vcgVertexOcfBytes(const VCGMesh &mesh)
{
    return vectorStorageBytes(mesh.vert.CV)
         + vectorStorageBytes(mesh.vert.CuV)
         + vectorStorageBytes(mesh.vert.CuDV)
         + vectorStorageBytes(mesh.vert.MV)
         + vectorStorageBytes(mesh.vert.NV)
         + vectorStorageBytes(mesh.vert.QV)
         + vectorStorageBytes(mesh.vert.RadiusV)
         + vectorStorageBytes(mesh.vert.TV)
         + vectorStorageBytes(mesh.vert.AV)
         + vectorStorageBytes(mesh.vert.VEV);
}

qint64 vcgFaceOcfBytes(const VCGMesh &mesh)
{
    return vectorStorageBytes(mesh.face.CV)
         + vectorStorageBytes(mesh.face.CDV)
         + vectorStorageBytes(mesh.face.MV)
         + vectorStorageBytes(mesh.face.NV)
         + vectorStorageBytes(mesh.face.QV)
         + vectorStorageBytes(mesh.face.WCV)
         + vectorStorageBytes(mesh.face.WNV)
         + vectorStorageBytes(mesh.face.WTV)
         + vectorStorageBytes(mesh.face.AV)
         + vectorStorageBytes(mesh.face.AF);
}

namespace {

template <typename AttributeSet>
qint64 attributeStorageBytes(const AttributeSet &attributes, std::size_t elementCapacity)
{
    qint64 total = 0;
    for (const auto &attribute : attributes) {
        if (attribute._handle)
            total += qint64(elementCapacity) * qint64(attribute._handle->SizeOf());
    }
    return total;
}

} // namespace

qint64 vcgCustomAttributeBytes(const VCGMesh &mesh)
{
    // SimpleTempData exposes its element size but not its vector capacity. It
    // reserves against the owning container when created, so container capacity
    // is the closest observable allocation estimate.
    return attributeStorageBytes(mesh.vert_attr, mesh.vert.capacity())
         + attributeStorageBytes(mesh.edge_attr, mesh.edge.capacity())
         + attributeStorageBytes(mesh.face_attr, mesh.face.capacity())
         + attributeStorageBytes(mesh.mesh_attr, std::size_t(1));
}

qint64 vcgMeshCpuBytes(const VCGMesh &mesh)
{
    return qint64(mesh.vert.capacity()) * sizeof(VCGVertex)
         + vcgVertexOcfBytes(mesh)
         + qint64(mesh.edge.capacity()) * sizeof(VCGEdge)
         + qint64(mesh.face.capacity()) * sizeof(VCGFace)
         + vcgFaceOcfBytes(mesh)
         + vcgCustomAttributeBytes(mesh);
}

} // namespace DocumentInternal
