option(MESHLAB2_PLUGIN_FILTER_ZIPPERING "Build the Stanford mesh zippering filter" ON)

if(NOT MESHLAB2_PLUGIN_FILTER_ZIPPERING)
    return()
endif()

add_executable(MeshLab2ZipperHelper
    zipper_helper.c
    upstream/clip.c
    upstream/consensus.c
    upstream/draw.c
    upstream/edges.c
    upstream/fill.c
    upstream/intersect.c
    upstream/matrix.c
    upstream/mesh.c
    upstream/meshops.c
    upstream/near.c
    upstream/ply.c
    upstream/ply_wrapper.c
    upstream/polyfile.c
    upstream/raw.c
    upstream/remove.c
    upstream/triangulate.c
)
set_target_properties(MeshLab2ZipperHelper PROPERTIES
    OUTPUT_NAME meshlab-zipper
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)
if(MSVC)
    target_compile_options(MeshLab2ZipperHelper PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/zipper_compat.h")
    target_compile_definitions(MeshLab2ZipperHelper PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    # The original spatial hash uses signed integer arithmetic with wraparound.
    target_compile_options(MeshLab2ZipperHelper PRIVATE -fwrapv)
endif()
if(UNIX AND NOT APPLE)
    target_link_libraries(MeshLab2ZipperHelper PRIVATE m)
    # raw.c takes its "no value" sentinel from HUGE, the SVID name for the largest float,
    # which macOS and MSVC still define and glibc dropped. The value is macOS's (MAXFLOAT).
    target_compile_definitions(MeshLab2ZipperHelper PRIVATE HUGE=3.40282347e+38F)
endif()

add_library(MeshLab2PluginFilterZippering STATIC
    zipperingfilterplugin.h
    zipperingfilterplugin.cpp
    ${MESHLAB2_SOURCE_DIR}/vcglib/wrap/ply/plylib.cpp
)
add_dependencies(MeshLab2PluginFilterZippering MeshLab2ZipperHelper)
target_link_libraries(MeshLab2PluginFilterZippering PUBLIC MeshLab2Core Qt6::Core Qt6::Gui)
target_compile_definitions(MeshLab2PluginFilterZippering PRIVATE
    "MESHLAB2_ZIPPER_BUILD_HELPER=\"$<TARGET_FILE:MeshLab2ZipperHelper>\"")

qt_add_resources(MeshLab2PluginFilterZippering "filter_zippering_descriptors"
    PREFIX "/filters/meshlab2.filter.zippering"
    FILES filters.json
)

function(meshlab2_bundle_zippering target)
    if(APPLE)
        set(helper_dir "$<TARGET_BUNDLE_DIR:${target}>/Contents/Helpers/zippering")
        set(license_dir "$<TARGET_BUNDLE_DIR:${target}>/Contents/Resources/zippering")
    else()
        set(license_dir "$<TARGET_FILE_DIR:${target}>/zippering")
        set(helper_dir "${license_dir}/bin")
    endif()
    add_custom_target(MeshLab2ZipperBundle ALL
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${helper_dir}" "${license_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:MeshLab2ZipperHelper>" "${helper_dir}/"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${MESHLAB2_SOURCE_DIR}/plugins/filter_zippering/upstream/LICENSE" "${license_dir}/LICENSE.txt"
        VERBATIM
    )
    add_dependencies(MeshLab2ZipperBundle ${target} MeshLab2ZipperHelper)
endfunction()
