#pragma once

#ifdef slots
#  pragma push_macro("slots")
#  undef slots
#  define MESHLAB2_RESTORE_QT_SLOTS_MACRO
#endif

#include <nanobind/nanobind.h>

#ifdef MESHLAB2_RESTORE_QT_SLOTS_MACRO
#  pragma pop_macro("slots")
#  undef MESHLAB2_RESTORE_QT_SLOTS_MACRO
#endif

#include <QString>
#include <QVariant>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Document;
#if !defined(PYMESHLAB_STANDALONE)
class HeadlessRenderContext;
#endif
class PyMesh;

struct FilterInfoRecord
{
    std::string key;
    std::string id;
    std::string plugin_id;
    std::string plugin_name;
    std::string name;
    std::string python_name;   // snake_case Python identifier, e.g. "meshing_remove_duplicate_vertices"
    bool applicable = true;
    std::string applicability_error;
};

struct FilterRunRecord
{
    bool success = false;
    bool document_modified = false;
    std::string error_message;
    std::vector<std::string> info_messages;
    std::vector<int> new_mesh_indices;
    QVariantMap output_values;
};

// C++ core that wraps a Document and is exposed to Python as `MeshSet`.
//
// Two construction modes:
//  - MeshSetCore()          — standalone: creates and owns its own Document.
//                             Used by the pymeshlab2 standalone library.
//  - MeshSetCore(Document*) — embedded: borrows a live Document owned by
//                             MainWindow.  Does NOT delete the document on
//                             destruction.  Used by the in-app Python console.
class MeshSetCore
{
public:
    MeshSetCore();
    explicit MeshSetCore(Document *doc);
    ~MeshSetCore();

    // Layers are addressed two ways, and the two must not be confused.
    //  - index: 0-based position in the layer list. What every operation below takes,
    //    and what the GUI writes into exported scripts. Shifts when a layer is removed.
    //  - id: Document's persistent MeshEntry::meshId, minted from 1 and never reused.
    //    An opaque handle: fetch it, hand it to the render-state JSON, compare it.
    int meshCount() const;
    int currentMeshIndex() const;
    std::uint64_t currentMeshId() const;
    std::uint64_t meshId(int index) const;
    void setCurrentMesh(int index);
    bool meshIdExists(std::uint64_t id) const;
    nanobind::object currentMesh() const;
    nanobind::object mesh(int index) const;
    void setCurrentMeshVisibility(bool visible);
    void setMeshVisibility(int index, bool visible);
    bool isCurrentMeshVisible() const;
    bool isMeshVisible(int index) const;

    // options are the format's load options (Document::loadParameters), as keyword
    // arguments: ms.load_new_mesh("part.stl", mergeDuplicateVertices=False).
    void loadNewMesh(const std::string &path, const nanobind::dict &options = nanobind::dict());
    void saveCurrentMesh(const std::string &path);
    // Scenes: every mesh, point cloud and polyline of a scene file (USD) as a layer of its
    // own, with its matrix and label (options as for loadNewMesh); the visible layers into one
    // scene file.
    void importLayers(const std::string &path, const nanobind::dict &options = nanobind::dict());
    void exportVisibleLayers(const std::string &path);
    void saveCurrentMeshTexture(int textureIndex, const std::string &path);

    int rasterCount() const;
    int currentRasterIndex() const;
    void setCurrentRaster(int index);
    void loadRasterImage(const std::string &path);

    void clear();
    // The document origin as (x, y, z), or None: what every mesh's coordinates are relative to
    // (Document::origin). Add it to a mesh's positions to get true ones.
    std::optional<std::array<double, 3>> documentOrigin() const;
    void loadProject(const std::string &path);
    void saveProject(const std::string &path);

    std::vector<std::string> filterList() const;
    std::vector<FilterInfoRecord> listFilters() const;
    // The filters matching a query, best first, ranked as the filter panel ranks them.
    std::vector<FilterInfoRecord> searchFilters(const std::string &query) const;
    // One filter's full descriptor, keyed as in filters.json, with the parameters the
    // framework injects and every "@token" bound resolved against the current document.
    QVariantMap filterDescriptor(const std::string &filterNameOrKey) const;
    FilterRunRecord applyFilter(const std::string &filterNameOrKey,
                                const nanobind::dict &params) const;

#if !defined(PYMESHLAB_STANDALONE)
    nanobind::bytes renderSnapshot(const std::string &renderStateJson,
                                   int width,
                                   int height);
#endif

private:
    QString resolveFilterKey(const QString &filterNameOrKey) const;
    // Bounds-check an index / the current index, or throw the Python-visible error.
    int requireMeshIndex(int index) const;
    int requireCurrentMeshIndex() const;

    Document *m_document = nullptr;
    bool m_ownsDocument = false;
#if !defined(PYMESHLAB_STANDALONE)
    mutable std::unique_ptr<HeadlessRenderContext> m_renderContext;
#endif
};
