option(MESHLAB2_PLUGIN_FILTER_REMATCHING "Build the ReMatching remeshing filter plugin" ON)

if (NOT MESHLAB2_PLUGIN_FILTER_REMATCHING)
    message(STATUS "Skipping filter_rematching - plugin disabled")
    return()
endif()

# upstream/ is the dependency-free C++17 core of the ReMatching Blender plugin (MIT), vendored
# unchanged; see UPSTREAM.md.
add_library(MeshLab2PluginFilterReMatching STATIC
    rematchingfilterplugin.h
    rematchingfilterplugin.cpp
    upstream/remesh.hpp
    upstream/remesh.cpp
)

target_include_directories(MeshLab2PluginFilterReMatching
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/upstream
)

target_link_libraries(MeshLab2PluginFilterReMatching
    PUBLIC
        MeshLab2Core
        Qt6::Core
)

qt_add_resources(MeshLab2PluginFilterReMatching "filter_rematching_descriptors"
    PREFIX "/filters/meshlab2.filter.rematching"
    FILES filters.json
)
