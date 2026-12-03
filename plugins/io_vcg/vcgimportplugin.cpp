#include "plugins/io_vcg/vcgimportplugin.h"

#include "meshioplugin.h"
#include "meshiopluginmanager.h"
#include "meshscalars.h"

#include <wrap/io_trimesh/export_obj.h>
#include <wrap/io_trimesh/export_off.h>
#include <wrap/io_trimesh/export_ply.h>
#include <wrap/io_trimesh/export_stl.h>
#include <wrap/io_trimesh/import.h>
#include <wrap/io_trimesh/import_ptx.h>
#include <vcg/complex/append.h>
#include <vcg/complex/algorithms/clean.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string_view>

namespace {
constexpr int kErrSaveUnsupportedFormat = -1000;
constexpr int kErrSaveTextureCopyFailed = -1100;
constexpr int kErrSavePlyBase = -2000;
constexpr int kErrSaveObjBase = -3000;
constexpr int kErrSaveStlBase = -4000;
constexpr int kErrSaveOffBase = -5000;
constexpr int kErrPtxOpen = -6000;
constexpr int kErrPtxRead = -6001;
// A PLY load error of VCGLib's (ImporterPLY::ErrorMsg), encoded as the save errors are.
constexpr int kErrLoadPlyBase = -7000;
// The STL load option (loadParameters).
constexpr auto kMergeDuplicateVertices = "mergeDuplicateVertices";
// The PTX load options.
constexpr auto kPtxPointsOnly = "pointsOnly";
constexpr auto kPtxFlipFaces = "flipFaces";
constexpr auto kPtxMaxAngle = "maxAngle";
// What the scalar a PTX scan's fourth column becomes is called: the return's intensity.
constexpr auto kPtxScalarName = "intensity";

QString normalizedExtension(const QString &filename)
{
    return QFileInfo(filename).suffix().trimmed().toLower();
}

// Not .vmi, which vcglib's generic importer also reads: it is a raw memory image of the writing
// program's mesh, pointers included, so it trusts its file entirely, and loading one into
// VCGMesh leaves every vertex's optional components pointing at the writer's container.
// MeshLab never writes it.
bool isSupportedLoadExtension(const QString &ext)
{
    return ext == QLatin1String("ply")
        || ext == QLatin1String("obj")
        || ext == QLatin1String("stl")
        || ext == QLatin1String("off")
        || ext == QLatin1String("ptx");
}

bool isSupportedSaveExtension(const QString &ext)
{
    return ext == QLatin1String("ply")
        || ext == QLatin1String("obj")
        || ext == QLatin1String("stl")
        || ext == QLatin1String("off");
}

int encodeExporterError(int base, int exporterErr)
{
    if (exporterErr == 0)
        return 0;
    return base - exporterErr;
}

bool decodeExporterError(int errCode, int base, int *outExporterErr)
{
    if (errCode >= base || errCode <= base - 1000)
        return false;
    if (outExporterErr)
        *outExporterErr = base - errCode;
    return true;
}

int requiredGeometryMask(const VCGMesh &mesh, int capabilityMask)
{
    int mask = 0;
    if ((capabilityMask & vcg::tri::io::Mask::IOM_VERTCOORD) != 0 && mesh.VN() > 0)
        mask |= vcg::tri::io::Mask::IOM_VERTCOORD;
    if ((capabilityMask & vcg::tri::io::Mask::IOM_FACEINDEX) != 0 && mesh.FN() > 0)
        mask |= vcg::tri::io::Mask::IOM_FACEINDEX;
    if ((capabilityMask & vcg::tri::io::Mask::IOM_EDGEINDEX) != 0 && mesh.EN() > 0)
        mask |= vcg::tri::io::Mask::IOM_EDGEINDEX;
    return mask;
}

int effectiveSaveMask(const VCGMesh &mesh, int capabilityMask, int requestedMask)
{
    int mask = (requestedMask != 0) ? requestedMask : capabilityMask;
    mask &= capabilityMask;
    mask |= requiredGeometryMask(mesh, capabilityMask);

    // Prefer wedge attributes when both corner and per-vertex variants are selected.
    if ((mask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD) != 0)
        mask &= ~vcg::tri::io::Mask::IOM_VERTTEXCOORD;
    if ((mask & vcg::tri::io::Mask::IOM_WEDGNORMAL) != 0)
        mask &= ~vcg::tri::io::Mask::IOM_VERTNORMAL;
    if ((mask & vcg::tri::io::Mask::IOM_WEDGCOLOR) != 0)
        mask &= ~vcg::tri::io::Mask::IOM_VERTCOLOR;
    return mask;
}

int saveMaskCapabilityForExtension(const QString &ext)
{
    if (ext == QLatin1String("ply"))
        return vcg::tri::io::ExporterPLY<VCGMesh>::GetExportMaskCapability();
    if (ext == QLatin1String("obj"))
        return vcg::tri::io::ExporterOBJ<VCGMesh>::GetExportMaskCapability();
    if (ext == QLatin1String("stl"))
        return vcg::tri::io::ExporterSTL<VCGMesh>::GetExportMaskCapability();
    if (ext == QLatin1String("off"))
        return vcg::tri::io::ExporterOFF<VCGMesh>::GetExportMaskCapability();
    return 0;
}

int loadMaskCapabilityForExtension(const QString &ext)
{
    using M = vcg::tri::io::Mask;
    if (ext == QLatin1String("ply"))
        return M::IOM_VERTCOORD | M::IOM_VERTFLAGS | M::IOM_VERTCOLOR
            | M::IOM_VERTQUALITY | M::IOM_VERTNORMAL | M::IOM_VERTTEXCOORD
            | M::IOM_VERTRADIUS | M::IOM_EDGEINDEX | M::IOM_EDGECOLOR
            | M::IOM_EDGEQUALITY | M::IOM_FACEINDEX
            | M::IOM_FACEFLAGS | M::IOM_FACECOLOR | M::IOM_FACEQUALITY
            | M::IOM_FACENORMAL | M::IOM_WEDGCOLOR | M::IOM_WEDGTEXCOORD
            | M::IOM_CAMERA | M::IOM_BITPOLYGONAL;
    if (ext == QLatin1String("obj"))
        return M::IOM_VERTCOORD | M::IOM_VERTCOLOR | M::IOM_VERTNORMAL
            | M::IOM_VERTTEXCOORD | M::IOM_EDGEINDEX | M::IOM_FACEINDEX
            | M::IOM_FACECOLOR | M::IOM_FACENORMAL | M::IOM_WEDGTEXCOORD
            | M::IOM_WEDGNORMAL | M::IOM_BITPOLYGONAL;
    if (ext == QLatin1String("stl"))
        return M::IOM_VERTCOORD | M::IOM_FACEINDEX | M::IOM_FACECOLOR
            | M::IOM_FACENORMAL;
    if (ext == QLatin1String("off"))
        return M::IOM_VERTCOORD | M::IOM_VERTCOLOR | M::IOM_VERTNORMAL
            | M::IOM_FACEINDEX | M::IOM_FACECOLOR | M::IOM_FACENORMAL
            | M::IOM_BITPOLYGONAL;
    if (ext == QLatin1String("ptx"))
        return M::IOM_VERTCOORD | M::IOM_VERTCOLOR | M::IOM_VERTQUALITY | M::IOM_VERTNORMAL
            | M::IOM_FACEINDEX;
    return 0;
}

// Every scan of a PTX file, in file order: a grid of samples, each scan placed by the
// registration matrix in its header and triangulated across neighboring samples unless only
// the points are asked for. Unsampled points (the origin) and triangles seen at a grazing angle
// are left out. Fails when a scan cannot be read, the file ending in the middle of one included.
int readPtxScans(const QString &filename, const MeshFilterParameterValues &options, vcg::CallBackPos *cb,
    std::vector<std::unique_ptr<VCGMesh>> &scans, int &loadMask)
{
    using Importer = vcg::tri::io::ImporterPTX<VCGMesh>;
    Importer::Info info;
    info.pointsonly = options.value(QString::fromLatin1(kPtxPointsOnly), true).toBool();
    info.flipfaces = options.value(QString::fromLatin1(kPtxFlipFaces), false).toBool();
    info.angle = options.value(QString::fromLatin1(kPtxMaxAngle), 85.0).toFloat();
    FILE *fp = std::fopen(QFile::encodeName(filename).constData(), "rb");
    if (!fp)
        return kErrPtxOpen;
    const auto close = qScopeGuard([fp] { std::fclose(fp); });
    for (;;) {
        // Whitespace after the last scan is the end of the file; anything else starts a scan.
        int c;
        while ((c = std::fgetc(fp)) != EOF && std::isspace(c)) {}
        if (c == EOF)
            break;
        std::ungetc(c, fp);
        auto scan = std::make_unique<VCGMesh>();
        if (!Importer::readPTX(*scan, fp, info, cb))
            return kErrPtxRead;
        scans.push_back(std::move(scan));
    }
    if (scans.empty())
        return kErrPtxRead;
    using M = vcg::tri::io::Mask;
    loadMask = M::IOM_VERTCOORD | M::IOM_VERTCOLOR | M::IOM_VERTQUALITY
        | (info.pointsonly ? M::IOM_VERTNORMAL : M::IOM_FACEINDEX);
    return 0;
}

// ---- PLY scalars -------------------------------------------------------------------------
// A PLY file keeps a layer's scalars (docs/design/data_model.md#named-scalars) as properties of
// the vertex and face elements. The current scalar is the standard `quality` property, which
// every PLY reader knows, and a header comment names it ("comment current_vertex_scalar
// curvature") when it is not the default; edges have a current scalar too. Each stored scalar is
// a float property of its own name. Reading, every numeric property VCGLib leaves alone becomes
// a stored scalar: that is how files from other tools bring their per-element values.

using PlyImporter = vcg::tri::io::ImporterPLY<VCGMesh>;
using MeshScalars::Element;

// "current_vertex_scalar": the header comment naming an element's current scalar.
std::string currentScalarComment(Element element)
{
    return "current_" + MeshScalars::elementKey(element).toStdString() + "_scalar";
}

// Whether VCGLib's importer reads a property of this name into a standard field (ImporterPLY's
// VertDesc and FaceDesc tables), whatever its type.
bool isStandardPlyProperty(Element element, const std::string &name)
{
    const bool vertex = element == Element::Vertex;
    const int count = vertex ? _VERTDESC_LAST_ : _FACEDESC_LAST_;
    for (int i = 0; i < count; ++i)
        if (name == (vertex ? PlyImporter::VertDesc(i) : PlyImporter::FaceDesc(i)).propname)
            return true;
    return false;
}

// A stored scalar is written under its name, unless VCGLib would read that property into a
// standard field -- `quality`, the current scalar's, above all -- and then as scalar_<name>.
// A name that would read back as escaped is escaped too, so the mapping goes both ways.
constexpr std::string_view kEscapePrefix = "scalar_";
bool needsEscape(Element element, const std::string &name)
{
    return isStandardPlyProperty(element, name)
        || (name.rfind(kEscapePrefix, 0) == 0 && needsEscape(element, name.substr(kEscapePrefix.size())));
}
std::string plyPropertyName(Element element, const std::string &name)
{
    return needsEscape(element, name) ? std::string(kEscapePrefix) + name : name;
}
std::string scalarNameOfPlyProperty(Element element, const std::string &property)
{
    const std::string unescaped = property.rfind(kEscapePrefix, 0) == 0 ? property.substr(kEscapePrefix.size()) : std::string();
    return !unescaped.empty() && needsEscape(element, unescaped) ? unescaped : property;
}

// Reads the header of a PLY file and sets info up to load its scalars: the names of the
// current ones, from the comments, into context, and a float attribute on mesh, with its
// descriptor, for every other numeric property of the vertex and face elements. A property
// whose name is an identifier keeps it; the others are made one (MeshScalars::nameFrom) and
// suffixed when that is taken, by another property or by the current scalar. VCGLib reads at
// most MAX_USER_DATA bytes of them per element; the rest are left out, and context says so.
void preparePlyScalars(const char *path, VCGMesh &mesh, vcg::tri::io::PlyInfo &info, MeshIOLoadContext &context)
{
    vcg::ply::PlyFile header;
    if (header.Open(path, vcg::ply::PlyFile::MODE_READ) == -1)
        return; // the importer reports it
    for (const std::string &comment : header.comments) {
        std::istringstream words(comment);
        std::string key, name;
        words >> key >> name;
        for (Element element : MeshScalars::kElements)
            if (key == currentScalarComment(element) && !name.empty())
                context.currentScalarNames[size_t(element)] = QString::fromStdString(name);
    }
    // Every property VCGLib reads into a standard field is marked as stored (bestored).
    for (int i = 0; i < _VERTDESC_LAST_; ++i)
        header.AddToRead(PlyImporter::VertDesc(i));
    for (int i = 0; i < _FACEDESC_LAST_; ++i)
        header.AddToRead(PlyImporter::FaceDesc(i));

    constexpr size_t kMaxScalars = MAX_USER_DATA / sizeof(float);
    for (const vcg::ply::PlyElement &plyElement : header.elements) {
        const bool vertex = plyElement.name == "vertex";
        if (!vertex && plyElement.name != "face")
            continue;
        const Element element = vertex ? Element::Vertex : Element::Face;
        // The current scalar's name, as the Document will take it (prepareImportedMesh).
        QStringList taken;
        for (const vcg::ply::PlyProperty &property : plyElement.props)
            if (property.name == "quality" && property.bestored) {
                const QString &named = context.currentScalarNames[size_t(element)];
                taken << (MeshScalars::isValidName(named) ? named : QString::fromLatin1(MeshScalars::kDefaultName));
            }
        std::vector<std::pair<const vcg::ply::PlyProperty *, QString>> scalars;
        for (const bool valid : { true, false })
            for (const vcg::ply::PlyProperty &property : plyElement.props) {
                const QString read = QString::fromStdString(scalarNameOfPlyProperty(element, property.name));
                if (property.islist || property.bestored || MeshScalars::isValidName(read) != valid)
                    continue;
                const QString base = MeshScalars::nameFrom(read);
                QString name = base;
                for (int n = 2; taken.contains(name); ++n)
                    name = QStringLiteral("%1_%2").arg(base).arg(n);
                taken << name;
                scalars.emplace_back(&property, name);
            }
        if (scalars.size() > kMaxScalars) {
            QStringList skipped;
            for (size_t i = kMaxScalars; i < scalars.size(); ++i)
                skipped << QString::fromStdString(scalars[i].first->name);
            context.messages << QObject::tr("Read %1 %2 scalars and left out the other %3: %4.")
                                    .arg(kMaxScalars).arg(MeshScalars::elementLabel(element)).arg(skipped.size())
                                    .arg(skipped.join(QStringLiteral(", ")));
            scalars.resize(kMaxScalars);
        }
        for (const auto &[property, name] : scalars) {
            const std::string key = name.toStdString();
            const auto type = vcg::ply::PlyTypes(property->tipo);
            if (vertex) {
                vcg::tri::Allocator<VCGMesh>::GetPerVertexAttribute<float>(mesh, key);
                info.addPerVertexScalarAttribute(key, type, property->name);
                info.VertDescriptorVec.back().memtype1 = vcg::ply::T_FLOAT;
            } else {
                vcg::tri::Allocator<VCGMesh>::GetPerFaceAttribute<float>(mesh, key);
                info.addPerFaceScalarAttribute(key, type, property->name);
                info.FaceDescriptorVec.back().memtype1 = vcg::ply::T_FLOAT;
            }
        }
    }
}

// The PLY save's header: the stored vertex and face scalars as float properties, and the names
// of the current scalars it writes. Stored edge scalars are not written: VCGLib's PlyInfo has
// no edge properties.
void preparePlyScalarSave(const VCGMesh &mesh, int saveMask, const MeshIOSaveOptions &options,
                          vcg::tri::io::PlyInfo &info)
{
    info.mask = saveMask;
    for (Element element : { Element::Vertex, Element::Face })
        for (const QString &name : MeshScalars::storedNames(mesh, element)) {
            const std::string key = name.toStdString();
            if (element == Element::Vertex)
                info.AddPerVertexFloatAttribute(key, plyPropertyName(element, key));
            else
                info.AddPerFaceFloatAttribute(key, plyPropertyName(element, key));
        }
    for (Element element : MeshScalars::kElements) {
        const QString &name = options.currentScalarNames[size_t(element)];
        if ((saveMask & MeshScalars::ioMaskBit(element)) && !name.isEmpty()
            && name != QLatin1String(MeshScalars::kDefaultName))
            info.comments.push_back(currentScalarComment(element) + " " + name.toStdString());
    }
}

bool saveWritesTextureReferences(int saveMask)
{
    return (saveMask & vcg::tri::io::Mask::IOM_WEDGTEXCOORD) != 0
        || (saveMask & vcg::tri::io::Mask::IOM_VERTTEXCOORD) != 0;
}

QString normalizeExistingPath(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty())
        return canonical;
    return info.absoluteFilePath();
}

QString uniqueTextureFileName(
    const QDir &destinationDir,
    const QString &baseName,
    QHash<QString, QString> &reservedNames)
{
    QFileInfo info(baseName);
    QString stem = info.completeBaseName();
    QString suffix = info.suffix();
    // vcglib's readers take a texture name as one token of printable ASCII: PLY drops the
    // spaces from "TextureFile a b.png", OBJ ignores "map_Kd a b.png". A file this save
    // writes keeps to [A-Za-z0-9_.-], as project save does for mesh files.
    static const QRegularExpression unsafe(QStringLiteral("[^A-Za-z0-9_.-]"));
    stem.replace(unsafe, QStringLiteral("_"));
    suffix.replace(unsafe, QStringLiteral("_"));
    if (stem.isEmpty())
        stem = QStringLiteral("texture");
    if (!suffix.isEmpty())
        suffix.prepend(QLatin1Char('.'));

    QString candidate = stem + suffix;
    int counter = 1;
    while (reservedNames.contains(candidate.toLower())
           || destinationDir.exists(candidate)) {
        candidate = QStringLiteral("%1_%2%3").arg(stem).arg(counter).arg(suffix);
        ++counter;
    }
    reservedNames.insert(candidate.toLower(), candidate);
    return candidate;
}

// The texture names a PLY or OBJ file will carry, one per texture slot, so the faces'
// texture indices keep pointing at the right one. A texture with a file is referred to where
// it is, by a path relative to the mesh, or copied next to the mesh with copyStored; one with
// only an image is written next to the mesh under its name, suffixed when that is taken, so
// nothing already there is overwritten. One that has neither keeps the name it was declared
// with. savedPaths gets, per slot, the file that now holds it (empty for the last kind).
// Fails only when a texture cannot be written or copied.
bool prepareTextureReferences(
    const QString &filename,
    const VCGMesh &mesh,
    const MeshIOTextureContext *textureContext,
    bool copyStored,
    std::vector<std::string> &outTextures,
    QStringList &savedPaths)
{
    const QDir destinationDir = QFileInfo(filename).absoluteDir();
    QHash<QString, QString> copiedTargetsBySourcePath;
    QHash<QString, QString> reservedNames;

    const QStringList *textureFileNames = textureContext ? textureContext->textureFileNames : nullptr;
    const QStringList *textureFilePaths = textureContext ? textureContext->textureFilePaths : nullptr;
    const std::vector<MeshIOTextureAsset> *textureAssets =
        textureContext ? textureContext->textureAssets : nullptr;

    int textureCount = int(mesh.textures.size());
    if (textureFileNames)
        textureCount = std::max(textureCount, int(textureFileNames->size()));
    if (textureFilePaths)
        textureCount = std::max(textureCount, int(textureFilePaths->size()));
    if (textureAssets)
        textureCount = std::max(textureCount, int(textureAssets->size()));
    outTextures.reserve(size_t(std::max(0, textureCount)));

    for (int textureIndex = 0; textureIndex < textureCount; ++textureIndex) {
        QString sourcePath;
        QString displayName;
        QImage image;
        if (textureAssets && textureIndex < int(textureAssets->size())) {
            const MeshIOTextureAsset &asset = textureAssets->at(size_t(textureIndex));
            sourcePath = asset.sourcePath.trimmed();
            displayName = asset.name.trimmed();
            if (asset.hasImage())
                image = asset.image;
        } else {
            // The legacy lists only where there is no asset: mesh.textures leaves out the
            // assets that have no file, so reading it by an asset's index can find another
            // texture's file.
            if (textureFilePaths && textureIndex < textureFilePaths->size())
                sourcePath = textureFilePaths->at(textureIndex).trimmed();
            if (textureFileNames && textureIndex < textureFileNames->size())
                displayName = textureFileNames->at(textureIndex).trimmed();
            if (sourcePath.isEmpty() && textureIndex < int(mesh.textures.size()))
                sourcePath = QString::fromStdString(mesh.textures[size_t(textureIndex)]).trimmed();
        }
        if (displayName.isEmpty() && !sourcePath.isEmpty())
            displayName = QFileInfo(sourcePath).fileName();
        if (displayName.isEmpty())
            displayName = QStringLiteral("texture_%1.png").arg(textureIndex + 1);
        if (!image.isNull() && QFileInfo(displayName).suffix().isEmpty())
            displayName += QStringLiteral(".png");

        const QFileInfo sourceInfo(sourcePath);
        const bool hasFile = !sourcePath.isEmpty() && sourceInfo.isFile();
        QString reference;
        QString savedPath;
        if (hasFile && !copyStored) {
            savedPath = sourceInfo.absoluteFilePath();
            reference = destinationDir.relativeFilePath(savedPath);
        } else if (hasFile) {
            const QString normalizedSource = normalizeExistingPath(sourceInfo.absoluteFilePath());
            reference = copiedTargetsBySourcePath.value(normalizedSource);
            if (reference.isEmpty()) {
                reference = uniqueTextureFileName(destinationDir, sourceInfo.fileName(), reservedNames);
                const QString destinationPath = destinationDir.filePath(reference);
                const QString normalizedDestination = normalizeExistingPath(destinationPath);
                if (normalizedSource != normalizedDestination) {
                    QFile::remove(destinationPath);
                    if (!QFile::copy(sourceInfo.absoluteFilePath(), destinationPath))
                        return false;
                }
                copiedTargetsBySourcePath.insert(normalizedSource, reference);
            }
            savedPath = destinationDir.absoluteFilePath(reference);
        } else if (!image.isNull()) {
            reference = uniqueTextureFileName(destinationDir, displayName, reservedNames);
            savedPath = destinationDir.absoluteFilePath(reference);
            if (!image.save(savedPath))
                return false;
        } else {
            reference = sourcePath.isEmpty() ? displayName : sourcePath;
        }

        outTextures.push_back(QDir::toNativeSeparators(reference).toStdString());
        savedPaths.append(savedPath);
    }
    return true;
}

class VCGImportPlugin final : public MeshIOPlugin
{
public:
    QString pluginId() const override
    {
        return QStringLiteral("io_vcg");
    }

    QString name() const override
    {
        return QObject::tr("VCGLib Generic Import/Export");
    }

    QStringList supportedExtensions() const override
    {
        return {
            QStringLiteral("ply"),
            QStringLiteral("obj"),
            QStringLiteral("stl"),
            QStringLiteral("off"),
            QStringLiteral("ptx")
        };
    }

    bool canLoad(const QString &filename) const override
    {
        return isSupportedLoadExtension(normalizedExtension(filename));
    }

    bool canSave(const QString &filename) const override
    {
        return isSupportedSaveExtension(normalizedExtension(filename));
    }

    MeshIOCapabilities loadCapabilities(const QString &filename) const override
    {
        const QString ext = normalizedExtension(filename);
        return { loadMaskCapabilityForExtension(ext), ext == QLatin1String("obj"),
            ext == QLatin1String("obj") || ext == QLatin1String("ply") };
    }

    MeshIOCapabilities saveCapabilities(const QString &filename) const override
    {
        const QString ext = normalizedExtension(filename);
        return { saveMaskCapabilityForExtension(ext), ext == QLatin1String("obj"),
            ext == QLatin1String("obj") || ext == QLatin1String("ply") };
    }

    // STL stores every triangle with its own three corners: read as it is, a mesh shares no
    // vertex. Whether to merge them is the one thing an STL load leaves to the user.
    std::vector<MeshFilterParameterDescriptor> loadParameters(const QString &filename) const override
    {
        if (normalizedExtension(filename) == QLatin1String("ptx"))
            return ptxLoadParameters();
        if (normalizedExtension(filename) != QLatin1String("stl"))
            return {};
        MeshFilterParameterDescriptor merge;
        merge.id = QString::fromLatin1(kMergeDuplicateVertices);
        merge.label = QObject::tr("Merge duplicate vertices");
        merge.helpMarkdown = QObject::tr(
            "STL stores every triangle with its own three corners, so a mesh read from it shares no "
            "vertices: each triangle is detached from its neighbors, and anything that needs "
            "connectivity (smoothing, closing holes, selecting connected components, remeshing) sees "
            "a heap of loose triangles. On, vertices at exactly the same position are merged as the "
            "file is read, as *Remove Duplicate Vertices* does, and the triangles the merge leaves "
            "degenerate are removed. Off, the file is read exactly as stored.");
        merge.type = MeshFilterParameterType::Bool;
        merge.defaultValue = true;
        return { merge };
    }

    int load(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask,
        MeshIOMaterialSet *outMaterialSet, MeshIOLoadContext &context) const override
    {
        const QString ext = normalizedExtension(filename);
        if (ext == QLatin1String("ptx") || ext == QLatin1String("ply")) {
            if (outMaterialSet)
                outMaterialSet->clear();
            return ext == QLatin1String("ply") ? loadPly(filename, mesh, cb, outLoadMask, context)
                                               : loadPtx(filename, mesh, cb, outLoadMask, context);
        }
        const int err = MeshIOPlugin::load(filename, mesh, cb, outLoadMask, outMaterialSet, context);
        if (err != 0 || normalizedExtension(filename) != QLatin1String("stl")
            || !context.options.value(QString::fromLatin1(kMergeDuplicateVertices), true).toBool())
            return err;
        const int facesBefore = mesh.FN();
        const int merged = vcg::tri::Clean<VCGMesh>::RemoveDuplicateVertex(mesh);
        if (merged > 0) {
            const int degenerate = facesBefore - mesh.FN();
            context.messages << (degenerate > 0
                    ? QObject::tr("Merged %1 duplicate vertices and removed %2 faces the merge left degenerate.")
                          .arg(merged).arg(degenerate)
                    : QObject::tr("Merged %1 duplicate vertices.").arg(merged));
        }
        return err;
    }

    int load(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask) const override
    {
        int loadMask = 0;
        const QFileInfo fi(filename);
        const QString ext = fi.suffix().toLower();
        if (ext == QLatin1String("ptx") || ext == QLatin1String("ply")) {
            MeshIOLoadContext context;
            return ext == QLatin1String("ply") ? loadPly(filename, mesh, cb, outLoadMask, context)
                                               : loadPtx(filename, mesh, cb, outLoadMask, context);
        }
        const QString previousCwd = QDir::currentPath();
        bool switchedCwd = false;

        // VCGLib OBJ importer resolves mtllib/map_Kd paths against the process cwd.
        // Temporarily switch to the OBJ directory so relative material/texture paths resolve.
        if (ext == QLatin1String("obj")) {
            const QString objDir = fi.absolutePath();
            if (!objDir.isEmpty())
                switchedCwd = QDir::setCurrent(objDir);
        }

        vcg::tri::io::Importer<VCGMesh>::LoadMask(filename.toStdString().c_str(), loadMask);
        const int err = vcg::tri::io::Importer<VCGMesh>::Open(mesh, filename.toStdString().c_str(), loadMask, cb);

        if (switchedCwd)
            QDir::setCurrent(previousCwd);

        if (outLoadMask)
            *outLoadMask = loadMask;
        return err;
    }

    QString filterString() const override
    {
        return QObject::tr("Mesh Files (*.ply *.obj *.stl *.off *.ptx)");
    }

    // A PTX file holds one scan after another, each a layer of its own here.
    bool holdsScenes(const QString &filename) const override
    {
        return normalizedExtension(filename) == QLatin1String("ptx");
    }

    int loadScene(const QString &filename, std::vector<MeshIOSceneLayer> &layers, vcg::CallBackPos *cb,
        MeshIOLoadContext &context) const override
    {
        layers.clear();
        std::vector<std::unique_ptr<VCGMesh>> scans;
        int loadMask = 0;
        if (const int err = readPtxScans(filename, context.options, cb, scans, loadMask))
            return err;
        const QString base = QFileInfo(filename).completeBaseName();
        for (size_t i = 0; i < scans.size(); ++i) {
            MeshIOSceneLayer layer;
            layer.mesh = std::move(scans[i]);
            layer.loadMask = loadMask;
            layer.label = QStringLiteral("%1 scan %2").arg(base).arg(i + 1);
            layer.currentScalarNames[size_t(Element::Vertex)] = QString::fromLatin1(kPtxScalarName);
            layers.push_back(std::move(layer));
        }
        return 0;
    }

    int save(
        const QString &filename,
        VCGMesh &mesh,
        const MeshIOSaveOptions &options,
        vcg::CallBackPos *cb) const override
    {
        return save(filename, mesh, options, cb, nullptr);
    }

    int save(
        const QString &filename,
        VCGMesh &mesh,
        const MeshIOSaveOptions &options,
        vcg::CallBackPos *cb,
        const MeshIOTextureContext *textureContext) const override
    {
        const QString ext = normalizedExtension(filename);
        if (!isSupportedSaveExtension(ext))
            return kErrSaveUnsupportedFormat;

        const int capabilityMask = saveMaskCapabilityForExtension(ext);
        const int saveMask = effectiveSaveMask(mesh, capabilityMask, options.mask);
        const QByteArray encodedPath = QFile::encodeName(filename);
        const char *path = encodedPath.constData();

        // PLY and OBJ refer to texture files by name: the mesh's own list is swapped for the
        // names this save writes, and put back afterwards.
        std::vector<std::string> savedTextureNames;
        QStringList savedTexturePaths;
        const bool hasTextureAssociations =
            !mesh.textures.empty()
            || (textureContext
                && ((textureContext->textureFileNames && !textureContext->textureFileNames->isEmpty())
                    || (textureContext->textureFilePaths && !textureContext->textureFilePaths->isEmpty())
                    || (textureContext->textureAssets && !textureContext->textureAssets->empty())));
        const bool writesTextures = (ext == QLatin1String("ply") || ext == QLatin1String("obj"))
            && saveWritesTextureReferences(saveMask) && hasTextureAssociations;
        if (writesTextures) {
            if (!prepareTextureReferences(filename, mesh, textureContext, options.copyAssociatedTextures,
                                          savedTextureNames, savedTexturePaths))
                return kErrSaveTextureCopyFailed;
            std::swap(mesh.textures, savedTextureNames);
        }
        const auto restoreTextures = qScopeGuard([&] {
            if (writesTextures)
                std::swap(mesh.textures, savedTextureNames);
        });
        const auto reportTextures = [&](int err) {
            if (err == 0 && writesTextures && textureContext && textureContext->savedTexturePaths)
                *textureContext->savedTexturePaths = savedTexturePaths;
            return err;
        };

        if (ext == QLatin1String("ply")) {
            // Polygon reconstruction traverses faux edges through FF adjacency.
            // Keep this ancillary OCF component enabled only for the export.
            const bool restoreDisabledFF =
                (saveMask & vcg::tri::io::Mask::IOM_BITPOLYGONAL) != 0
                && !mesh.face.IsFFAdjacencyEnabled();
            if (restoreDisabledFF)
                mesh.face.EnableFFAdjacency();
            vcg::tri::io::PlyInfo info;
            preparePlyScalarSave(mesh, saveMask, options, info);
            const int err = vcg::tri::io::ExporterPLY<VCGMesh>::Save(mesh, path, options.binary, info, cb);
            if (restoreDisabledFF)
                mesh.face.DisableFFAdjacency();
            return reportTextures(encodeExporterError(kErrSavePlyBase, err));
        }
        if (ext == QLatin1String("obj") || ext == QLatin1String("off")) {
            const bool restoreDisabledFF =
                (saveMask & vcg::tri::io::Mask::IOM_BITPOLYGONAL) != 0
                && !mesh.face.IsFFAdjacencyEnabled();
            if (restoreDisabledFF)
                mesh.face.EnableFFAdjacency();
            const bool obj = ext == QLatin1String("obj");
            const int err = obj
                ? vcg::tri::io::ExporterOBJ<VCGMesh>::Save(mesh, path, saveMask, cb)
                : vcg::tri::io::ExporterOFF<VCGMesh>::Save(mesh, path, saveMask);
            if (restoreDisabledFF)
                mesh.face.DisableFFAdjacency();
            return reportTextures(encodeExporterError(obj ? kErrSaveObjBase : kErrSaveOffBase, err));
        }
        if (ext == QLatin1String("stl")) {
            const int err =
                vcg::tri::io::ExporterSTL<VCGMesh>::Save(mesh, path, options.binary, saveMask);
            return encodeExporterError(kErrSaveStlBase, err);
        }

        return kErrSaveUnsupportedFormat;
    }

    QString saveFilterString() const override
    {
        return QObject::tr("PLY (*.ply);;Wavefront OBJ (*.obj);;STL (*.stl);;OFF (*.off)");
    }

    int saveMaskCapability(const QString &filename) const override
    {
        return saveMaskCapabilityForExtension(normalizedExtension(filename));
    }

    QString errorString(int errCode) const override
    {
        if (errCode == kErrPtxOpen)
            return QObject::tr("Cannot open the PTX file.");
        if (errCode == kErrPtxRead)
            return QObject::tr("A scan of the PTX file could not be read: a malformed header, a size "
                               "too large, or a file ending before the scan does.");
        if (errCode == kErrSaveUnsupportedFormat)
            return QObject::tr("Unsupported export format");
        if (errCode == kErrSaveTextureCopyFailed)
            return QObject::tr("Failed to write or copy one or more texture files");

        int exporterErr = 0;
        if (decodeExporterError(errCode, kErrLoadPlyBase, &exporterErr))
            return QString::fromLatin1(PlyImporter::ErrorMsg(exporterErr));
        if (decodeExporterError(errCode, kErrSavePlyBase, &exporterErr))
            return QString::fromLatin1(vcg::tri::io::ExporterPLY<VCGMesh>::ErrorMsg(exporterErr));
        if (decodeExporterError(errCode, kErrSaveObjBase, &exporterErr))
            return QString::fromLatin1(vcg::tri::io::ExporterOBJ<VCGMesh>::ErrorMsg(exporterErr));
        if (decodeExporterError(errCode, kErrSaveStlBase, &exporterErr))
            return QString::fromLatin1(vcg::tri::io::ExporterSTL<VCGMesh>::ErrorMsg(exporterErr));
        if (decodeExporterError(errCode, kErrSaveOffBase, &exporterErr))
            return QString::fromLatin1(vcg::tri::io::ExporterOFF<VCGMesh>::ErrorMsg(exporterErr));

        return QString::fromLatin1(vcg::tri::io::Importer<VCGMesh>::ErrorMsg(errCode));
    }

    bool isLoadErrorCritical(const QString &filename, int errCode) const override
    {
        if (normalizedExtension(filename) == QLatin1String("ptx"))
            return true;
        if (int plyErr = 0; decodeExporterError(errCode, kErrLoadPlyBase, &plyErr))
            return PlyImporter::ErrorCritical(plyErr);
        return vcg::tri::io::Importer<VCGMesh>::ErrorCritical(errCode);
    }

private:
    // VCGLib's importer, with the file's scalars (preparePlyScalars).
    static int loadPly(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask,
        MeshIOLoadContext &context)
    {
        const QByteArray path = QFile::encodeName(filename);
        vcg::tri::io::PlyInfo info;
        info.cb = cb;
        preparePlyScalars(path.constData(), mesh, info, context);
        const int err = PlyImporter::Open(mesh, path.constData(), info);
        if (outLoadMask)
            *outLoadMask = info.mask;
        return encodeExporterError(kErrLoadPlyBase, err);
    }

    // All the scans in one layer, as E57 does; sceneLayerCount says Import Layers reads them apart.
    static int loadPtx(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask,
        MeshIOLoadContext &context)
    {
        std::vector<std::unique_ptr<VCGMesh>> scans;
        int loadMask = 0;
        if (const int err = readPtxScans(filename, context.options, cb, scans, loadMask))
            return err;
        mesh.Clear();
        for (const auto &scan : scans)
            vcg::tri::Append<VCGMesh, VCGMesh>::Mesh(mesh, *scan);
        context.sceneLayerCount = int(scans.size());
        context.currentScalarNames[size_t(Element::Vertex)] = QString::fromLatin1(kPtxScalarName);
        if (outLoadMask)
            *outLoadMask = loadMask;
        return 0;
    }

    static std::vector<MeshFilterParameterDescriptor> ptxLoadParameters()
    {
        MeshFilterParameterDescriptor points;
        points.id = QString::fromLatin1(kPtxPointsOnly);
        points.label = QObject::tr("Points only");
        points.helpMarkdown = QObject::tr(
            "A PTX scan is a grid of samples taken by the scanner row by row. On, each scan is read as "
            "a point cloud, with a normal and radius estimated from its grid neighbors; isolated "
            "samples, which get no normal, are left out. Off, neighboring samples are joined into "
            "triangles.");
        points.type = MeshFilterParameterType::Bool;
        points.defaultValue = true;

        MeshFilterParameterDescriptor flip;
        flip.id = QString::fromLatin1(kPtxFlipFaces);
        flip.label = QObject::tr("Flip orientation");
        flip.helpMarkdown = QObject::tr(
            "Scanners write the grid in opposite directions (Leica's exporter counterclockwise, "
            "FARO's clockwise), so the normals of one come out pointing away from the scanner. On, "
            "they are turned around.");
        flip.type = MeshFilterParameterType::Bool;
        flip.defaultValue = false;

        MeshFilterParameterDescriptor angle;
        angle.id = QString::fromLatin1(kPtxMaxAngle);
        angle.label = QObject::tr("Max angle (deg)");
        angle.helpMarkdown = QObject::tr(
            "Neighboring samples whose surface is seen from the scanner at a grazing angle are "
            "usually on two different surfaces, one behind the other. Triangles, and for points "
            "the neighbors used to estimate the normal, seen at more than this angle from the "
            "scanner's line of sight are left out.");
        angle.type = MeshFilterParameterType::Double;
        angle.defaultValue = 85.0;
        angle.minValue = 0.0;
        angle.maxValue = 90.0;
        angle.decimals = 1;
        return { points, flip, angle };
    }
};
}

void registerVcgImportPlugin(MeshIOPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<VCGImportPlugin>());
}
