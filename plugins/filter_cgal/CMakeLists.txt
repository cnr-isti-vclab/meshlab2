option(MESHLAB2_PLUGIN_FILTER_CGAL "Build CGAL-based mesh filter plugin" ON)

if (NOT MESHLAB2_PLUGIN_FILTER_CGAL)
    message(STATUS "Skipping filter_cgal - plugin disabled")
    return()
endif()

find_package(CGAL QUIET)

if (NOT TARGET CGAL::CGAL)
    message(STATUS "Skipping filter_cgal - CGAL not found")
    return()
endif()

add_library(MeshLab2PluginFilterCGAL STATIC
    cgalfilterplugin.h
    cgalfilterplugin.cpp
)
meshlab2_heavy_target(MeshLab2PluginFilterCGAL)

target_include_directories(MeshLab2PluginFilterCGAL
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(MeshLab2PluginFilterCGAL
    PUBLIC
        MeshLab2Core
        Qt6::Core
        CGAL::CGAL
)

# The point set filters run CGAL's Parallel_if_available_tag, parallel only with TBB.
find_package(TBB QUIET)
include(CGAL_TBB_support OPTIONAL)
if (TARGET CGAL::TBB_support)
    target_link_libraries(MeshLab2PluginFilterCGAL PUBLIC CGAL::TBB_support)
    # TBB names a member `emit`, which Qt's keyword macro would rewrite (as io_usd's LightUSD
    # does with `slots`); the plugin uses no Qt keywords, and includes no header that does.
    target_compile_definitions(MeshLab2PluginFilterCGAL PRIVATE QT_NO_KEYWORDS)
else()
    message(STATUS "filter_cgal: TBB not found, the point set filters run sequentially")
endif()

qt_add_resources(MeshLab2PluginFilterCGAL "filter_cgal_descriptors"
    PREFIX "/filters/meshlab2.filter.cgal"
    FILES filters.json
)
