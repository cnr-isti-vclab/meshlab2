#include "meshset_core.h"
#include "pymesh.h"
#include "filtercategories.h"

#if !defined(PYMESHLAB_STANDALONE)
#include "mlgui.h"
#endif

#include <QVector3D>
#include <QMetaType>

#include <algorithm>

#include <nanobind/nanobind.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>
#include <nanobind/stl/array.h>
#include <nanobind/stl/optional.h>

namespace nb = nanobind;

namespace {

// A filter's output value as a Python object. Numbers, strings and points are plain values;
// lists and maps convert recursively, so a filter can report a table (the texel counters of
// each MIP level of each texture, say) and not only a flat set of numbers. Anything else is None.
nb::object variantToPython(const QVariant &v)
{
    switch (v.typeId()) {
    case QMetaType::Int:
    case QMetaType::LongLong:
        return nb::cast(v.toLongLong());
    case QMetaType::Double:
        return nb::cast(v.toDouble());
    case QMetaType::Float:
        return nb::cast(v.toFloat());
    case QMetaType::Bool:
        return nb::cast(v.toBool());
    case QMetaType::QString:
        return nb::str(v.toString().toStdString().c_str());
    case QMetaType::QStringList:
    case QMetaType::QVariantList: {
        nb::list list;
        for (const QVariant &item : v.toList())
            list.append(variantToPython(item));
        return std::move(list);
    }
    case QMetaType::QVariantMap: {
        nb::dict dict;
        const QVariantMap map = v.toMap();
        for (auto it = map.cbegin(); it != map.cend(); ++it)
            dict[nb::str(it.key().toStdString().c_str())] = variantToPython(it.value());
        return std::move(dict);
    }
    default:
        if (v.canConvert<QVector3D>()) {
            const QVector3D p = v.value<QVector3D>();
            return nb::make_tuple(p.x(), p.y(), p.z());
        }
        return nb::none();
    }
}

} // namespace

NB_MODULE(_meshlab, m)
{
    m.def("filter_categories", [] {
        nb::list out;
        for (const QString &root : FilterCategories::roots()) {
            nb::dict entry;
            entry["name"] = root.toStdString();
            entry["scope"] = FilterCategories::scope(root).toStdString();
            nb::list subs;
            for (const QString &sub : FilterCategories::subcategories(root))
                subs.append(sub.toStdString());
            entry["subcategories"] = subs;
            out.append(entry);
        }
        return out;
    }, "The filter categories: each root with a one-line scope and its subcategories,\n"
       "in ontology order. A filter's category is a root or 'Root/Subcategory'.");

    m.doc() = "MeshLab Python bindings — MeshSet wraps the MeshLab Document.";

    nb::class_<FilterInfoRecord>(m, "FilterInfo")
        .def_ro("key",                  &FilterInfoRecord::key)
        .def_ro("id",                   &FilterInfoRecord::id)
        .def_ro("plugin_id",            &FilterInfoRecord::plugin_id)
        .def_ro("plugin_name",          &FilterInfoRecord::plugin_name)
        .def_ro("name",                 &FilterInfoRecord::name)
        .def_ro("python_name",          &FilterInfoRecord::python_name)
        .def_ro("applicable",           &FilterInfoRecord::applicable)
        .def_ro("applicability_error",  &FilterInfoRecord::applicability_error)
        .def("__repr__", [](const FilterInfoRecord &f) {
            return "FilterInfo(python_name='" + f.python_name
                 + "', key='" + f.key
                 + "', name='" + f.name + "')";
        });

    nb::class_<FilterRunRecord>(m, "FilterRunResult")
        .def_ro("success",           &FilterRunRecord::success)
        .def_ro("document_modified", &FilterRunRecord::document_modified)
        .def_ro("error_message",     &FilterRunRecord::error_message)
        .def_ro("info_messages",     &FilterRunRecord::info_messages)
        .def_ro("new_mesh_indices",  &FilterRunRecord::new_mesh_indices)
        .def_prop_ro("output_values", [](const FilterRunRecord &r) {
            return variantToPython(r.output_values);
        });

    registerPyMesh(m);

    nb::class_<MeshSetCore>(m, "MeshSet")
        .def(nb::init<>())
        .def("__len__",            &MeshSetCore::meshCount)
        .def("mesh_number",        &MeshSetCore::meshCount)
        // Meshes are addressed by *index* (0-based position in the layer list, what
        // every operation here takes) or by *id* (a persistent opaque handle, minted
        // from 1 and never reused, which the render-state JSON keys mesh_render_modes
        // by). They are not interchangeable: the first mesh loaded has index 0 and id 1.
        // A Mesh reads its layer from the MeshSet's document, so it keeps the MeshSet
        // alive: MeshSet().current_mesh() used to outlive its document and crash on use.
        .def("current_mesh",       &MeshSetCore::currentMesh, nb::keep_alive<0, 1>(),
             "The current Mesh object. Raises if the MeshSet has no current mesh.")
        .def("mesh",               &MeshSetCore::mesh,            nb::arg("index"),
             nb::keep_alive<0, 1>(),
             "Mesh at this 0-based position in the layer list.")
        .def("current_mesh_index", &MeshSetCore::currentMeshIndex,
             "0-based position of the current mesh in the layer list, or -1 if there "
             "is none.")
        .def("current_mesh_id",    &MeshSetCore::currentMeshId,
             "Persistent id of the current mesh -- NOT its index. Raises if the MeshSet "
             "has no current mesh. Render-state JSON wants this value as a string: "
             "{'mesh_id': str(ms.current_mesh_id()), 'settings': {...}}.")
        .def("mesh_id",            &MeshSetCore::meshId,          nb::arg("index"),
             "Persistent id of the mesh at this 0-based position, for building "
             "render-state JSON covering meshes other than the current one.")
        .def("set_current_mesh",   &MeshSetCore::setCurrentMesh,   nb::arg("index"),
             "Make the mesh at this 0-based position current.")
        .def("mesh_id_exists",     &MeshSetCore::meshIdExists,     nb::arg("id"),
             "Whether a mesh with this persistent id is still in the document. Takes an "
             "id, not an index: ids are never reused, so a stale one is simply False.")
        .def("set_current_mesh_visibility",
             &MeshSetCore::setCurrentMeshVisibility, nb::arg("visibility"))
        .def("set_mesh_visibility",
             &MeshSetCore::setMeshVisibility, nb::arg("index"), nb::arg("visibility"),
             "Show or hide the mesh at this 0-based position. Takes an index, matching "
             "the positional 'mesh_visibility' array in render-state JSON.")
        .def("is_current_mesh_visible", &MeshSetCore::isCurrentMeshVisible)
        .def("is_mesh_visible",         &MeshSetCore::isMeshVisible, nb::arg("index"),
             "Whether the mesh at this 0-based position is visible.")
        .def("load_new_mesh",
             [](MeshSetCore &ms, const std::string &path, const nb::kwargs &options) { ms.loadNewMesh(path, options); },
             nb::arg("path"), nb::arg("options"),
             "Loads a mesh file as a new layer. Keyword arguments are the format's load options,\n"
             "by id (STL: mergeDuplicateVertices=True); an unknown one or a bad value raises.")
        .def("save_current_mesh",  &MeshSetCore::saveCurrentMesh,   nb::arg("path"))
        .def("import_layers",
             [](MeshSetCore &ms, const std::string &path, const nb::kwargs &options) { ms.importLayers(path, options); },
             nb::arg("path"), nb::arg("options"),
             "Reads every mesh, point cloud and polyline of a scene file (USD, glTF, FBX, PTX, 3MF)\n"
             "as a layer of its own, placed by its matrix and named by its label. Keyword arguments\n"
             "are the format's load options, as for load_new_mesh.")
        .def("export_visible_layers", &MeshSetCore::exportVisibleLayers, nb::arg("path"),
             "Writes the visible layers into one scene file (USD, 3MF), each with its matrix and label.")
        .def("save_current_mesh_texture", &MeshSetCore::saveCurrentMeshTexture,
             nb::arg("texture_index"), nb::arg("path"))
        .def("raster_number",      &MeshSetCore::rasterCount)
        .def("current_raster",     &MeshSetCore::currentRasterIndex)
        .def("set_current_raster", &MeshSetCore::setCurrentRaster,  nb::arg("index"))
        .def("load_new_raster",    &MeshSetCore::loadRasterImage,   nb::arg("file_name"))
        .def("clear",              &MeshSetCore::clear)
        .def("document_origin",    &MeshSetCore::documentOrigin,
             "The point, in true coordinates, that every mesh's coordinates are relative to, as\n"
             "(x, y, z); None when there is none. A georeferenced file (E57) far from zero sets it\n"
             "on load, so float positions keep their precision: add it to get true positions.")
        .def("load_project",       &MeshSetCore::loadProject,       nb::arg("file_name"))
        .def("save_project",       &MeshSetCore::saveProject,       nb::arg("file_name"))
        .def("filter_list",        &MeshSetCore::filterList)
        .def("list_filters",       &MeshSetCore::listFilters)
        .def("search_filters",     &MeshSetCore::searchFilters, nb::arg("query"),
             "The filters matching a query, best first, as the filter panel finds and ranks\n"
             "them: every word must match, and search aliases apply (decimate finds Simplify).")
        .def("filter_descriptor",
             [](const MeshSetCore &ms, const std::string &filter) {
                 return variantToPython(ms.filterDescriptor(filter));
             },
             nb::arg("filter"),
             "The filter's full descriptor as a dict, keyed as in filters.json: "
             "descriptions, categories, tags, input requirements, references and every "
             "parameter with its type, help, default and range. Defaults and ranges are "
             "resolved against the current mesh, so a size given as a fraction of the "
             "bounding box arrives in model units.")
        .def("apply_filter",       &MeshSetCore::applyFilter,
             nb::arg("filter"), nb::arg("params") = nb::dict())
        // ms.<python_name>(**params) is apply_filter(python_name, params), the form the
        // application's script export writes. Python consults __getattr__ only once
        // normal lookup fails, so a bound method always wins over a filter of its name.
        .def("__getattr__",
             [](nb::handle self, const std::string &name) -> nb::object {
                 const auto names = nb::cast<const MeshSetCore &>(self).filterList();
                 if (std::find(names.begin(), names.end(), name) == names.end())
                     throw nb::attribute_error(
                         ("'MeshSet' object has no attribute '" + name + "'").c_str());
                 return nb::cpp_function([self = nb::borrow(self), name](nb::kwargs params) {
                     return nb::cast<const MeshSetCore &>(self).applyFilter(name, params);
                 });
             },
             nb::arg("name"))
        .def("__dir__",
             [](nb::handle self) {
                 nb::list out = nb::borrow<nb::list>(
                     nb::module_::import_("builtins").attr("object").attr("__dir__")(self));
                 for (const std::string &name : nb::cast<const MeshSetCore &>(self).filterList())
                     out.append(nb::str(name.c_str()));
                 return out;
             })
#if !defined(PYMESHLAB_STANDALONE)
        .def("render_snapshot",    &MeshSetCore::renderSnapshot,
             nb::arg("render_state_json"), nb::arg("width"), nb::arg("height"))
#endif
        ;

#if !defined(PYMESHLAB_STANDALONE)
    nb::class_<MlGui>(m, "MlGui")
        .def("camera_state_json",       &MlGui::cameraStateJson)
        .def("render_state_json",       &MlGui::renderStateJson)
        .def("apply_camera_state_json", [](MlGui &g, const std::string &json) -> bool {
            std::string err;
            return g.applyCameraStateJson(json, &err);
        }, nb::arg("json"))
        .def("apply_render_state_json", [](MlGui &g, const std::string &json) -> bool {
            std::string err;
            return g.applyRenderStateJson(json, &err);
        }, nb::arg("json"))
        .def("render_snapshot",         &MlGui::renderSnapshot,
             nb::arg("render_state_json"), nb::arg("width"), nb::arg("height"))
        .def("save_snapshot",           &MlGui::saveSnapshot,
             nb::arg("path"), nb::arg("width"), nb::arg("height"),
             nb::arg("render_state_json") = nb::str(""));
#endif
}
