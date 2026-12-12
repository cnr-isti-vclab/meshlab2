#include "threemfplugin.h"

#include "meshioplugin.h"
#include "meshiopluginmanager.h"

#include <lib3mf_implicit.hpp>

#include <vcg/complex/algorithms/update/bounding.h>
#include <vcg/complex/algorithms/update/normal.h>
#include <vcg/complex/allocate.h>
#include <wrap/io_trimesh/io_mask.h>

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMatrix4x4>
#include <QObject>
#include <QVector4D>

#include <array>
#include <cstdint>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <stdexcept>
#include <vector>

namespace {

enum ErrorCode {
    Ok = 0,
    OpenError = -1,
    ParseError = -2,
    EmptyError = -3,
    InvalidGeometryError = -4,
    WriteError = -5
};

using Mask = vcg::tri::io::Mask;

void progress(vcg::CallBackPos *cb, int value, const QString &message)
{
    if (!cb)
        return;
    const QByteArray bytes = message.toLocal8Bit();
    (*cb)(value, bytes.constData());
}

// 3MF transforms are 4x3, the last row being the translation, applied to row vectors.
QMatrix4x4 matrix(const Lib3MF::sTransform &t)
{
    return QMatrix4x4(
        t.m_Fields[0][0], t.m_Fields[1][0], t.m_Fields[2][0], t.m_Fields[3][0],
        t.m_Fields[0][1], t.m_Fields[1][1], t.m_Fields[2][1], t.m_Fields[3][1],
        t.m_Fields[0][2], t.m_Fields[1][2], t.m_Fields[2][2], t.m_Fields[3][2],
        0.0f, 0.0f, 0.0f, 1.0f);
}

Lib3MF::sTransform transform(const QMatrix4x4 &m)
{
    Lib3MF::sTransform t {};
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 3; ++row)
            t.m_Fields[column][row] = m(row, column);
    return t;
}

vcg::Color4b color(const Lib3MF::sColor &c)
{
    return vcg::Color4b(c.m_Red, c.m_Green, c.m_Blue, c.m_Alpha);
}

// lib3mf objects keep a plain pointer to the wrapper that made them, so the two live together.
struct Library {
    Lib3MF::PWrapper wrapper = Lib3MF::CWrapper::loadLibrary();
    Lib3MF::PModel model = wrapper->CreateModel();
};

// ---------------------------------------------------------------------------------------------
// Import

// What is read into one mesh: one layer of a scene, or the whole file merged.
struct ImportContext {
    Lib3MF::PModel model;
    VCGMesh &mesh;
    MeshIOMaterialSet *materials = nullptr;
    QStringList *messages = nullptr;
    // A texture's slot in mesh.textures, by its resource id: only the textures the mesh uses.
    std::map<Lib3MF_uint32, int> textureSlots;
    // A colored triangle's three corner colors, by face index; 3MF colors corners, not faces.
    std::vector<std::array<vcg::Color4b, 3>> cornerColors;
    std::vector<bool> colored;
    bool hasTexcoords = false;
    std::set<QString> skipped;
    int meshObjects = 0;
};

int textureSlot(ImportContext &ctx, const Lib3MF::PTexture2D &texture)
{
    const Lib3MF_uint32 id = texture->GetUniqueResourceID();
    if (const auto it = ctx.textureSlots.find(id); it != ctx.textureSlots.end())
        return it->second;
    const auto attachment = texture->GetAttachment();
    if (!attachment)
        return -1;
    std::vector<Lib3MF_uint8> bytes;
    attachment->WriteToBuffer(bytes);
    QImage image;
    image.loadFromData(bytes.data(), int(bytes.size()));
    const int slot = int(ctx.textureSlots.size());
    const bool jpeg = texture->GetContentType() == Lib3MF::eTextureType::JPEG;
    const QString name = QStringLiteral("3mf_texture_%1.%2").arg(id).arg(jpeg ? "jpg" : "png");
    ctx.textureSlots.emplace(id, slot);
    ctx.mesh.textures.push_back(name.toStdString());
    if (ctx.materials) {
        MeshIOTextureAsset asset;
        asset.name = name;
        asset.image = image;
        ctx.materials->textureAssets.push_back(std::move(asset));
        MeshIOMaterialSlot material;
        material.name = QObject::tr("3MF texture %1").arg(slot + 1);
        material.baseColorTexture.fileName = name;
        material.baseColorTexture.assetIndex = slot;
        ctx.materials->entries.push_back(std::move(material));
    }
    return slot;
}

void appendProperties(ImportContext &ctx, const Lib3MF::PMeshObject &source, int firstFace, int triangleCount)
{
    std::vector<Lib3MF::sTriangleProperties> all;
    source->GetAllTriangleProperties(all);
    // A triangle with no property of its own has the object's, when it has one.
    Lib3MF::sTriangleProperties objectLevel {};
    Lib3MF_uint32 objectResource = 0, objectProperty = 0;
    if (source->GetObjectLevelProperty(objectResource, objectProperty)) {
        objectLevel.m_ResourceID = objectResource;
        objectLevel.m_PropertyIDs[0] = objectLevel.m_PropertyIDs[1] = objectLevel.m_PropertyIDs[2] = objectProperty;
    }
    for (int i = 0; i < triangleCount && i < int(all.size()); ++i) {
        const Lib3MF::sTriangleProperties &properties = all[size_t(i)].m_ResourceID != 0 ? all[size_t(i)] : objectLevel;
        if (properties.m_ResourceID == 0)
            continue;
        const int faceIndex = firstFace + i;
        VCGFace &face = ctx.mesh.face[size_t(faceIndex)];
        switch (ctx.model->GetPropertyTypeByID(properties.m_ResourceID)) {
        case Lib3MF::ePropertyType::BaseMaterial: {
            // A base material is not interpolated: the first index stands for the triangle.
            const auto group = ctx.model->GetBaseMaterialGroupByID(properties.m_ResourceID);
            const vcg::Color4b c = color(group->GetDisplayColor(properties.m_PropertyIDs[0]));
            ctx.cornerColors[size_t(faceIndex)] = { c, c, c };
            ctx.colored[size_t(faceIndex)] = true;
            break;
        }
        case Lib3MF::ePropertyType::Colors: {
            const auto group = ctx.model->GetColorGroupByID(properties.m_ResourceID);
            for (int corner = 0; corner < 3; ++corner)
                ctx.cornerColors[size_t(faceIndex)][size_t(corner)] = color(group->GetColor(properties.m_PropertyIDs[corner]));
            ctx.colored[size_t(faceIndex)] = true;
            break;
        }
        case Lib3MF::ePropertyType::TexCoord: {
            const auto group = ctx.model->GetTexture2DGroupByID(properties.m_ResourceID);
            const int slot = textureSlot(ctx, group->GetTexture2D());
            if (slot < 0)
                break;
            for (int corner = 0; corner < 3; ++corner) {
                const auto uv = group->GetTex2Coord(properties.m_PropertyIDs[corner]);
                face.WT(corner).U() = float(uv.m_U);
                face.WT(corner).V() = float(uv.m_V);
                face.WT(corner).N() = short(slot);
            }
            ctx.hasTexcoords = true;
            break;
        }
        case Lib3MF::ePropertyType::Composite:
            ctx.skipped.insert(QObject::tr("composite materials"));
            break;
        case Lib3MF::ePropertyType::Multi:
            ctx.skipped.insert(QObject::tr("multi-properties"));
            break;
        default:
            break;
        }
    }
}

void appendMesh(ImportContext &ctx, const Lib3MF::PMeshObject &source, const QMatrix4x4 &world)
{
    std::vector<Lib3MF::sPosition> vertices;
    std::vector<Lib3MF::sTriangle> triangles;
    source->GetVertices(vertices);
    source->GetTriangleIndices(triangles);
    if (vertices.empty())
        return;

    const int firstVertex = ctx.mesh.VN();
    const int firstFace = ctx.mesh.FN();
    vcg::tri::Allocator<VCGMesh>::AddVertices(ctx.mesh, int(vertices.size()));
    vcg::tri::Allocator<VCGMesh>::AddFaces(ctx.mesh, int(triangles.size()));
    ctx.cornerColors.resize(ctx.mesh.face.size());
    ctx.colored.resize(ctx.mesh.face.size(), false);

    for (size_t i = 0; i < vertices.size(); ++i) {
        const Lib3MF::sPosition &p = vertices[i];
        const QVector4D transformed = world * QVector4D(
            p.m_Coordinates[0], p.m_Coordinates[1], p.m_Coordinates[2], 1.0f);
        ctx.mesh.vert[size_t(firstVertex) + i].P() =
            vcg::Point3f(transformed.x(), transformed.y(), transformed.z());
    }
    for (size_t i = 0; i < triangles.size(); ++i) {
        VCGFace &face = ctx.mesh.face[size_t(firstFace) + i];
        for (int corner = 0; corner < 3; ++corner) {
            const Lib3MF_uint32 index = triangles[i].m_Indices[corner];
            if (index >= vertices.size())
                throw std::runtime_error("3MF triangle references an invalid vertex");
            face.V(corner) = &ctx.mesh.vert[size_t(firstVertex) + index];
        }
    }
    appendProperties(ctx, source, firstFace, int(triangles.size()));
    ++ctx.meshObjects;
}

void appendObject(
    ImportContext &ctx,
    const Lib3MF::PObject &object,
    const QMatrix4x4 &world,
    std::set<Lib3MF_uint32> &path)
{
    const Lib3MF_uint32 id = object->GetUniqueResourceID();
    if (!path.insert(id).second)
        throw std::runtime_error("Cyclic 3MF component hierarchy");

    if (object->IsMeshObject()) {
        appendMesh(ctx, ctx.model->GetMeshObjectByID(id), world);
    } else if (object->IsComponentsObject()) {
        const auto components = ctx.model->GetComponentsObjectByID(id);
        for (Lib3MF_uint32 i = 0; i < components->GetComponentCount(); ++i) {
            const auto component = components->GetComponent(i);
            QMatrix4x4 child = world;
            if (component->HasTransform())
                child *= matrix(component->GetTransform());
            appendObject(ctx, component->GetObjectResource(), child, path);
        }
    }
    path.erase(id);
}

// Turns the corner colors into the mesh's: face colors when every colored triangle has one color,
// vertex colors when the corners vary and every vertex has one color wherever it is used -- as a
// writer of vertex colors leaves them, MeshLab's included -- and, when a vertex has different
// colors on different triangles, which neither can hold, face colors averaged over the corners.
int applyColors(ImportContext &ctx)
{
    VCGMesh &mesh = ctx.mesh;
    bool anyColored = false, cornersVary = false;
    for (size_t f = 0; f < mesh.face.size(); ++f) {
        if (!ctx.colored[f])
            continue;
        anyColored = true;
        const auto &c = ctx.cornerColors[f];
        cornersVary = cornersVary || c[0] != c[1] || c[0] != c[2];
    }
    if (!anyColored)
        return 0;
    if (cornersVary) {
        std::vector<bool> set(mesh.vert.size(), false);
        bool conflict = false;
        for (size_t f = 0; f < mesh.face.size() && !conflict; ++f) {
            if (!ctx.colored[f])
                continue;
            for (int corner = 0; corner < 3; ++corner) {
                VCGVertex *v = mesh.face[f].V(corner);
                const size_t vi = size_t(v - &mesh.vert.front());
                const vcg::Color4b &c = ctx.cornerColors[f][size_t(corner)];
                if (set[vi] && v->C() != c) {
                    conflict = true;
                    break;
                }
                v->C() = c;
                set[vi] = true;
            }
        }
        if (!conflict)
            return Mask::IOM_VERTCOLOR;
        if (ctx.messages)
            ctx.messages->append(QObject::tr("3MF colors a vertex differently on different triangles, "
                                             "which a layer cannot hold: read as face colors, the average "
                                             "of each triangle's corners."));
        for (VCGVertex &v : mesh.vert)
            v.C() = vcg::Color4b::White;
    }
    for (size_t f = 0; f < mesh.face.size(); ++f) {
        if (!ctx.colored[f])
            continue;
        const auto &c = ctx.cornerColors[f];
        vcg::Color4b average;
        for (int k = 0; k < 4; ++k)
            average[k] = (unsigned char)((int(c[0][k]) + int(c[1][k]) + int(c[2][k]) + 1) / 3);
        mesh.face[f].C() = cornersVary ? average : c[0];
    }
    return Mask::IOM_FACECOLOR;
}

// Normals, bounds and texture storage once the mesh is read; returns the load mask.
int finishMesh(ImportContext &ctx)
{
    VCGMesh &mesh = ctx.mesh;
    if (!ctx.hasTexcoords)
        mesh.face.DisableWedgeTexCoord();
    vcg::tri::UpdateBounding<VCGMesh>::Box(mesh);
    if (mesh.FN() > 0)
        vcg::tri::UpdateNormal<VCGMesh>::PerVertexNormalizedPerFaceNormalized(mesh);

    int loadMask = Mask::IOM_VERTCOORD | Mask::IOM_VERTNORMAL | applyColors(ctx);
    if (mesh.FN() > 0)
        loadMask |= Mask::IOM_FACEINDEX | Mask::IOM_FACENORMAL;
    if (ctx.hasTexcoords)
        loadMask |= Mask::IOM_WEDGTEXCOORD;
    if (ctx.hasTexcoords && ctx.textureSlots.size() > 1)
        loadMask |= Mask::IOM_WEDGTEXMULTI;
    if (ctx.messages)
        for (const QString &what : ctx.skipped)
            ctx.messages->append(QObject::tr("3MF %1 are not read: the triangles that use them keep no color.").arg(what));
    return loadMask;
}

LengthUnit fromModelUnit(Lib3MF::eModelUnit unit)
{
    switch (unit) {
    case Lib3MF::eModelUnit::MicroMeter: return LengthUnit::Micrometer;
    case Lib3MF::eModelUnit::MilliMeter: return LengthUnit::Millimeter;
    case Lib3MF::eModelUnit::CentiMeter: return LengthUnit::Centimeter;
    case Lib3MF::eModelUnit::Inch: return LengthUnit::Inch;
    case Lib3MF::eModelUnit::Foot: return LengthUnit::Foot;
    case Lib3MF::eModelUnit::Meter: return LengthUnit::Meter;
    }
    return LengthUnit::Unknown;
}

std::optional<Lib3MF::eModelUnit> toModelUnit(LengthUnit unit)
{
    switch (unit) {
    case LengthUnit::Micrometer: return Lib3MF::eModelUnit::MicroMeter;
    case LengthUnit::Millimeter: return Lib3MF::eModelUnit::MilliMeter;
    case LengthUnit::Centimeter: return Lib3MF::eModelUnit::CentiMeter;
    case LengthUnit::Inch: return Lib3MF::eModelUnit::Inch;
    case LengthUnit::Foot: return Lib3MF::eModelUnit::Foot;
    case LengthUnit::Meter: return Lib3MF::eModelUnit::Meter;
    case LengthUnit::Kilometer:
    case LengthUnit::Unknown: break;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
// Export

// One 3MF being written: the textures already in it, so that an image several layers or
// material slots use is stored once.
struct ExportModel {
    Library library;
    QString filename;
    vcg::CallBackPos *cb = nullptr;
    std::map<QString, Lib3MF::PTexture2D> textures;

    ExportModel(const QString &file, const MeshIOSaveOptions &options, vcg::CallBackPos *callback)
        : filename(file), cb(callback)
    {
        library.model->GetMetaDataGroup()->AddMetaData("", "Application", "MeshLab", "string", false);
        // 3MF's units are the micron, millimeter, centimeter, meter, inch and foot, and a file
        // that says none is in millimeters. Kilometers cannot be said, so a document in them is
        // written without a unit, which reads as millimeters.
        if (const std::optional<Lib3MF::eModelUnit> unit = toModelUnit(options.unit))
            library.model->SetUnit(*unit);
        else if (options.unit != LengthUnit::Unknown)
            progress(cb, 0, QObject::tr("3MF cannot say %1: the file is written without a unit.")
                                .arg(LengthUnits::name(options.unit).toLower()));
    }

    // The texture holding material slot `slot`'s base color image, added on first use; null when
    // the slot has no image. A PNG or JPEG file is stored as it is, anything else as PNG.
    Lib3MF::PTexture2D texture(const VCGMesh &mesh, int slot, const MeshIOTextureContext *context,
        QStringList *savedPaths)
    {
        const MeshIOMaterialSet *set = context ? context->materialSet : nullptr;
        const MeshIOMaterialTextureRef ref = set && slot >= 0 && slot < int(set->entries.size())
            ? set->entries[size_t(slot)].baseColorTexture : MeshIOMaterialTextureRef();
        const MeshIOTextureSource source = textureSourceToSave(ref, slot, mesh, context);
        const QString key = !source.filePath.isEmpty() ? source.filePath
            : source.asset && source.asset->hasImage()
                ? QStringLiteral("image:%1").arg(source.asset->image.cacheKey()) : QString();
        if (key.isEmpty())
            return nullptr;
        const size_t stored = textures.size();
        Lib3MF::PTexture2D &texture = textures[key];
        if (!texture) {
            QByteArray bytes;
            QByteArray format = source.filePath.isEmpty() ? QByteArray() : QImageReader::imageFormat(source.filePath);
            if (format == "png" || format == "jpeg") {
                QFile file(source.filePath);
                if (file.open(QIODevice::ReadOnly))
                    bytes = file.readAll();
            }
            if (bytes.isEmpty()) {
                const QImage image = source.filePath.isEmpty() ? source.asset->image : QImage(source.filePath);
                QBuffer buffer(&bytes);
                buffer.open(QIODevice::WriteOnly);
                if (image.isNull() || !image.save(&buffer, "PNG"))
                    return nullptr;
                format = "png";
            }
            const bool jpeg = format == "jpeg";
            const std::string path = QStringLiteral("/3D/Texture/texture_%1.%2")
                                         .arg(stored).arg(jpeg ? "jpg" : "png").toStdString();
            const auto attachment = library.model->AddAttachment(path,
                "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dtexture");
            attachment->ReadFromBuffer(std::vector<Lib3MF_uint8>(bytes.begin(), bytes.end()));
            texture = library.model->AddTexture2DFromAttachment(attachment.get());
            texture->SetContentType(jpeg ? Lib3MF::eTextureType::JPEG : Lib3MF::eTextureType::PNG);
        }
        if (savedPaths && source.assetIndex >= 0 && source.assetIndex < savedPaths->size())
            (*savedPaths)[source.assetIndex] = QFileInfo(filename).absoluteFilePath();
        return texture;
    }

    // Writes mesh as one mesh object: geometry, the texture of each textured triangle and the
    // colors of the others -- each corner its vertex's color, or every corner the face's. A
    // triangle has one property in 3MF, so a textured one keeps its texture and not its colors.
    Lib3MF::PMeshObject object(const VCGMesh &mesh, int mask, const MeshIOTextureContext *context,
        const QString &name, QStringList *savedPaths)
    {
        const auto meshObject = library.model->AddMeshObject();
        meshObject->SetName(name.toStdString());

        std::vector<Lib3MF::sPosition> vertices;
        std::vector<Lib3MF_uint32> remap(mesh.vert.size(), Lib3MF_uint32(-1));
        vertices.reserve(size_t(mesh.VN()));
        for (size_t i = 0; i < mesh.vert.size(); ++i) {
            if (mesh.vert[i].IsD())
                continue;
            remap[i] = Lib3MF_uint32(vertices.size());
            const auto &p = mesh.vert[i].cP();
            vertices.push_back({ { p.X(), p.Y(), p.Z() } });
        }

        const bool textured = (mask & Mask::IOM_WEDGTEXCOORD) && vcg::tri::HasPerWedgeTexCoord(mesh);
        const bool vertexColors = (mask & Mask::IOM_VERTCOLOR) != 0;
        const bool faceColors = !vertexColors && (mask & Mask::IOM_FACECOLOR) != 0;
        std::vector<Lib3MF::sTriangle> triangles;
        std::vector<Lib3MF::sTriangleProperties> properties;
        triangles.reserve(size_t(mesh.FN()));
        properties.reserve(size_t(mesh.FN()));

        Lib3MF::PColorGroup colors;
        std::map<std::uint32_t, Lib3MF_uint32> colorIds;
        auto colorId = [&](const vcg::Color4b &c) {
            const std::uint32_t rgba = (std::uint32_t(c[0]) << 24) | (std::uint32_t(c[1]) << 16)
                | (std::uint32_t(c[2]) << 8) | std::uint32_t(c[3]);
            if (const auto it = colorIds.find(rgba); it != colorIds.end())
                return it->second;
            if (!colors)
                colors = library.model->AddColorGroup();
            const Lib3MF_uint32 id = colors->AddColor({ c[0], c[1], c[2], c[3] });
            colorIds.emplace(rgba, id);
            return id;
        };
        struct UvGroup {
            Lib3MF::PTexture2DGroup group;
            std::map<std::pair<float, float>, Lib3MF_uint32> ids;
        };
        std::map<int, std::optional<UvGroup>> uvGroups;   // by material slot; empty: no image

        const VCGVertex *base = mesh.vert.empty() ? nullptr : &mesh.vert.front();
        for (const VCGFace &face : mesh.face) {
            if (face.IsD())
                continue;
            Lib3MF::sTriangle triangle {};
            for (int corner = 0; corner < 3; ++corner) {
                const ptrdiff_t source = base ? face.cV(corner) - base : -1;
                if (source < 0 || size_t(source) >= remap.size() || remap[size_t(source)] == Lib3MF_uint32(-1))
                    throw std::invalid_argument("face references a missing vertex");
                triangle.m_Indices[corner] = remap[size_t(source)];
            }
            triangles.push_back(triangle);

            Lib3MF::sTriangleProperties p {};
            const int slot = textured ? face.cWT(0).N() : -1;
            if (slot >= 0) {
                auto it = uvGroups.find(slot);
                if (it == uvGroups.end()) {
                    std::optional<UvGroup> group;
                    if (const auto image = texture(mesh, slot, context, savedPaths))
                        group = UvGroup { library.model->AddTexture2DGroup(image.get()), {} };
                    it = uvGroups.emplace(slot, std::move(group)).first;
                }
                if (it->second) {
                    UvGroup &group = *it->second;
                    p.m_ResourceID = group.group->GetUniqueResourceID();
                    for (int corner = 0; corner < 3; ++corner) {
                        const auto uv = std::make_pair(face.cWT(corner).U(), face.cWT(corner).V());
                        auto id = group.ids.find(uv);
                        if (id == group.ids.end())
                            id = group.ids.emplace(uv, group.group->AddTex2Coord({ uv.first, uv.second })).first;
                        p.m_PropertyIDs[corner] = id->second;
                    }
                }
            }
            if (p.m_ResourceID == 0 && (vertexColors || faceColors)) {
                for (int corner = 0; corner < 3; ++corner)
                    p.m_PropertyIDs[corner] = colorId(vertexColors ? face.cV(corner)->cC() : face.cC());
                p.m_ResourceID = colors->GetUniqueResourceID();
            }
            properties.push_back(p);
        }

        meshObject->SetGeometry(vertices, triangles);
        // lib3mf refuses per-triangle properties on an object with no object-level one, and the
        // triangles that have none take it: the first triangle's first corner stands for them.
        const Lib3MF::sTriangleProperties *first = nullptr;
        bool uniform = true;
        for (const Lib3MF::sTriangleProperties &p : properties) {
            if (p.m_ResourceID == 0)
                continue;
            if (!first)
                first = &p;
            uniform = uniform && p.m_ResourceID == first->m_ResourceID
                && p.m_PropertyIDs[0] == first->m_PropertyIDs[0] && p.m_PropertyIDs[1] == first->m_PropertyIDs[0]
                && p.m_PropertyIDs[2] == first->m_PropertyIDs[0];
        }
        if (first) {
            const Lib3MF::sTriangleProperties fallback = *first;
            meshObject->SetObjectLevelProperty(fallback.m_ResourceID, fallback.m_PropertyIDs[0]);
            if (!uniform) {
                for (Lib3MF::sTriangleProperties &p : properties)
                    if (p.m_ResourceID == 0)
                        p = { fallback.m_ResourceID,
                              { fallback.m_PropertyIDs[0], fallback.m_PropertyIDs[0], fallback.m_PropertyIDs[0] } };
                meshObject->SetAllTriangleProperties(properties);
            }
        }
        return meshObject;
    }

    void write()
    {
        library.model->QueryWriter("3mf")->WriteToFile(filename.toStdString());
    }
};

class ThreeMFPlugin final : public MeshIOPlugin
{
public:
    QString pluginId() const override { return QStringLiteral("io_3mf"); }
    QString name() const override { return QObject::tr("3MF Import/Export (lib3mf)"); }
    QStringList supportedExtensions() const override { return { QStringLiteral("3mf") }; }
    bool canLoad(const QString &filename) const override
    {
        return QFileInfo(filename).suffix().compare(QStringLiteral("3mf"), Qt::CaseInsensitive) == 0;
    }
    bool canSave(const QString &filename) const override { return canLoad(filename); }
    // Each build item is a layer, placed by its transform; components inside one are baked.
    bool holdsScenes(const QString &filename) const override { return canLoad(filename); }
    bool savesScenes(const QString &filename) const override { return canSave(filename); }
    MeshIOCapabilities loadCapabilities(const QString &) const override
    {
        return { Mask::IOM_VERTCOORD | Mask::IOM_FACEINDEX | Mask::IOM_FACECOLOR | Mask::IOM_VERTCOLOR
                | Mask::IOM_WEDGTEXCOORD | Mask::IOM_WEDGTEXMULTI,
            true, true };
    }
    QString filterString() const override { return QObject::tr("3MF Files (*.3mf)"); }
    QString saveFilterString() const override { return filterString(); }

    int load(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *mask) const override
    {
        return load(filename, mesh, cb, mask, nullptr);
    }

    int load(
        const QString &filename,
        VCGMesh &mesh,
        vcg::CallBackPos *cb,
        int *mask,
        MeshIOMaterialSet *materials) const override
    {
        MeshIOLoadContext context;
        return load(filename, mesh, cb, mask, materials, context);
    }

    int load(
        const QString &filename,
        VCGMesh &mesh,
        vcg::CallBackPos *cb,
        int *mask,
        MeshIOMaterialSet *materials,
        MeshIOLoadContext &context) const override
    {
        if (mask)
            *mask = 0;
        if (materials)
            materials->clear();
        return guarded(cb, [&] {
            const auto library = read(filename, cb);
            if (!library)
                return int(OpenError);
            mesh.Clear();
            mesh.face.EnableWedgeTexCoord();
            ImportContext ctx { library->model, mesh, materials, &context.messages };
            auto buildItems = library->model->GetBuildItems();
            const Lib3MF_uint64 count = buildItems->Count();
            Lib3MF_uint64 index = 0;
            while (buildItems->MoveNext()) {
                const auto item = buildItems->GetCurrent();
                std::set<Lib3MF_uint32> path;
                appendObject(ctx, item->GetObjectResource(),
                    item->HasObjectTransform() ? matrix(item->GetObjectTransform()) : QMatrix4x4(), path);
                progress(cb, count ? int((++index * 90) / count) : 90, QObject::tr("Reading 3MF build items..."));
            }
            if (mesh.VN() == 0)
                return int(EmptyError);
            const int loadMask = finishMesh(ctx);
            if (mask)
                *mask = loadMask;
            // Every 3MF file has a unit: the one it declares, millimeters when it does not.
            context.unit = fromModelUnit(library->model->GetUnit());
            context.sceneLayerCount = int(count);
            progress(cb, 100, QObject::tr("Loaded %1 3MF mesh object(s).").arg(ctx.meshObjects));
            return int(Ok);
        });
    }

    int loadScene(const QString &filename, std::vector<MeshIOSceneLayer> &layers,
        vcg::CallBackPos *cb, MeshIOLoadContext &context) const override
    {
        layers.clear();
        return guarded(cb, [&] {
            const auto library = read(filename, cb);
            if (!library)
                return int(OpenError);
            auto buildItems = library->model->GetBuildItems();
            const Lib3MF_uint64 count = buildItems->Count();
            while (buildItems->MoveNext()) {
                const auto item = buildItems->GetCurrent();
                const auto object = item->GetObjectResource();
                MeshIOSceneLayer layer;
                layer.mesh->face.EnableWedgeTexCoord();
                ImportContext ctx { library->model, *layer.mesh, &layer.materialSet, &context.messages };
                std::set<Lib3MF_uint32> path;
                appendObject(ctx, object, QMatrix4x4(), path);
                progress(cb, count ? int((layers.size() + 1) * 90 / count) : 90,
                    QObject::tr("Reading 3MF build items..."));
                if (layer.mesh->VN() == 0)
                    continue;
                layer.loadMask = finishMesh(ctx);
                if (item->HasObjectTransform())
                    layer.transform = matrix(item->GetObjectTransform());
                layer.label = QString::fromStdString(object->GetName()).trimmed();
                if (layer.label.isEmpty())
                    layer.label = QString::fromStdString(object->GetPartNumber()).trimmed();
                layers.push_back(std::move(layer));
            }
            if (layers.empty())
                return int(EmptyError);
            context.unit = fromModelUnit(library->model->GetUnit());
            progress(cb, 100, QObject::tr("Read %1 3MF build item(s).").arg(layers.size()));
            return int(Ok);
        });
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
        if (mesh.VN() == 0)
            return EmptyError;
        return guardedWrite(cb, [&] {
            progress(cb, 0, QObject::tr("Writing 3MF file..."));
            ExportModel out(filename, options, cb);
            const int assets = textureContext && textureContext->textureAssets
                ? int(textureContext->textureAssets->size()) : 0;
            QStringList saved(assets);
            const auto object = out.object(mesh, options.mask, textureContext,
                QFileInfo(filename).completeBaseName(), &saved);
            out.library.model->AddBuildItem(object.get(), out.library.wrapper->GetIdentityTransform());
            out.write();
            if (textureContext && textureContext->savedTexturePaths)
                *textureContext->savedTexturePaths = saved;
            progress(cb, 100, QObject::tr("Writing 3MF done."));
        });
    }

    // One mesh object and build item per layer, the layer's matrix the item's transform and its
    // name the object's; an image several layers use is stored once.
    int saveScene(const QString &filename, const std::vector<MeshIOSceneLayerView> &layers,
        const MeshIOSaveOptions &options, vcg::CallBackPos *cb) const override
    {
        if (layers.empty())
            return EmptyError;
        return guardedWrite(cb, [&] {
            ExportModel out(filename, options, cb);
            for (size_t i = 0; i < layers.size(); ++i) {
                const MeshIOSceneLayerView &layer = layers[i];
                if (!layer.mesh || layer.mesh->VN() == 0)
                    continue;
                const QMatrix4x4 &m = layer.transform;
                if (m(3, 0) != 0.0f || m(3, 1) != 0.0f || m(3, 2) != 0.0f || m(3, 3) != 1.0f)
                    progress(cb, 0, QObject::tr("3MF holds affine transforms only: the projective part of "
                                                "%1's matrix is dropped.").arg(layer.label));
                const auto object = out.object(*layer.mesh, layer.mask, layer.textures, layer.label, nullptr);
                out.library.model->AddBuildItem(object.get(), transform(m));
                progress(cb, int((i + 1) * 90 / layers.size()), QObject::tr("Writing 3MF layers..."));
            }
            out.write();
            progress(cb, 100, QObject::tr("Writing 3MF done."));
        });
    }

    int saveMaskCapability(const QString &) const override
    {
        return Mask::IOM_VERTCOORD | Mask::IOM_FACEINDEX | Mask::IOM_FACECOLOR | Mask::IOM_VERTCOLOR
            | Mask::IOM_WEDGTEXCOORD | Mask::IOM_WEDGTEXMULTI;
    }

    MeshIOCapabilities saveCapabilities(const QString &filename) const override
    {
        return { saveMaskCapability(filename), false, true };
    }

    QString errorString(int code) const override
    {
        switch (code) {
        case OpenError: return QObject::tr("Cannot open the 3MF file.");
        case ParseError: return QObject::tr("The 3MF file could not be parsed.");
        case EmptyError: return QObject::tr("The 3MF file contains no mesh geometry.");
        case InvalidGeometryError: return QObject::tr("The 3MF geometry is invalid or unsupported.");
        case WriteError: return QObject::tr("The 3MF file could not be written.");
        default: return QObject::tr("Unknown 3MF import/export error.");
        }
    }

private:
    static std::unique_ptr<Library> read(const QString &filename, vcg::CallBackPos *cb)
    {
        if (!QFileInfo::exists(filename))
            return nullptr;
        progress(cb, 0, QObject::tr("Reading 3MF file..."));
        auto library = std::make_unique<Library>();
        library->model->QueryReader("3mf")->ReadFromFile(filename.toStdString());
        return library;
    }

    template<class F>
    static int guarded(vcg::CallBackPos *cb, F &&f)
    {
        try {
            return f();
        } catch (const Lib3MF::ELib3MFException &e) {
            progress(cb, 0, QObject::tr("3MF error: %1").arg(QString::fromUtf8(e.what())));
            return ParseError;
        } catch (const std::exception &e) {
            progress(cb, 0, QObject::tr("3MF error: %1").arg(QString::fromUtf8(e.what())));
            return InvalidGeometryError;
        }
    }

    template<class F>
    static int guardedWrite(vcg::CallBackPos *cb, F &&f)
    {
        try {
            f();
            return Ok;
        } catch (const std::invalid_argument &e) {
            progress(cb, 0, QObject::tr("3MF write error: %1").arg(QString::fromUtf8(e.what())));
            return InvalidGeometryError;
        } catch (const std::exception &e) {
            progress(cb, 0, QObject::tr("3MF write error: %1").arg(QString::fromUtf8(e.what())));
            return WriteError;
        }
    }
};

} // namespace

void register3MFPlugin(MeshIOPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<ThreeMFPlugin>());
}
