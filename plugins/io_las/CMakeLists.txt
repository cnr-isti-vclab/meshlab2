option(MESHLAB2_PLUGIN_LAS "Build LAS/LAZ point cloud plugin" ON)

if (NOT MESHLAB2_PLUGIN_LAS)
    message(STATUS "Skipping io_las - plugin disabled")
    return()
endif()

# vcpkg's laszip installs no CMake package. The C API of laszip_api.h is implemented by the
# laszip library itself; laszip_api is only a loader for it as a DLL (laszip_load_dll), and
# linked first it shadows every call with a stub that fails.
find_path(LASZIP_INCLUDE_DIR laszip/laszip_api.h)
find_library(LASZIP_LIBRARY NAMES laszip laszip3)

if (NOT LASZIP_INCLUDE_DIR OR NOT LASZIP_LIBRARY)
    message(FATAL_ERROR
        "io_las requires LASzip from vcpkg. "
        "Install dependency in manifest mode and configure with vcpkg toolchain, "
        "or configure with -DMESHLAB2_PLUGIN_LAS=OFF.")
endif()

add_library(MeshLab2PluginIOLAS STATIC
    lasplugin.h
    lasplugin.cpp
)

target_include_directories(MeshLab2PluginIOLAS
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${MESHLAB2_SOURCE_DIR}/vcglib
        ${MESHLAB2_SOURCE_DIR}/vcglib/eigenlib
        ${LASZIP_INCLUDE_DIR}
        ${LASZIP_INCLUDE_DIR}/laszip   # laszip_api.h includes <laszip_common.h>
)

target_link_libraries(MeshLab2PluginIOLAS
    PUBLIC
        MeshLab2Core
        Qt6::Core
        ${LASZIP_LIBRARY}
)
