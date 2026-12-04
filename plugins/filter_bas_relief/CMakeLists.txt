option(MESHLAB2_PLUGIN_FILTER_BAS_RELIEF "Build bas-relief filters" ON)

if (NOT MESHLAB2_PLUGIN_FILTER_BAS_RELIEF)
    return()
endif()

add_library(MeshLab2PluginFilterBasRelief STATIC basrelieffilterplugin.cpp)
target_link_libraries(MeshLab2PluginFilterBasRelief PUBLIC MeshLab2Core)

qt_add_resources(MeshLab2PluginFilterBasRelief "filter_bas_relief_descriptors"
    PREFIX "/filters/meshlab2.filter.bas_relief"
    FILES filters.json
)
