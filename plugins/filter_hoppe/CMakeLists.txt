option(MESHLAB2_PLUGIN_FILTER_HOPPE "Build the filters on Hoppe's Mesh Processing Library" ON)

if (NOT MESHLAB2_PLUGIN_FILTER_HOPPE)
    message(STATUS "Skipping filter_hoppe - plugin disabled")
    return()
endif()

find_package(Threads REQUIRED)

# The geometry part of libHh, without its image, audio and video code (which needs libpng, libjpeg and ffmpeg),
# and the programs MeshLab calls as functions. See UPSTREAM.md.
set(_hoppe_libhh
    A3dStream Args Boundary Buffer BufferedA3dStream FileIO Filter FrameIO GMesh Gamma GeomOp Geometry
    HashFloat Hh Hh_init Hh_main LinearProgram Lls MappedFile Mesh MeshOp MeshSearch Mk3d Mklib PMesh Ply
    PointsInput Polygon Principal Principal_em Random Spatial SrMesh Stat SubMesh Timer)
list(TRANSFORM _hoppe_libhh PREPEND upstream/libHh/)
list(TRANSFORM _hoppe_libhh APPEND .cpp)

add_library(MeshLab2PluginFilterHoppe STATIC
    hoppefilterplugin.h
    hoppefilterplugin.cpp
    hoppebridge.h
    hoppebridge.cpp
    hoppeentries.h
    ${_hoppe_libhh}
    upstream/progs/Recon/Recon.cpp
    upstream/progs/Meshfit/Meshfit.cpp
    upstream/progs/MeshReorder/MeshReorder.cpp
)

target_include_directories(MeshLab2PluginFilterHoppe
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/upstream
)

# libHh is C++23; this target alone asks for it, as filter_bpa asks for C++20.
target_compile_features(MeshLab2PluginFilterHoppe PRIVATE cxx_std_23)

# HH_THROW_ON_ASSERT: a failed libHh assertion throws std::runtime_error, which the filter reports, instead of
#   aborting MeshLab (a patch, see UPSTREAM.md).
# HH_NO_PROCESS_SETUP: libHh leaves MeshLab's process-wide state alone (a patch, see UPSTREAM.md);
#   HH_NO_EXCEPTION_HOOKS is libHh's own switch for the part of it that installs signal handlers.
# HH_NO_MAIN: the program files define their entry functions (hoppeentries.h) instead of main() (a patch).
target_compile_definitions(MeshLab2PluginFilterHoppe PRIVATE
    HH_THROW_ON_ASSERT HH_NO_PROCESS_SETUP HH_NO_EXCEPTION_HOOKS HH_NO_MAIN)

# Nothing here needs moc, and scanning the vendored tree for it costs build time.
set_target_properties(MeshLab2PluginFilterHoppe PROPERTIES AUTOMOC OFF)

target_link_libraries(MeshLab2PluginFilterHoppe
    PUBLIC
        MeshLab2Core
        Qt6::Core
    PRIVATE
        Threads::Threads
)

qt_add_resources(MeshLab2PluginFilterHoppe "filter_hoppe_descriptors"
    PREFIX "/filters/meshlab2.filter.hoppe"
    FILES filters.json
)
