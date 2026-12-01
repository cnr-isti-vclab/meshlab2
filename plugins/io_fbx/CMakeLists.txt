option(MESHLAB2_PLUGIN_FBX "Build FBX import plugin" ON)

if (NOT MESHLAB2_PLUGIN_FBX)
    message(STATUS "Skipping io_fbx - plugin disabled")
    return()
endif()

# ufbx is vendored verbatim (UPSTREAM.md): one C99 source and its header.
enable_language(C)

add_library(MeshLab2PluginIOFBX STATIC
    fbxplugin.h
    fbxplugin.cpp
    upstream/ufbx.c
    upstream/ufbx.h
)

target_include_directories(MeshLab2PluginIOFBX
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/upstream
)

target_link_libraries(MeshLab2PluginIOFBX
    PUBLIC
        MeshLab2Core
        Qt6::Core
        Qt6::Gui
)
