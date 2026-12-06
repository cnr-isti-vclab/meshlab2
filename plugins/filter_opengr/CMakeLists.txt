option(MESHLAB2_PLUGIN_FILTER_OPENGR "Build OpenGR (Super4PCS) alignment filter plugin" ON)

if (NOT MESHLAB2_PLUGIN_FILTER_OPENGR)
    message(STATUS "Skipping filter_opengr - plugin disabled")
    return()
endif()

# OpenGR's matching is header-only (external/opengr/src/gr); it needs Eigen, and OpenMP only if
# OpenGR_USE_OPENMP is defined, which it is not here: 200 samples match in a fraction of a second.
set(_opengr_include "${MESHLAB2_SOURCE_DIR}/external/opengr/src")
if (NOT EXISTS "${_opengr_include}/gr/algorithms/match4pcsBase.h")
    message(STATUS "Skipping filter_opengr - external/opengr not present. "
                   "Run: git submodule update --init external/opengr")
    return()
endif()

find_package(Eigen3 CONFIG QUIET)
if (NOT TARGET Eigen3::Eigen)
    message(STATUS "Skipping filter_opengr - Eigen3 not found")
    return()
endif()

add_library(MeshLab2PluginFilterOpenGR STATIC
    openGRfilterplugin.h
    openGRfilterplugin.cpp
)

target_include_directories(MeshLab2PluginFilterOpenGR
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE
        ${_opengr_include}
)

target_link_libraries(MeshLab2PluginFilterOpenGR
    PUBLIC
        MeshLab2Core
        Qt6::Core
    PRIVATE
        Eigen3::Eigen
)

qt_add_resources(MeshLab2PluginFilterOpenGR "filter_opengr_descriptors"
    PREFIX "/filters/meshlab2.filter.opengr"
    FILES filters.json
)
