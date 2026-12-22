#pragma once

#include "camerashot.h"
#include "document_undo_types.h"
#include "meshfilterplugin.h"
#include "meshioplugin.h"
#include "rasterplane.h"
#include "layerdata.h"
#include "vcgmesh.h"
#include "viewstate.h"
#include <QObject>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QMatrix4x4>
#include <QSize>
#include <cstdint>
#include <functional>
#include <QString>
#include <QStringList>
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

class MeshIOPluginManager;
class MeshFilterPluginManager;
class DocumentUndoManager;
class MeshGpuResourceCache;

class Document : public QObject
{
    Q_OBJECT
public:
    // Who is speaking. Orthogonal to LogLevel: the source answers "where did this come
    // from", the level answers "does the user want to hear it".
    enum class LogSource {
        Application,
        VCG
    };

    // Severity, ordered from loudest to quietest so a verbosity threshold is a plain
    // comparison: an entry is shown when level <= threshold.
    //   Error   the operation failed and the user must know
    //   Warning it went ahead, but degraded or partially
    //   Info    the normal narration of what happened (the default)
    //   Debug   timings, counters, mask dumps, cache and GPU bookkeeping
    enum class LogLevel {
        Error,
        Warning,
        Info,
        Debug
    };

    struct LogEntry {
        QString message;
        LogSource source = LogSource::Application;
        LogLevel level = LogLevel::Info;
        // Wall-clock stamp of when the entry was written. Kept out of the message text so
        // the view decides whether and how to render it; see
        // applicationStartMSecsSinceEpoch() for showing it as an offset from startup.
        qint64 epochMs = 0;
    };

    struct MeshEntry {
        std::uint64_t meshId = 0;
        std::uint64_t geometryRevision = 0;
        std::uint64_t materialRevision = 0;
        // Selection, colors and scalars move revisions of their own, apart from the
        // geometry: an undo state keeps them as layers beside a shared geometry copy, and
        // a GPU buffer rebuilds only for the one it shows.
        std::uint64_t selectionRevision = 0;
        std::uint64_t colorRevision = 0;
        std::uint64_t scalarRevision = 0;
        // The average distance from a vertex to its six nearest, which the @pointSpacing
        // bound token resolves to (FilterDescriptorLoader), kept for the geometryRevision it
        // was computed at: every menu refresh resolves every descriptor, and the kd-tree it
        // needs costs about 0.14 s per million points.
        mutable bool pointSpacingValid = false;
        mutable std::uint64_t pointSpacingRevision = 0;
        mutable double pointSpacing = 0;
        QMatrix4x4 transform;
        QString name;
        QString sourcePath;
        QStringList textureFileNames;
        QStringList textureFilePaths;
        std::vector<MeshIOTextureAsset> textureAssets;
        MeshIOMaterialSet materialSet;
        bool visible = true;
        int ioMask = 0;
        // The load options the layer's file was read with, every declared one; empty when its
        // format has none or the layer has no file. Reload repeats them; a save that makes
        // another file the layer's clears them.
        MeshFilterParameterValues loadOptions;
        // Logical face count for faux-edge polygon meshes; -1 for triangle meshes.
        int polygonFaceCount = -1;
        // The name of the current vertex, face and edge scalar (MeshScalars, indexed by
        // MeshScalars::Element); empty reads as "quality" while ioMask says the scalar exists.
        std::array<QString, 3> currentScalarNames;
        // Plugin-owned intermediates keyed by owner (see setLayerData). Immutable and
        // shared, so copying this map is O(entries) and never touches the payloads.
        std::map<QString, LayerDataPtr> pluginData;
        VCGMesh mesh;
    };

    struct RasterEntry {
        std::uint64_t rasterId = 0;
        std::uint64_t imageRevision = 0;
        std::uint64_t cameraRevision = 0;
        QString name;
        QString sourcePath;
        bool visible = true;
        CameraShot shot;
        // How the plane files relate to `shot`: decoding undistorts them by it, so the images
        // in memory are what the pinhole camera sees (ensureRasterPlaneImage)
        CameraLens lens;
        std::vector<RasterPlane> planes;
        int currentPlaneIndex = -1;

        RasterPlane *currentPlane()
        {
            return (currentPlaneIndex >= 0 && currentPlaneIndex < int(planes.size()))
                ? &planes[size_t(currentPlaneIndex)]
                : nullptr;
        }

        const RasterPlane *currentPlane() const
        {
            return (currentPlaneIndex >= 0 && currentPlaneIndex < int(planes.size()))
                ? &planes[size_t(currentPlaneIndex)]
                : nullptr;
        }
    };

    struct ImportPluginInfo {
        QString id;
        QString name;
        QStringList extensions;
        QHash<QString, MeshIOCapabilities> capabilities;
    };

    struct ExportPluginInfo {
        QString id;
        QString name;
        QStringList extensions;
        QHash<QString, MeshIOCapabilities> capabilities;
    };

    struct FilterInfo {
        QString key;
        QString pluginId;
        QString pluginName;
        MeshFilterDescriptor descriptor;
        bool applicable = true;
        QString applicabilityError;
    };

    struct CpuMeshMemoryStats {
        std::uint64_t meshId = 0;
        int meshIndex = -1;
        QString name;
        int vertexCapacity = 0;
        int edgeCapacity = 0;
        int faceCapacity = 0;
        qint64 vertexBytes = 0;
        qint64 vertexOcfBytes = 0;
        qint64 edgeBytes = 0;
        qint64 faceBytes = 0;
        qint64 faceOcfBytes = 0;
        qint64 customAttributeBytes = 0;
        // Whatever the plugins attached to this layer say they occupy. Self-reported, so
        // a plugin that does not implement approximateBytes() simply contributes nothing.
        qint64 pluginDataBytes = 0;
        qint64 totalBytes() const
        {
            return vertexBytes + vertexOcfBytes + edgeBytes + faceBytes + faceOcfBytes
                + customAttributeBytes + pluginDataBytes;
        }
    };

    struct CpuImageMemoryStats {
        int uniqueMeshTextureImages = 0;
        int uniqueRasterImages = 0;
        qint64 meshTextureBytes = 0;
        qint64 rasterImageBytes = 0;
        qint64 totalBytes() const { return meshTextureBytes + rasterImageBytes; }
    };

    explicit Document(QObject *parent = nullptr);
    ~Document() override;

    // errorMessage, when given, receives why the load failed -- the importer's own
    // diagnosis, which the return code alone cannot carry. Callers that open several files
    // at once need it: a per-file status-bar message is overwritten by the next file.
    //
    // label and transform, when given, are the layer's from the start. A project supplies
    // them, and applying them after the load announced the layer meant it was first shown
    // at the origin under its file name and then moved.
    //
    // options are load options of the file's format (loadParameters), by id; those not given
    // take the remembered value, then the declared default. An unknown id or a value that does
    // not fit refuses the load. The layer keeps them (MeshEntry::loadOptions), and the
    // load_mesh action records those that differ from the declared defaults.
    int loadMesh(const QString &filename, QString *errorMessage = nullptr,
                 const QString &label = QString(), const QMatrix4x4 *transform = nullptr,
                 const MeshFilterParameterValues &options = {});
    // Reads the layer's file again, with the options it was loaded with, or, when options
    // is given, with those (one undo step, "Reload with Options", recorded as reload_mesh).
    // errorMessage as for loadMesh.
    int reloadMesh(int index, const MeshFilterParameterValues *options = nullptr, QString *errorMessage = nullptr);
    // Scenes (docs/design/data_model.md#io-model). importLayers reads every mesh, point
    // cloud and polyline of a scene file (MeshIOPlugin::holdsScenes) as a layer of its own,
    // placed by its matrix and named by its label, hidden when the scene hides it: one undo
    // step ("Import Layers"), recorded as import_layers with the options that differ from the
    // defaults (options and errorMessage as for loadMesh). The layers have no file of their
    // own for now -- they cannot be reloaded, and Save asks for a file. exportVisibleLayers
    // writes the visible layers to one scene file, each with its matrix and label; it changes
    // no layer, and no layer's file (MeshIOPlugin::savesScenes). Both return 0 or an error.
    bool holdsScenes(const QString &filename) const;
    bool savesScenes(const QString &filename) const;
    int importLayers(const QString &filename, QString *errorMessage = nullptr,
                     const MeshFilterParameterValues &options = {});
    int exportVisibleLayers(const QString &filename, QString *errorMessage = nullptr);
    // The load options of a file's format (MeshIOPlugin::loadParameters); empty when it has
    // none or no importer takes the file.
    std::vector<MeshFilterParameterDescriptor> loadParameters(const QString &filename) const;
    // Values the user chose to keep for the format of a file, which a load takes before the
    // declared defaults (the app stores them, Preferences::loadOptions). Unknown ids are
    // ignored when a load resolves them. importPluginId names whose they are.
    QString importPluginId(const QString &filename) const;
    void setRememberedLoadOptions(const QString &pluginId, const MeshFilterParameterValues &values);
    int saveMesh(int index, const QString &filename, const MeshIOSaveOptions &options);
    int saveMesh(int index, const QString &filename);
    int saveCurrentMesh(const QString &filename, const MeshIOSaveOptions &options);
    int saveCurrentMesh(const QString &filename);
    // Whether a layer, or one of its textures, is what a file holds. NotStored: no file holds
    // it; Changed: one did when it was last read or written, and the layer has changed since
    // (a selection counts, as PLY keeps it); Stored: the file holds what the document holds.
    // These are facts about the disk, kept outside the undo state: undoing past a save shows
    // the layer changed, and undoing back to what was saved shows it stored again.
    enum class StoredState { NotStored, Changed, Stored };
    StoredState meshStoredState(int index) const;
    StoredState meshTextureStoredState(int meshIndex, int textureIndex) const;
    StoredState rasterPlaneStoredState(int rasterIndex, int planeIndex) const;
    // Save one texture of a layer (an index into textureAssets), or one raster plane, as an
    // image file of whatever format the path's suffix names. Saving names the texture's file:
    // when it is not the one the layer's mesh file refers to, the layer differs from its file
    // until the mesh is saved too. Not undo steps: they change the disk, not the document.
    bool saveMeshTexture(int meshIndex, int textureIndex, const QString &path, QString *error = nullptr);
    bool saveRasterPlaneImage(int rasterIndex, int planeIndex, const QString &path, QString *error = nullptr);
    void beginUndoStep(const QString &label);
    void beginUndoStep(const QString &label,
                       const ScriptAction &scriptAction);
    void endUndoStep(bool commit = true, bool restoreOnCancel = false);
    void setViewStateFunctions(std::function<ViewState()> capture,
                                std::function<void(const ViewState &, bool restoreCamera)> restore);
    void restoreViewState(const ViewState &state, bool restoreCamera);
    void setRenderStateSnapshotFunction(
        std::function<bool(const QString &, const QSize &, QImage &, CameraShot &, QString &)> capture);
    bool renderSnapshotFromStateJson(
        const QString &renderStateJson,
        const QSize &pixelSize,
        QImage &outImage,
        CameraShot &outShot,
        QString *errorMessage = nullptr) const;
    bool canUndo() const;
    bool canRedo() const;
    QString undoText() const;
    QString redoText() const;
    bool isRestoringUndoRedo() const;
    // True while a project is loading its layers; see bulkLoadFinished().
    bool isBulkLoading() const { return m_bulkLoading; }
    // True while an undo step opened by an outer operation is still running. Nested
    // operations test this (with isRestoringUndoRedo()) to decide whether they own the
    // step, so that a caller bracketing several of them collapses into one undo entry.
    bool undoStepActive() const;
    int undoCursorPosition() const;
    std::vector<UndoTreeNodeInfo> undoTreeInfo() const;
    std::vector<ScriptAction> undoNodeScriptActions(int nodeId) const;
    // The single action that produced a node's state, if it had one. Distinct from
    // undoNodeScriptActions(), which also returns the informational filter calls recorded
    // around it — those did not produce the state and must not be replayed as if they had.
    std::optional<ScriptAction> undoNodeAction(int nodeId) const;
    void recordScriptAction(const ScriptAction &scriptAction);
    int undoCurrentNodeId() const;
    bool jumpToUndoNode(int nodeId, bool restoreCamera = true);
    bool updateUndoNodeCamera(int nodeId);
    bool makeUndoRoot(int nodeId);
    bool purgeUndoBranch(int nodeId);
    bool linearizeUndoHistory();
    bool undo();
    bool redo();
    void clearUndoHistory();
    void clearAllLayers();
    int undoLimit() const;
    void setUndoLimit(int limit);
    qint64 undoMemoryLimitBytes() const;
    void setUndoMemoryLimitBytes(qint64 bytes);
    UndoPruneResult pruneUndoToMemoryBudget(qint64 maximumBytes);
    void handleUndoMemoryPressure(bool critical);
    void setSuppressUndo(bool s);
    int addMesh(const VCGMesh &mesh, const QString &name = {}, int ioMask = 0);
    void removeMesh(int index);
    // Moves the layer at `from` so that it ends up at position `to` (both positions in the
    // current order), shifting the layers between. Its id, and everything else about it, stay;
    // only the position changes, which is the order of the layer list, of grid arrangements
    // and of a saved project. The current layer is still the same layer. One undo step.
    void moveMesh(int from, int to);
    // The same for the raster list; a raster's id (rasterId) stays with it.
    void moveRaster(int from, int to);
    int duplicateMesh(int sourceIndex, const QString &newName = {});
    int loadRasterImage(const QString &filename);
    // A MeshLab project (.mlp), or a COLMAP sparse model by its cameras.txt or cameras.bin:
    // its images become rasters, with their cameras and lenses, and its points a layer
    int loadMeshLabProject(const QString &filename);
    static bool isProjectFile(const QString &filename);

    struct MeshLabProjectSaveOptions {
        bool onlyVisibleMeshes = false;
        bool saveModifiedMeshes = true;
        bool copyFiles = false;  // copy external files into project dir when saving to a new location
    };
    bool saveMeshLabProject(const QString &filename,
                            const MeshLabProjectSaveOptions &options,
                            QString *error = nullptr);
    // Whether a project saved in folder would refer to a mesh or raster file outside it, which
    // it refuses unless told to copy them in (MeshLabProjectSaveOptions::copyFiles).
    bool referencesFilesOutside(const QString &folder, bool onlyVisibleMeshes = false) const;
    // The project last loaded or saved, as an absolute path; empty for a document that has
    // never been one, and again after clearAllLayers(). Filters write relative output names
    // next to it when their layer has no file of its own.
    QString projectFilePath() const { return m_projectFilePath; }
    // The document's folder: where new saves start, what layer paths are shown against, and
    // where a filter's file given as a bare name goes. The project's folder once there is a
    // project; before that, the folder of the first mesh loaded or saved; or what the user
    // sets. It never resolves a mesh's own textures, which stay relative to that mesh's file.
    // Empty for a new document, and again after clearAllLayers().
    QString directory() const { return m_directory; }
    void setDirectory(const QString &directory);
    // A path as the user should see it: relative to directory() when inside it or one level
    // up, absolute otherwise (another volume, far away, or no folder yet).
    QString displayPath(const QString &path) const;
    int addRaster(const RasterEntry &raster);
    int addRasterImage(
        const QImage &image,
        const QString &name = {},
        const QString &sourcePath = {},
        const CameraShot &shot = CameraShot());
    void removeRaster(int index);
    void setMeshVisible(int index, bool visible);

    // The unit the coordinates are measured in, as far as the user has said: most mesh formats
    // do not, so it starts Unknown and only a choice (or a project that holds one) sets it.
    // It labels the lengths the interface shows -- "abs" becomes "mm" in an abs/perc parameter --
    // and does not change the meshes. Part of the project and of the undo state; File > New
    // forgets it. Setting it is an undo step.
    LengthUnit unit() const { return m_unit; }
    void setUnit(LengthUnit unit);

    // The document origin: the point, in true coordinates and double precision, that every
    // layer's coordinates are relative to. Vertices are float, which at a UTM northing of
    // 5,000,000 m keeps only multiples of 0.5 m; survey coordinates stay precise as offsets
    // from an origin near them. Unset for everyday meshes. Only a load sets it: the first
    // georeferenced file (MeshIOPlugin::isGeoreferenced) that lies far from zero, in a document
    // with no other layer, or a project that holds one. Georeferenced formats subtract it on
    // load and add it back on save; the others hold coordinates relative to it. Part of the
    // project and of the undo state; File > New forgets it.
    const std::optional<vcg::Point3d> &origin() const { return m_origin; }
    // "(x, y, z)", in full precision, as the log and the status bar show an origin.
    static QString originText(const vcg::Point3d &origin);

    // Visibility sets: a name and the layers that show together, for jumping between the
    // arrangements of a project (before / after, one scan at a time...). They hold persistent
    // mesh ids, so they follow a layer through moves and renames, and a layer that is gone
    // is simply not in the set any more. They are part of the project (the .mlp) and of the
    // undo state: defining, redefining, renaming and deleting one are undo steps. Showing one
    // is not, any more than the layer panel's eye is.
    using VisibilitySet = ::VisibilitySet;
    const std::vector<VisibilitySet> &visibilitySets() const { return m_visibilitySets; }
    // The first set with this name, or -1.
    int indexOfVisibilitySet(const QString &name) const;
    // The layers of set `index` that still exist, as indices in document order.
    std::vector<int> visibilitySetMeshIndices(int index) const;
    // The ids of the layers that are visible now.
    std::vector<std::uint64_t> visibleMeshIds() const;
    int addVisibilitySet(const QString &name, std::vector<std::uint64_t> meshIds);
    // The name with " 2", " 3" ... appended if another set has it, as uniqueMeshName does for
    // layers: how a filter's set is named, so that each run leaves one of its own.
    QString uniqueVisibilitySetName(const QString &desired) const;
    // Makes the set the layers that are visible now.
    void updateVisibilitySet(int index);
    // Puts these layers into the set, or takes them out of it: the fine edits of a set. A call
    // that changes nothing takes no undo step.
    void addToVisibilitySet(int index, const std::vector<std::uint64_t> &meshIds);
    void removeFromVisibilitySet(int index, const std::vector<std::uint64_t> &meshIds);
    void renameVisibilitySet(int index, const QString &name);
    void removeVisibilitySet(int index);
    // Puts the set at position `to` (counting after it has left its old one): the order is the
    // panel's, and Alt+1 .. Alt+9 follow it.
    void moveVisibilitySet(int from, int to);
    // Shows the set's layers and hides the others -- or, with `addToVisible`, leaves the
    // visible ones as they are. Goes through setMeshVisible, so it acts on the current view.
    void showVisibilitySet(int index, bool addToVisible = false);
    // Whether the layers visible now are exactly the set's.
    bool visibilitySetIsShown(int index) const;
    void setMeshName(int index, const QString &name);
    // Name a layer the framework has just created. Unlike setMeshName this writes no
    // "Renamed" line and opens no undo step of its own: the placeholder it replaces
    // was never shown to anyone, so there is nothing to rename from.
    void setGeneratedMeshName(int index, const QString &name);
    // The given name if no other layer holds it, otherwise the same with " 2", " 3"
    // ... appended. addMesh() passes every name through this. `ignoreIndex` excludes
    // one layer from the check, so renaming a layer to what it already holds is not
    // mistaken for a clash with itself.
    QString uniqueMeshName(const QString &desired, int ignoreIndex = -1) const;
    void setRasterVisible(int index, bool visible);
    void setRasterName(int index, const QString &name);
    void setRasterShot(int index, const CameraShot &shot, const QString &contextMessage = {});
    // A new lens changes the images, not only the camera: the planes decoded from the photos
    // as shot are dropped, to be decoded again through it.
    void setRasterLens(int index, const CameraLens &lens, const QString &contextMessage = {});
    void setCurrentRasterIndex(int index);
    void setCurrentRasterPlaneIndex(int rasterIndex, int planeIndex);
    // Decode a plane of `raster` from its file, if it is not in memory, undistorted by the
    // raster's lens unless the file is undistorted already: the one place the photo as shot
    // becomes the image the raster's pinhole camera describes.
    static void ensureRasterPlaneImage(const RasterEntry &raster, RasterPlane &plane);
    void markRasterImageChanged(int index, const QString &contextMessage = {});
    QMatrix4x4 meshTransform(int index) const;
    void setMeshTransform(
        int index,
        const QMatrix4x4 &transform,
        const QString &contextMessage = {});
    // The colour of the layer as a whole (VCGMesh::C()). Like the transform it is a field of
    // the undo state, not of the mesh copy, and moves no revision: no GPU buffer holds it.
    void setMeshColor(int index, const vcg::Color4b &color);
    // Write the layer matrix into the vertex positions and normals and reset it to the
    // identity: what Freeze Matrix does, and what the framework does for a filter whose
    // transformResult is Bake positions. Nothing happens to a layer already at identity.
    void freezeMeshTransform(int index, const QString &contextMessage = {});
    // Move a mesh's vertices by `matrix`. Vertex normals follow its inverse transpose, and a
    // mesh with faces then has its normals recomputed from the moved geometry.
    static void transformMeshGeometry(VCGMesh &mesh, const QMatrix4x4 &matrix);
    void setCurrentMeshIndex(int index);
    void markMeshGeometryChanged(int index, const QString &contextMessage = {});
    // Recount an existing polygon mesh; fauxEdgesModified also reconciles its polygon flag.
    void refreshMeshPolygonFaceCount(int index, bool fauxEdgesModified = false);
    void markMeshMaterialChanged(int index, const QString &contextMessage = {});
    // A change to the selection, the per-element colors or the scalars alone: each moves
    // only its own revision, so the undo state after it shares the mesh copy and keeps
    // just that layer. A change to anything else (positions, topology, normals, UVs) is a
    // geometry change, whatever came with it.
    void markMeshSelectionChanged(int index, const QString &contextMessage = {});
    void markMeshColorChanged(int index, const QString &contextMessage = {});
    void markMeshScalarChanged(int index, const QString &contextMessage = {});
    // Wall-clock stamp taken when MeshLab2Core loaded, so a view can render an entry's
    // time as an elapsed offset from application start instead of a bare clock reading.
    static qint64 applicationStartMSecsSinceEpoch();

    // ---- Plugin-owned layer data -------------------------------------------------
    // A plugin attaches an intermediate result to a layer under a key it namespaces with
    // its own pluginId ("<pluginId>/<what>"); Core rejects anything else, because a
    // collision between two plugins would otherwise be silent. The value is immutable, so
    // undo captures and restores it by sharing the pointer and never copies the payload.
    //
    // Dropped automatically when the layer's geometry changes, unless the data says it
    // survives that. Not written to project files.
    void setLayerData(int meshIndex, const QString &ownerKey, LayerDataPtr data);
    LayerDataPtr layerData(int meshIndex, const QString &ownerKey) const;
    void clearLayerData(int meshIndex, const QString &ownerKey);

    void clearLog();
    void writeLog(
        const QString &message,
        LogSource source = LogSource::Application,
        LogLevel level = LogLevel::Info,
        bool replaceLast = false);

    // Progress is written as a single transient entry that is always the last line,
    // overwritten in place as the operation advances, and removed when it ends — a
    // running operation should leave no trace in the log once it is done. Cleared
    // automatically at both ends of a filter run and around a load; any ordinary
    // writeLog also drops it first, so the transient line never gets stranded
    // above a real message.
    void clearProgressLog();

    // Names this document among all that have existed in the process, which mesh ids do not:
    // each document numbers its own meshes from the start. For anything keyed on a mesh that
    // outlives a document.
    std::uint64_t instanceId() const { return m_instanceId; }
    int meshCount() const { return static_cast<int>(m_meshes.size()); }
    MeshEntry &mesh(int i) { return *m_meshes[i]; }
    const MeshEntry &mesh(int i) const { return *m_meshes[i]; }
    // Index of the layer carrying this persistent MeshEntry::meshId, or -1 if no layer
    // does. Ids are minted from 1 and never reused, so a stale handle resolves to -1
    // instead of silently naming whichever layer now sits at that position -- which is
    // what indices do, since every removal shifts the ones above it.
    int indexOfMeshId(std::uint64_t id) const;
    int rasterCount() const { return static_cast<int>(m_rasters.size()); }
    RasterEntry &raster(int i) { return *m_rasters[i]; }
    const RasterEntry &raster(int i) const { return *m_rasters[i]; }
    // A layer's textures are numbered once, by one rule (enforced on every import,
    // docs/design/data_model.md#texture-numbering): material slot i's base color is image i,
    // and the images past the slots are the materials' other maps (normal, occlusion...).
    // meshImageCount counts the images -- what a texture picker, the UV view or Save Texture
    // offers; meshMaterialSlotCount the slots -- what a face's texture index names, and so what
    // a filter that walks faces counts. A layer with no materials has one slot per image.
    static int meshImageCount(const MeshEntry &entry);
    static int meshMaterialSlotCount(const MeshEntry &entry);
    static bool hasMeshTextureAssociation(const MeshEntry &entry);
    static QString meshTextureDisplayName(const MeshEntry &entry, int textureIndex);
    static QString meshTextureSourcePath(const MeshEntry &entry, int textureIndex);
    static const MeshIOTextureAsset *meshTextureAsset(const MeshEntry &entry, int textureIndex);
    static QString rasterPlaneDisplayName(const RasterPlane &plane, int planeIndex = 0);
    static QString rasterPlaneSourcePath(const RasterPlane &plane);
    int currentMeshIndex() const { return m_currentMeshIndex; }
    int currentRasterIndex() const { return m_currentRasterIndex; }
    CurrentLayerKind currentLayerKind() const { return m_currentLayerKind; }
    const std::vector<LogEntry> &logMessages() const { return m_logMessages; }
    QString openDialogFilter() const;
    QString saveDialogFilter() const;
    int saveMaskCapability(const QString &filename) const;
    // Which vcg::tri::io::Mask bits a layer can be saved with: what it holds (its ioMask), plus
    // the geometry it has; the part a save cannot leave out; and the default the Save dialog
    // proposes, and saveMesh uses when no mask is given.
    static int availableSaveMask(const MeshEntry &entry);
    static int requiredSaveMask(const MeshEntry &entry, int capabilityMask);
    static int defaultSaveMask(const MeshEntry &entry, int capabilityMask);
    std::vector<ImportPluginInfo> importPluginInfos() const;
    std::vector<ExportPluginInfo> exportPluginInfos() const;
    std::vector<FilterInfo> filterInfos() const;
    // One filter's descriptor, without the applicability pass filterInfos() makes over every
    // filter. Empty when no loaded plugin declares the key.
    std::optional<MeshFilterDescriptor> filterDescriptor(const QString &filterKey) const;
    bool validateFilterInvocation(
        const QString &filterKey,
        const MeshFilterParameterValues &parameters,
        QString &errorMessage) const;
    MeshFilterRunResult runFilter(
        const QString &filterKey,
        const MeshFilterParameterValues &parameters = {});
    // Outcome of applying one filter to every visible layer in turn.
    struct MultiMeshFilterResult
    {
        struct SkippedLayer
        {
            int meshIndex = -1;
            QString layerName;
            QString reason;
        };
        bool success = false;          // at least one layer was applied
        bool documentModified = false;
        int appliedCount = 0;
        int targetCount = 0;           // visible layers the sweep set out to cover
        QVector<int> newMeshIndices;
        QVector<SkippedLayer> skipped;
        QString errorMessage;          // set only when the sweep could not start at all
    };
    // Applies filterKey to every currently visible mesh. The whole sweep is one undo
    // step: the user performed a single action, so a single undo takes it back, and a
    // layer the filter fails on cannot be stranded in a half-modified state that only
    // its own neighbours can be undone around.
    MultiMeshFilterResult runFilterOnVisibleMeshes(
        const QString &filterKey,
        const MeshFilterParameterValues &parameters = {});
    vcg::CallBackPos *progressCallback();
    void beginFilterProgress(const QString &label);
    void finishFilterProgress(bool success, const QString &message);
    void requestOperationCancel();
    bool isOperationCancelRequested() const;
    QStringList importSupportedExtensions() const;
    QStringList exportSupportedExtensions() const;
    QString preferredImportPluginForExtension(const QString &extension) const;
    void setPreferredImportPluginForExtension(const QString &extension, const QString &pluginId);
    // The shared mesh GPU cache. The document owns it so that a layer's buffers go with the
    // layer; the views fill and read it directly (see docs/design/rendering.md).
    MeshGpuResourceCache &gpuCache() { return *m_gpuCache; }

    std::vector<CpuMeshMemoryStats> cpuMeshMemoryStats() const;
    CpuImageMemoryStats cpuImageMemoryStats() const;
    UndoMemoryStats undoMemoryStats() const;

Q_SIGNALS: // not `signals`: io_usd includes this header with QT_NO_KEYWORDS
    // A project load has put all its layers in. While it runs, meshAdded and its companions
    // are still emitted per layer, but views that rebuild themselves from the whole
    // document (the layer tree, the filter menus) wait for this instead: a rebuild that
    // costs more with every layer, run once per layer, made loading 40 meshes quadratic.
    void bulkLoadFinished();
    void meshAdded(int index);
    void meshRemoved(int index);
    // A layer changed position (moveMesh): everything positional -- a view's per-layer
    // visibility -- has to move with it. Not emitted for the wholesale rebuild of an undo.
    void meshMoved(int from, int to);
    void rasterMoved(int from, int to);
    void meshVisibilityChanged(int index, bool visible);
    // A visibility set was added, removed, renamed or redefined.
    void visibilitySetsChanged();
    void unitChanged();
    void originChanged();
    void directoryChanged();
    void currentMeshChanged(int index);
    void meshDataChanged(int index);
    // Selection-bit-only change. Distinct from meshDataChanged so consumers that
    // don't care about selection (e.g. the filter menu/panel, whose applicability
    // never depends on selection) can ignore it — a selection change must stay
    // cheap even on huge meshes.
    void meshSelectionChanged(int index);
    void currentLayerChanged(CurrentLayerKind kind, int index);
    void rasterAdded(int index);
    void rasterRemoved(int index);
    void rasterVisibilityChanged(int index, bool visible);
    void currentRasterChanged(int index);
    void rasterDataChanged(int index);
    void loadProgressStarted(const QString &filePath);
    void loadProgressUpdated(int percent, const QString &message);
    void loadProgressFinished(bool success, const QString &message);
    void filterProgressStarted(const QString &label);
    void filterProgressUpdated(int percent, const QString &message);
    void filterProgressFinished(bool success, const QString &message);
    void logCleared();
    void logMessageAdded(
        const QString &message,
        Document::LogSource source,
        Document::LogLevel level,
        bool replaceLast);
    // The last entry was removed; see clearProgressLog(). The index is passed so a view
    // that filters entries out can tell whether it ever displayed the one being removed.
    void logLastEntryRemoved(int index);
    // A restore (undo, redo, jump-to-node, or a rolled-back step) has finished. Views that
    // suppress their per-mesh refreshes while isRestoringUndoRedo() is true — every signal
    // the restore emits is emitted with that flag still set — rebuild once from here.
    void undoRestoreCompleted();
    void undoRedoStateChanged(
        bool canUndo,
        bool canRedo,
        const QString &undoText,
        const QString &redoText);

public:
    // Undo state capture/restore — used by DocumentUndoManager.
    // Made public to avoid a friend declaration.
    UndoState captureUndoState() const;
    // keepUnchangedMeshes: a live layer whose revisions match the state is kept as it is.
    // Right for undo and redo, whose live state was committed; not for rolling back a
    // cancelled or failed step, which may have edited a mesh without moving its revisions.
    void restoreUndoState(const UndoState &state, bool keepUnchangedMeshes = true);

private:
    static std::uint64_t nextInstanceId();
    const std::uint64_t m_instanceId = nextInstanceId();

    enum class CallbackMode {
        None,
        Load,
        Filter,
        Save
    };
    // While it lives, the progress callbacks of importers, exporters and filters
    // (logCallback) report to this document in mode, with cancellation cleared; on its end the
    // previous document and mode are back and the passing progress line is gone.
    class CallbackScope
    {
    public:
        CallbackScope(Document &doc, CallbackMode mode);
        ~CallbackScope();
        CallbackScope(const CallbackScope &) = delete;
        CallbackScope &operator=(const CallbackScope &) = delete;
    private:
        Document &m_doc;
        Document *m_previousDocument;
        CallbackMode m_previousMode;
    };
    vcg::CallBackPos *logCallback();
    bool handleLogCallback(int pos, const char *message);
    void appendOrReplaceLog(const QString &message, LogSource source, LogLevel level, bool replaceLast);
    void writeProgressLog(const QString &message);
    static bool dispatchLogCallback(int pos, const char *message);
    // Resolves a load's options for filename (see loadMesh): every declared one, into
    // resolved, and those that differ from the declared defaults, into changed. False, with
    // error, on an unknown id or a value that does not fit.
    bool resolveLoadOptions(const MeshIOPlugin &plugin, const QString &filename,
        const MeshFilterParameterValues &given, MeshFilterParameterValues &resolved,
        MeshFilterParameterValues &changed, QString &error) const;
    // Every mesh entering the document from a file -- loaded, reloaded, imported from a scene --
    // goes through the same steps: storage compacted, bounding box, missing normals, its load
    // mask, texture names resolved against the file, texture assets, material set and the PBR
    // channel textures its slots name. What the textures were declared and resolved as is
    // returned for logImportedMesh, which writes the file, texture and material lines.
    struct ImportedTextureInfo {
        QStringList declared;
        QStringList resolved;
        QString selected;
    };
    ImportedTextureInfo prepareImportedMesh(MeshEntry &entry, const QString &filename, int loadMask,
        const MeshIOMaterialSet &loadedMaterialSet, const std::array<QString, 3> &currentScalarNames);
    void logImportedMesh(const MeshEntry &entry, int loadMask, const ImportedTextureInfo &textures);
    // What a save hands an exporter for a layer: the texture assets with the file that holds
    // each image (none when no file does, and the exporter writes it), and the mask -- the one
    // asked for, or the layer's default for the format, less the texture coordinates the mesh
    // has not allocated.
    std::vector<MeshIOTextureAsset> texturesToSave(const MeshEntry &entry) const;
    static int maskToSave(const MeshEntry &entry, int requestedMask, int capabilityMask);
    // The log lines a load leaves: the importer's messages, and the options used.
    void logLoadContext(const MeshIOLoadContext &context, const MeshIOPlugin &plugin, const QString &filename);
    // What a file that has just been loaded says its unit is (Unknown when it says none). It
    // becomes the document's unit only if nothing else has said so: the file's layer is the
    // only one (onlyLayers: the file's layers are the only ones) and the unit is not set. Otherwise it is reported when it differs from the
    // unit the user chose, and nothing is converted.
    void adoptFileUnit(LengthUnit fileUnit, const QString &filename, bool onlyLayers);
    // Why the layer a file has just given (mesh, relative to context.origin after load())
    // cannot join the document, or empty when it can. It cannot when float could not hold it
    // precisely (isFarFromZero): it lies far from the origin the document gave the load --
    // which is also how a file in true coordinates shows itself in a document that has an
    // origin -- or the file chose an origin of its own that the document cannot adopt
    // (adoptFileOrigin). Checked before anything is added, so a refused load changes nothing.
    QString originRefusal(const MeshIOLoadContext &context, const VCGMesh &mesh, const QString &filename,
        bool onlyLayer) const;
    // The origin a georeferenced file has just chosen (context.origin after load()), once
    // originRefusal allowed the layer: the document adopts it when the layer is its only one
    // (onlyLayer, no rasters, not inside a project, whose layers are relative to the origin
    // the project says), and warns that positions are now relative to it.
    void adoptFileOrigin(const MeshIOLoadContext &context, const QString &filename);
    void setOrigin(const std::optional<vcg::Point3d> &origin);
    // A load context carrying the document origin.
    MeshIOLoadContext loadContext() const;

    std::unique_ptr<MeshIOPluginManager> m_pluginManager;
    std::unique_ptr<MeshFilterPluginManager> m_filterPluginManager;
    std::unique_ptr<MeshGpuResourceCache> m_gpuCache;
    std::vector<std::unique_ptr<MeshEntry>> m_meshes;
    std::vector<VisibilitySet> m_visibilitySets;
    LengthUnit m_unit = LengthUnit::Unknown;
    std::optional<vcg::Point3d> m_origin;
    QString m_projectFilePath;
    QString m_directory;
    // Sets directory() to the folder of file when it is not set yet.
    void adoptDirectoryOf(const QString &file);
    std::vector<std::unique_ptr<RasterEntry>> m_rasters;
    std::uint64_t m_nextMeshId = 1;
    std::uint64_t m_nextRasterId = 1;
    // Globally monotonic counter for geometry revisions. Never reset or restored
    // during undo/redo, so every distinct geometry snapshot always gets a unique
    // (meshId, geometryRevision) key — preventing cross-branch cache collisions.
    // Material and selection revisions draw from it too, so a revision a layer was saved
    // at is never reached again by a different state after an undo. One counter for the whole
    // process: a cache that outlives a document (ViewpointOccluder's) would otherwise take a
    // new document's mesh, allocated where an old one was and at the same count, for it.
    static inline std::atomic<std::uint64_t> m_nextGeometryRevision = 1;
    // What the files hold, as of the last load or save (meshStoredState). Never restored by
    // undo. A layer's file and the revisions it was read or written at, by meshId; and, by
    // QImage::cacheKey, the file holding exactly that texture image -- the mesh file itself
    // for one packed inside it (glb, 3mf), which no other mesh file can refer to.
    struct StoredMesh {
        QString path;
        std::uint64_t geometryRevision = 0;
        std::uint64_t materialRevision = 0;
        std::uint64_t selectionRevision = 0;
        std::uint64_t colorRevision = 0;
        std::uint64_t scalarRevision = 0;
    };
    struct StoredImage {
        QString path;
        bool packed = false;
    };
    std::unordered_map<std::uint64_t, StoredMesh> m_storedMeshes;
    void markMeshAttributeChanged(int index, std::uint64_t MeshEntry::*revision,
                                  const QString &stepLabel, const QString &contextMessage,
                                  const QString &defaultMessage);
    std::unordered_map<qint64, StoredImage> m_storedImages;
    // Records that the layer's file is path. savedTexturePaths is what a save reported
    // (MeshIOTextureContext); null when the layer was just read from path, whose textures
    // that have an image and no file of their own were packed inside it.
    void recordMeshStored(MeshEntry &entry, const QString &path, const QStringList *savedTexturePaths);
    void setCurrentMeshIndexInternal(int index, bool makeCurrentLayer);
    void setCurrentRasterIndexInternal(int index, bool makeCurrentLayer);
    int m_currentMeshIndex = -1;
    int m_currentRasterIndex = -1;
    CurrentLayerKind m_currentLayerKind = CurrentLayerKind::None;
    std::vector<LogEntry> m_logMessages;
    // True while the transient progress line is present, with its index in
    // m_logMessages so it is never confused with a real entry.
    bool m_progressLogActive = false;
    std::size_t m_progressLogIndex = 0;
    int m_lastProgressPos = -1;
    QElapsedTimer m_loadCallbackTimer;
    int m_loadCallbackCount = 0;
    int m_loadProgressEmitCount = 0;
    int m_loadProcessEventsCount = 0;
    qint64 m_loadProcessEventsNs = 0;
    qint64 m_lastProgressEmitMs = -1;
    qint64 m_lastProcessEventsMs = -1;
    std::unique_ptr<DocumentUndoManager> m_undoManager;
    CallbackMode m_callbackMode = CallbackMode::None;
    std::atomic<bool> m_cancelRequested = false;
    std::function<ViewState()> m_captureViewState;
    std::function<void(const ViewState &, bool restoreCamera)> m_restoreViewState;
    std::function<bool(const QString &, const QSize &, QImage &, CameraShot &, QString &)> m_captureRenderStateSnapshot;
    bool m_bulkLoading = false;
    QHash<QString, MeshFilterParameterValues> m_rememberedLoadOptions;
};
