#pragma once

#include "lengthunit.h"
#include "meshfilterplugin.h"
#include "vcgmesh.h"
#include <vcg/math/shot.h>
#include <QImage>
#include <QMatrix4x4>
#include <QString>
#include <QStringList>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

struct MeshIOTextureAsset
{
    QString name;
    QString sourcePath;
    QImage image;

    bool hasImage() const
    {
        return !image.isNull();
    }

    bool hasSourcePath() const
    {
        return !sourcePath.trimmed().isEmpty();
    }
};

// Which channel of its image a texture is read from: all three color channels (base color,
// normal, emissive), or one, as glTF packs roughness in green and metallic in blue of one image
// and USD names the output it connects.
enum class MeshIOTextureChannel { RGB, R, G, B, A };

struct MeshIOMaterialTextureRef
{
    QString fileName;
    QString filePath;
    int assetIndex = -1;
    MeshIOTextureChannel channel = MeshIOTextureChannel::RGB;

    bool isValid() const
    {
        return assetIndex >= 0 || !fileName.trimmed().isEmpty() || !filePath.trimmed().isEmpty();
    }
};

enum class MeshIOAlphaMode { Opaque, Mask, Blend };

// A material: the metallic-roughness model that glTF 2.0 and USD's UsdPreviewSurface share
// (docs/design/data_model.md, "Materials and USD"). The view draws the base color, normal,
// occlusion, roughness and metallic; the base color factor, emissive and alpha are kept and
// written back, and not drawn yet.
struct MeshIOMaterialSlot
{
    QString name;
    MeshIOMaterialTextureRef baseColorTexture;
    MeshIOMaterialTextureRef normalTexture;
    MeshIOMaterialTextureRef occlusionTexture;
    MeshIOMaterialTextureRef roughnessTexture;
    MeshIOMaterialTextureRef metallicTexture;
    MeshIOMaterialTextureRef emissiveTexture;
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    float roughnessFactor = 1.0f;
    // Multiplies the base color texture; its alpha is the opacity.
    std::array<float, 4> baseColorFactor { 1.0f, 1.0f, 1.0f, 1.0f };
    // 0, a dielectric, unless a file says otherwise (glTF's own default, 1, is applied by its
    // importer when a material omits it).
    float metallicFactor = 0.0f;
    std::array<float, 3> emissiveFactor { 0.0f, 0.0f, 0.0f };
    MeshIOAlphaMode alphaMode = MeshIOAlphaMode::Opaque;
    float alphaCutoff = 0.5f;
};

enum class MeshIOTextureRole { BaseColor, Normal, Occlusion, Roughness, Metallic, Emissive };

// Calls f(role, ref) on every texture reference of slot, in the order of MeshIOTextureRole: the
// one walk over a material's textures, so that a reference added here is seen everywhere.
template<class Slot, class F>
void forEachTextureRef(Slot &slot, F &&f)
{
    f(MeshIOTextureRole::BaseColor, slot.baseColorTexture);
    f(MeshIOTextureRole::Normal, slot.normalTexture);
    f(MeshIOTextureRole::Occlusion, slot.occlusionTexture);
    f(MeshIOTextureRole::Roughness, slot.roughnessTexture);
    f(MeshIOTextureRole::Metallic, slot.metallicTexture);
    f(MeshIOTextureRole::Emissive, slot.emissiveTexture);
}

struct MeshIOMaterialSet
{
    std::vector<MeshIOMaterialSlot> entries;
    // In-memory texture images an importer hands over alongside the material refs, so that
    // embedded textures need no file. Only on the way in: Document::loadMesh moves them to the
    // layer (MeshEntry::textureAssets, which a ref's assetIndex then names), and the material
    // set a layer keeps has none.
    std::vector<MeshIOTextureAsset> textureAssets;

    bool empty() const { return entries.empty(); }
    void clear() { entries.clear(); textureAssets.clear(); }
};

struct MeshIOSaveOptions
{
    // vcg::tri::io::Mask bits to export.
    int mask = 0;
    // Preferred binary/text mode when format supports it.
    bool binary = true;
    // Optional hint used by formats supporting embedded textures (e.g. glTF/glb).
    bool embedTextures = false;
    // For formats that refer to texture files (PLY TextureFile comments, OBJ map_Kd). A texture
    // with no file of its own is always written next to the mesh; this also copies there the
    // ones that have a file, which are otherwise referred to where they are.
    bool copyAssociatedTextures = false;
    // Optional hint for formats supporting Draco geometry compression (e.g. glTF/glb).
    bool dracoCompression = false;
    // Compression level in [0, 10], where 10 prefers smaller output over speed.
    int dracoCompressionLevel = 7;
    // The document's unit (Unknown when the user has not said), for formats that record one.
    // Document::saveMesh fills it in; a caller's value is replaced.
    LengthUnit unit = LengthUnit::Unknown;
    // The document origin (zero when it has none), in double precision. A georeferenced
    // format (isGeoreferenced) adds it back, in double, to write true coordinates; every
    // other format writes the coordinates as the layer holds them, relative to it.
    // Document::saveMesh fills it in.
    vcg::Point3d origin = vcg::Point3d(0, 0, 0);
    // The names of the layer's current scalars -- the values in Q() -- indexed by
    // MeshScalars::Element (vertex, face, edge): "quality" for one nobody named, empty for an
    // element that has none. For the formats that can record them; the scalars that are not
    // current are the mesh's named float attributes (MeshScalars::storedNames). Document::saveMesh
    // fills it in.
    std::array<QString, 3> currentScalarNames;
};

// What a load is told, and tells back, besides the mesh.
struct MeshIOLoadContext
{
    // In and out: the point the mesh's coordinates are relative to, in the file's coordinates
    // and in double precision -- the document origin (Document::origin). A georeferenced
    // format (isGeoreferenced) subtracts it in double, before converting to float, since
    // float keeps only multiples of 0.5 at 5,000,000. Given none, such a format sets one when
    // the file lies far from zero (isFarFromZero), and none otherwise. Other formats leave it
    // alone: their coordinates are taken as they are, relative to it.
    std::optional<vcg::Point3d> origin;
    // Out: the unit the file says its coordinates are in, for the formats that say one -- by
    // their definition (glTF and E57 are in meters) or in the file (3MF). Unknown when the
    // file does not say, which is what most formats do.
    LengthUnit unit = LengthUnit::Unknown;
    // In: the load options (loadParameters), every declared one, resolved and validated by
    // the Document; empty for a format that declares none.
    MeshFilterParameterValues options;
    // Out: what the load did that the log should keep -- the importer's progress callback
    // only shows a passing line.
    QStringList messages;
    // Out, from a format that holds scenes (holdsScenes): how many layers loadScene would make
    // of the file that load() has just merged into one. Above 1 the Document says that Import
    // Layers reads them apart.
    int sceneLayerCount = 0;
    // Out: what the file calls the scalars it loaded into Q(), indexed by MeshScalars::Element
    // (vertex, face, edge); empty for the default name, "quality". The scalars that are not
    // current are loaded as named float attributes, under names that are identifiers
    // (MeshScalars::isValidName). The Document refuses a current name that is not one, or that
    // an attribute of the element already has.
    std::array<QString, 3> currentScalarNames;
};

// Whether a box lies too far from zero for float coordinates: the float step at its centre is
// coarser than kFarFromZeroTolerance of its size: beyond about 84 diagonals from zero, since
// float keeps 24 bits. A UTM survey is far by any measure -- at 5,000,000 m the step is 0.5 m
// -- while a scan in its scanner's frame, or a crop of a survey spanning 1 m in each axis saved
// 100 m from the document origin (held to 4 micrometers), is not. A box with no size is never far: a single point loses
// nothing to rounding. The rule by which a georeferenced importer chooses an origin, and by
// which the Document refuses a layer it could not hold precisely (Document::originRefusal).
inline constexpr double kFarFromZeroTolerance = 1e-5;
inline bool isFarFromZero(const vcg::Box3d &box)
{
    if (box.IsNull() || box.Diag() == 0)
        return false;
    const float centre = float(box.Center().Norm());
    return std::nextafter(centre, std::numeric_limits<float>::infinity()) - centre > kFarFromZeroTolerance * box.Diag();
}

// How a georeferenced importer turns the double positions it reads into float vertices, in one
// pass over the file (MeshIOLoadContext::origin). Given an origin, each point is relative to
// it. Given none, each is first relative to the first point, rounded; finish() then chooses the
// origin -- the corner of the points' bounding box rounded down to whole units, when they lie
// far from zero (isFarFromZero), none otherwise -- and moves the vertices to it, or back to the
// file's own coordinates.
class GeoreferencedPlacement
{
public:
    explicit GeoreferencedPlacement(const std::optional<vcg::Point3d> &origin)
        : m_originGiven(origin.has_value()), m_shift(origin.value_or(vcg::Point3d(0, 0, 0)))
    {
    }

    vcg::Point3f place(const vcg::Point3d &p)
    {
        if (!m_originGiven && m_bounds.IsNull())
            m_shift = vcg::Point3d(std::round(p[0]), std::round(p[1]), std::round(p[2]));
        m_bounds.Add(p);
        return vcg::Point3f::Construct(p - m_shift);
    }

    // The bounding box of the points placed so far, in the file's coordinates.
    const vcg::Box3d &bounds() const { return m_bounds; }

    // Once every vertex of mesh has been placed: sets origin when none was given.
    void finish(VCGMesh &mesh, std::optional<vcg::Point3d> &origin) const
    {
        if (m_originGiven)
            return;
        if (isFarFromZero(m_bounds))
            origin = vcg::Point3d(std::floor(m_bounds.min[0]), std::floor(m_bounds.min[1]), std::floor(m_bounds.min[2]));
        const vcg::Point3d move = m_shift - origin.value_or(vcg::Point3d(0, 0, 0));
        if (move != vcg::Point3d(0, 0, 0))
            for (auto &v : mesh.vert)
                v.P() = vcg::Point3f::Construct(vcg::Point3d::Construct(v.P()) + move);
    }

private:
    bool m_originGiven = false;
    vcg::Point3d m_shift;
    vcg::Box3d m_bounds;
};

// One layer of a scene file (MeshIOPlugin::holdsScenes), as loadScene gives it: its mesh in
// the coordinates of its own prim or node, and the matrix that places it, which becomes the
// layer matrix. Wedge texture coordinates are enabled on mesh; the Document disables them
// when loadMask says there are none.
struct MeshIOSceneLayer
{
    std::unique_ptr<VCGMesh> mesh = std::make_unique<VCGMesh>();
    int loadMask = 0;
    MeshIOMaterialSet materialSet;
    QMatrix4x4 transform;
    QString label;
    bool visible = true;
    // As MeshIOLoadContext::currentScalarNames, for this layer.
    std::array<QString, 3> currentScalarNames;
};

struct MeshIOTextureContext;

// One layer handed to saveScene: its mesh, what of it to write (mask), the matrix that places
// it, written as the prim's transform rather than baked, its label, and its textures.
struct MeshIOSceneLayerView
{
    VCGMesh *mesh = nullptr;
    int mask = 0;
    QMatrix4x4 transform;
    QString label;
    const MeshIOTextureContext *textures = nullptr;
    // As MeshIOSaveOptions::currentScalarNames, for this layer.
    std::array<QString, 3> currentScalarNames;
};

// Where the image file a mesh file names is (meshFilePath, the name as the file states it), or
// empty when no file can be found. The stated path comes first, as it is or relative to the mesh
// file's folder. Files moved between machines and tools often name their textures slightly
// wrong, so when nothing is there it is guessed, in this order:
// - the stated path's tails, from the longest, under the mesh's folder and its parent: a path
//   absolute on another machine, or relative to another folder, still ends in the folders that
//   came along ("C:\work\scan\textures\a.png" finds "textures/a.png" or "../textures/a.png");
// - the file name in the mesh's folder, its parent, and the immediate subfolders of both (a
//   missing "texture/" or "../textures/"), ignoring case (a name written on Windows);
// - then a file there with the same name and another image extension (a .tga converted to .png).
// guessed, when given, says whether the result is a guess, which the caller should log.
QString findTextureFile(const QString &meshFilePath, const QString &stated, bool *guessed = nullptr);

// The load option of the formats that declare an up axis (USD, glTF): MeshLab keeps a file's
// own frame, so a Y-up file is read as it is unless the user asks to turn it Z-up. Not the
// default and never automatic; when applied, the log says so (docs/design/data_model.md,
// "Frames are kept").
namespace UpAxisOption {
inline constexpr const char *kId = "rotateYUpToZUp";
MeshFilterParameterDescriptor descriptor();
// Whether a load was asked to turn a Y-up file Z-up.
bool requested(const MeshIOLoadContext &context);
// Turns mesh Z-up, +90 degrees about X, positions and normals, when the file is Y-up and the
// option asks for it; either way, a Y-up file leaves a log line saying which.
void apply(VCGMesh &mesh, bool fileIsYUp, MeshIOLoadContext &context);
// The same for a scene's layers: they keep their coordinates, and the rotation goes in front of
// every layer matrix.
void apply(std::vector<MeshIOSceneLayer> &layers, bool fileIsYUp, MeshIOLoadContext &context);
}

// On save, an asset's sourcePath is the file holding exactly its image (Document::saveMesh
// resolves it), so a saver copies or refers to that file and writes the image only when the
// path is empty.
struct MeshIOTextureContext
{
    const QStringList *textureFileNames = nullptr;
    const QStringList *textureFilePaths = nullptr;
    const std::vector<MeshIOTextureAsset> *textureAssets = nullptr;
    const MeshIOMaterialSet *materialSet = nullptr;
    // Out, on save: one entry per asset, the absolute path of the file that now holds it --
    // written, copied or referred to -- or the mesh file itself when packed inside it; empty
    // when this save did not store it. A saver that stores no texture leaves it alone.
    QStringList *savedTexturePaths = nullptr;
};

// What a material's texture reference names when a writer saves it: the asset (ref.assetIndex,
// else, for a reference that names nothing, fallbackAsset, the material slot's own index, as
// mesh.textures pairs slots with assets),
// and the file that holds exactly its image -- empty when no file does, and the asset's pixels
// are to be written. The one lookup the writers share.
struct MeshIOTextureSource
{
    const MeshIOTextureAsset *asset = nullptr;
    int assetIndex = -1;
    QString filePath;
};
MeshIOTextureSource textureSourceToSave(const MeshIOMaterialTextureRef &ref, int fallbackAsset,
    const VCGMesh &mesh, const MeshIOTextureContext *context);

// An image a mesh file carries with the camera that took it, in the coordinates load() gives
// the mesh: E57 holds a scan's photos this way. Document::loadMesh makes each a raster.
struct MeshIORaster
{
    QString name;
    QImage image;
    vcg::Shot<float> shot;
};

struct MeshIOCapabilities
{
    int mask = 0;
    bool materials = false;
    bool textureImages = false;
};

// Abstract interface for a mesh I/O plugin.
// Implement this to add support for new file formats.
class MeshIOPlugin
{
public:
    virtual ~MeshIOPlugin() = default;

    // Stable plugin identifier used for preferences/settings (non-localized).
    virtual QString pluginId() const = 0;

    // Human-readable plugin name.
    virtual QString name() const = 0;

    // Supported file extensions (lowercase, without leading dot), e.g. {"ply", "obj"}.
    virtual QStringList supportedExtensions() const = 0;

    // Returns true if this plugin can handle the given filename (by extension).
    virtual bool canLoad(const QString &filename) const = 0;

    // Data categories that this format can import. Actual files may contain a subset.
    virtual MeshIOCapabilities loadCapabilities(const QString &filename) const
    {
        (void) filename;
        return {};
    }

    // Loads the mesh from filename into mesh.
    // The optional callback cb follows vcg::CallBackPos convention for progress reporting.
    // If outLoadMask is non-null, the plugin can store vcg::tri::io::Mask bits describing
    // which attributes were found in the input file.
    // Returns 0 on success, a non-zero error code otherwise.
    virtual int load(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask) const = 0;

    // Optional extended load path for material channel metadata (PBR-related texture channels).
    // Default behavior keeps backward compatibility: clear metadata and fallback to load().
    virtual int load(
        const QString &filename,
        VCGMesh &mesh,
        vcg::CallBackPos *cb,
        int *outLoadMask,
        MeshIOMaterialSet *outMaterialSet) const
    {
        if (outMaterialSet)
            outMaterialSet->clear();
        return load(filename, mesh, cb, outLoadMask);
    }

    // Also takes and reports what MeshIOLoadContext holds: the origin and the unit. Document::loadMesh
    // and reloadMesh use this overload.
    virtual int load(
        const QString &filename,
        VCGMesh &mesh,
        vcg::CallBackPos *cb,
        int *outLoadMask,
        MeshIOMaterialSet *outMaterialSet,
        MeshIOLoadContext &context) const
    {
        (void) context;
        return load(filename, mesh, cb, outLoadMask, outMaterialSet);
    }

    // The options a load of this file accepts, declared with the filter parameter schema:
    // what the format leaves to the user (whether STL's duplicated corners are merged).
    // Opening never asks: the Document fills them in from the declared defaults, the values
    // the user chose to remember for the format, and what the caller passes, and hands them to
    // load() in MeshIOLoadContext::options. Empty, the default, means the format has none.
    virtual std::vector<MeshFilterParameterDescriptor> loadParameters(const QString &filename) const
    {
        (void) filename;
        return {};
    }

    // Whether the format holds a scene: several layers, each with its matrix and label, which
    // loadScene reads as layers (docs/design/data_model.md#io-model). load() still reads
    // one mesh, the scene flattened.
    virtual bool holdsScenes(const QString &filename) const
    {
        (void) filename;
        return false;
    }
    // Whether saveScene writes layers as such a scene. Apart from holdsScenes: a format may be
    // read as layers and not written (FBX, which is import only; glTF, whose writer saves one
    // mesh).
    virtual bool savesScenes(const QString &filename) const
    {
        (void) filename;
        return false;
    }
    // Reads every mesh, point cloud and polyline of the scene as a layer of its own. options and
    // messages travel in context as for load(). Returns 0 or an error code for errorString().
    virtual int loadScene(const QString &filename, std::vector<MeshIOSceneLayer> &layers,
        vcg::CallBackPos *cb, MeshIOLoadContext &context) const
    {
        (void) filename;
        (void) layers;
        (void) cb;
        (void) context;
        return -1;
    }
    // Writes the layers as one scene file; options give the unit and the origin, the masks
    // are per layer.
    virtual int saveScene(const QString &filename, const std::vector<MeshIOSceneLayerView> &layers,
        const MeshIOSaveOptions &options, vcg::CallBackPos *cb) const
    {
        (void) filename;
        (void) layers;
        (void) options;
        (void) cb;
        return -1;
    }

    // Whether the format's coordinates are true, georeferenced ones (E57): it subtracts the
    // document origin on load and adds it back on save (MeshIOLoadContext, MeshIOSaveOptions).
    // The others hold coordinates relative to it, both ways.
    virtual bool isGeoreferenced(const QString &filename) const
    {
        (void) filename;
        return false;
    }

    // The images the file holds with their cameras, read after a successful load(). Most
    // formats have none. The cameras are relative to the origin the load used (context, as
    // load() left it). What could not be read goes to warnings, for the log: it never fails the
    // mesh load.
    virtual std::vector<MeshIORaster> loadRasters(
        const QString &filename, const MeshIOLoadContext &context, QStringList &warnings) const
    {
        (void) filename;
        (void) context;
        (void) warnings;
        return {};
    }

    // Qt file dialog filter string for this plugin's formats, e.g. "Mesh Files (*.ply *.obj)".
    virtual QString filterString() const = 0;

    // Human-readable error message for a given error code returned by load().
    virtual QString errorString(int errCode) const = 0;

    // Some formats can return a usable mesh together with a warning.
    virtual bool isLoadErrorCritical(const QString &filename, int errCode) const
    {
        (void) filename;
        return errCode != 0;
    }

    // Returns true if this plugin can save the given filename (typically by extension).
    virtual bool canSave(const QString &filename) const
    {
        (void) filename;
        return false;
    }

    // Saves the mesh to filename using the requested save options.
    // Returns 0 on success, a non-zero error code otherwise.
    virtual int save(
        const QString &filename,
        VCGMesh &mesh,
        const MeshIOSaveOptions &options,
        vcg::CallBackPos *cb) const
    {
        (void) filename;
        (void) mesh;
        (void) options;
        (void) cb;
        return -1;
    }

    // Optional extended save path for mesh-owned texture assets/materials.
    // Default behavior keeps backward compatibility with exporters that only
    // need the legacy VCGMesh fields.
    virtual int save(
        const QString &filename,
        VCGMesh &mesh,
        const MeshIOSaveOptions &options,
        vcg::CallBackPos *cb,
        const MeshIOTextureContext *textureContext) const
    {
        (void) textureContext;
        return save(filename, mesh, options, cb);
    }

    // Qt file dialog filter string for save operation, e.g. "PLY (*.ply);;OBJ (*.obj)".
    // Empty by default if plugin does not support export.
    virtual QString saveFilterString() const
    {
        return QString();
    }

    // Exportable attribute capability mask for filename's format (vcg::tri::io::Mask bits).
    // Returns 0 when unknown/unsupported.
    virtual int saveMaskCapability(const QString &filename) const
    {
        (void) filename;
        return 0;
    }

    virtual MeshIOCapabilities saveCapabilities(const QString &filename) const
    {
        return { saveMaskCapability(filename), false, false };
    }
};
