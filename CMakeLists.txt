cmake_minimum_required(VERSION 3.25)

# Must precede project(): otherwise the minimum macOS version of the shipped
# binaries silently becomes whatever the build machine happens to run. Apple
# Silicon only, so the floor is 15.0 rather than the 13.0 Qt would allow.
# Tested for emptiness, not DEFINED: existing build trees already carry an empty
# cache entry, which a plain CACHE set() would refuse to overwrite. An explicit
# -DCMAKE_OSX_DEPLOYMENT_TARGET still wins.
if (APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 15.0)
endif()

project(MeshLab2 LANGUAGES C CXX)

# Core, Plugins and every plugin library depend on each other: Document's constructor
# calls the registries in MeshLab2Plugins, which pull in plugin objects, which use more
# of Core. The Mach-O and MSVC linkers resolve that whatever the order, but GNU ld reads
# each static archive once, in command-line order, and leaves symbols undefined. A link
# group makes it rescan the archives until nothing new resolves. Only the library list is
# wrapped, so the rest of CMake's link rule stays whatever this CMake version defines.
if(UNIX AND NOT APPLE)
    string(REPLACE "<LINK_LIBRARIES>"
        "-Wl,--start-group <LINK_LIBRARIES> -Wl,--end-group"
        CMAKE_CXX_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
endif()

# geogram is the first vcpkg dependency that is a shared library (its port
# forces dynamic linkage on Darwin), and its install name is @rpath-relative.
# CMake does not add the vcpkg lib directory to the build rpath by itself
# here, so every executable -- the app and all fourteen test binaries --
# would link fine and then die at launch with a dyld "Library not loaded"
# error. Must precede the first target: CMAKE_BUILD_RPATH is read when a
# target is created, not when it is linked.
if (VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
    list(APPEND CMAKE_BUILD_RPATH "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib")

    # geogram's spectral methods -- spectral LSCM, the spectral chart parametrizer,
    # the manifold-harmonic segmenters -- reach their eigensolver through OpenNL's
    # ARPACK extension, which dlopen()s "libarpack" by leaf name. No vcpkg port
    # installs that name, but nothing has to: OpenNL passes NL_LINK_USE_FALLBACK and
    # retries with "libgeogram_num_3rdparty", the second library the geogram port
    # installs, which carries geogram's vendored ARPACK and exports exactly the four
    # symbols it looks up. That file sits in the vcpkg lib directory already added to
    # the rpath above, so the spectral paths work with no further help here.
    #
    # It does mean the bundle must ship BOTH geogram dylibs even though nothing links
    # the second one -- see scripts/package-macos-dmg.sh.
endif()

# MeshLab2's own root, used by every path below and inherited by plugins/ and
# src/. Deliberately not CMAKE_SOURCE_DIR: a project that pulls this tree in with
# add_subdirectory() would make that variable the *outer* project's root, and
# every path built from it would silently point at a directory we do not own.
set(MESHLAB2_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})

# Product identity, single source of truth for the macOS bundle (see
# resources/Info.plist.in) and anywhere else the app names itself.
# Version follows the MeshLab date scheme (YYYY.MM); CI may override it.
set(MESHLAB2_VERSION "2026.12" CACHE STRING "Product version, YYYY.MM")
set(MESHLAB2_BUNDLE_NAME "MeshLab")
# Deliberately distinct from classic MeshLab's com.vcg.meshlab so both can be
# installed side by side. Changing this invalidates code-signing identity and
# the user's TCC privacy grants, so treat it as stable.
set(MESHLAB2_BUNDLE_IDENTIFIER "net.meshlab.MeshLab")
set(MESHLAB2_BUNDLE_COPYRIGHT "© 2026 Visual Computing Lab, CNR-ISTI. GPL-3.0.")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(QT_NO_PRIVATE_MODULE_WARNING ON)

# MSVC caps an object file at 65279 sections, which heavy template instantiation
# reaches easily: a filter plugin that grows one more vcglib algorithm tips over
# with "fatal error C1128" and nothing else changes. Three plugins have hit it so
# far (screened_poisson, trueform, meshing), each discovered by a Windows CI build
# failing after two hours, so set it once for everything rather than chasing the
# next one. The flag only raises the section limit -- no runtime cost.
if (MSVC)
    add_compile_options(/bigobj)
endif()

# GCC needs about twice the memory clang does for the same template-heavy file. Four filter
# plugins stand out (peak memory of one compile, GCC 16, measured 2026-12-07): trueform 11.4 GB,
# cgal 7.4, meshing 3.0, igl 2.8 for its largest file; everything else is under 2 GB. The Linux
# CI runner has 16 GB for four parallel jobs, and trueform alone compiles for seven minutes, so
# three more files starting beside it -- igl's, once the build reached them -- ran it out of
# memory, which the runner reports only as exit 137 and a lost log. Call this on such a target:
# the heavy ones share a pool of one compile (Ninja), so they never run together, and GCC
# collects its garbage sooner, which cuts the peak by about a third (trueform 7.8 GB, cgal 6.2)
# for a few percent of compile time and changes nothing in the code it generates. Other
# compilers and generators are left as they were.
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS meshlab2_heavy=1)
endif()
function(meshlab2_heavy_target target)
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set_property(TARGET ${target} PROPERTY JOB_POOL_COMPILE meshlab2_heavy)
        # SHELL: keeps each --param with its value; CMake would drop the second --param
        # as a repeat of the first.
        target_compile_options(${target} PRIVATE
            "SHELL:--param ggc-min-expand=20" "SHELL:--param ggc-min-heapsize=32768")
    endif()
endfunction()

option(MESHLAB2_REQUIRE_VCPKG_DEPS "Require vcpkg toolchain for non-Qt external dependencies" ON)
option(MESHLAB2_MATH_HELP "Render LaTeX formulas in filter help" ON)
if (MESHLAB2_REQUIRE_VCPKG_DEPS)
    if (NOT DEFINED VCPKG_TARGET_TRIPLET)
        message(FATAL_ERROR
            "MESHLAB2_REQUIRE_VCPKG_DEPS=ON but vcpkg toolchain is not active. "
            "Set VCPKG_ROOT to your vcpkg clone and configure with "
            "-DCMAKE_TOOLCHAIN_FILE=$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake, "
            "or use the 'vcpkg-manifest' preset.")
    endif()
    message(STATUS "MeshLab external dependency mode: vcpkg (triplet: ${VCPKG_TARGET_TRIPLET})")
endif()

# The standalone `_meshlab` extension module of the pymeshlab2 wheel; pyproject.toml
# turns it on. Every static library here ends up inside that shared module, so all
# of it must be position-independent -- set before the first target is created,
# since the property is read at target creation.
option(MESHLAB2_PYTHON_WHEEL "Build the _meshlab extension module for the pymeshlab2 wheel" OFF)
if(MESHLAB2_PYTHON_WHEEL)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# Where CI keeps the QuadWild and TextureConsolidation helper programs between runs,
# keyed on their submodule commits (.github/actions/helper-cache). A plugin whose
# helpers are found there uses them as they are; otherwise it builds them and copies
# them in. Nothing checks that they match the submodule, so leave it empty locally.
# CI sets it through the environment, which also reaches the wheel builds.
file(TO_CMAKE_PATH "$ENV{MESHLAB2_HELPERS_CACHE_DIR}" _helpers_cache_from_env)
set(MESHLAB2_HELPERS_CACHE_DIR "${_helpers_cache_from_env}" CACHE PATH
    "Directory of prebuilt QuadWild/TextureConsolidation helper programs (CI only)")

# CGAL's exact number type, forced to the fast GMP/GMPXX backend, project-wide.
#
# libigl's vcpkg port disables it for its OWN cgal feature: vcpkg_installed's
# share/libigl/libigl-config.cmake does
#   set(CGAL_CMAKE_EXACT_NT_BACKEND "BOOST_BACKEND" CACHE STRING ...)
#   set(CGAL_DISABLE_GMP ON CACHE BOOL "Disable GMP")
# before its own find_dependency(CGAL). Sensible for libigl's default consumer, who
# may not want a GPL/LGPL dependency merely to try its CGAL-based filters -- but
# these are plain, non-FORCE cache writes, and CMake's cache is one namespace for the
# whole configure: whichever plugin's find_package(CGAL) or find_package(libigl) runs
# first wins the value for every OTHER consumer too, including filter_cgal's own,
# unrelated CGAL usage. That is what happened here: CGAL_DISABLE_GMP silently landed
# on ON project-wide, and filter_cgal's exact kernels fell back to CGAL's slower
# non-GMP number types (Boost.Multiprecision's cpp_int, several times slower than
# GMP for the exact predicates CGAL's Boolean/intersection algorithms lean on) even
# though vcpkg's own cgal port requires GMP and MPFR unconditionally, so both are
# always present.
#
# There is no licensing reason to avoid GMP here: this project is already
# GPL-2.0-or-later, and vcpkg's cgal port itself is already "GPL-3.0-or-later AND
# LGPL-3.0-or-later AND BSL-1.0", so linking GMP/MPFR (both LGPL) adds no new
# obligation. FORCE makes this win regardless of add_subdirectory order or of what a
# future vcpkg baseline bump changes about libigl's own recipe; it must be set here,
# before add_subdirectory(plugins), since CGAL's find_package() machinery only acts
# on the first find_package(CGAL) call of the whole configure -- setting it inside
# filter_cgal's own CMakeLists.txt would be too late if filter_igl, or anything
# else, resolved CGAL first.
set(CGAL_DISABLE_GMP OFF CACHE BOOL "Use GMP/MPFR for CGAL's exact number types" FORCE)
set(CGAL_CMAKE_EXACT_NT_BACKEND "Default" CACHE STRING
    "CGAL exact number type backend (Default picks GMP/GMPXX once available)" FORCE)

# Qt6::Gui hands OpenGL::GL to everything that links it, and FindOpenGL resolves that to
# libglvnd's split libOpenGL.so.0 and libGLX.so.0 when it can. MeshLab calls no GL
# function itself, but the GNU linker keeps both as dependencies anyway, so the AppImage
# built on AlmaLinux 9 would not start without libOpenGL.so.0 (Ubuntu's libopengl0),
# which Qt's own libraries never use: they need libGL.so.1 and libEGL.so.1.
# LEGACY links libGL.so.1 too, so MeshLab asks for nothing beyond what Qt already does.
# Read by FindOpenGL, so it must precede the find_package(Qt6) that calls it.
if(UNIX AND NOT APPLE)
    set(OpenGL_GL_PREFERENCE LEGACY)
endif()

find_package(Qt6 6.11 REQUIRED COMPONENTS Widgets GuiPrivate ShaderTools Test Network)

if(MESHLAB2_MATH_HELP)
    find_package(Qt6 6.11 REQUIRED COMPONENTS Xml)
    if(NOT EXISTS "${MESHLAB2_SOURCE_DIR}/external/jkqtplotter/CMakeLists.txt")
        message(FATAL_ERROR
            "MESHLAB2_MATH_HELP=ON but external/jkqtplotter is missing. "
            "Run: git submodule update --init external/jkqtplotter")
    endif()
    set(JKQtPlotter_BUILD_INCLUDE_XITS_FONTS OFF)
    set(JKQtPlotter_BUILD_INCLUDE_FIRAMATH_FONTS ON)
    set(JKQtPlotter_BUILD_LIB_JKQTMATH OFF)
    set(JKQtPlotter_BUILD_LIB_JKQTMATHTEXT ON)
    set(JKQtPlotter_BUILD_LIB_JKQTFASTPLOTTER OFF)
    set(JKQtPlotter_BUILD_LIB_JKQTPLOTTER OFF)
    set(JKQtPlotter_BUILD_FORCE_NO_PRINTER_SUPPORT ON)
    set(JKQtPlotter_BUILD_WITH_PRECOMPILED_HEADERS OFF)
    if(DEFINED BUILD_SHARED_LIBS)
        set(_meshlab2_build_shared_libs "${BUILD_SHARED_LIBS}")
    endif()
    set(BUILD_SHARED_LIBS OFF)
    add_subdirectory(external/jkqtplotter EXCLUDE_FROM_ALL)
    if(DEFINED _meshlab2_build_shared_libs)
        set(BUILD_SHARED_LIBS "${_meshlab2_build_shared_libs}")
        unset(_meshlab2_build_shared_libs)
    else()
        unset(BUILD_SHARED_LIBS)
    endif()
endif()

# ---------------------------------------------------------------------------
# Optional Intel Embree ray casting (shared by core + filter_embree)
# ---------------------------------------------------------------------------
include(${MESHLAB2_SOURCE_DIR}/cmake/MeshLab2Embree.cmake)

# ---------------------------------------------------------------------------
# Optional embedded Python console
# ---------------------------------------------------------------------------
option(MESHLAB2_PYTHON_CONSOLE "Build embedded Python interpreter and console dock" ON)
# nanobind's cmake config requires the CMake `Python` package (not `Python3`)
# because it checks for the Python::Module imported target.
if(MESHLAB2_PYTHON_CONSOLE)
    find_package(Python REQUIRED COMPONENTS Interpreter Development.Embed Development.Module)
    message(STATUS "MeshLab: Python console enabled (Python ${Python_VERSION})")
elseif(MESHLAB2_PYTHON_WHEEL)
    # An extension module does not link libpython, and wheel build images may not ship one.
    find_package(Python REQUIRED COMPONENTS Interpreter Development.Module)
endif()
if(MESHLAB2_PYTHON_CONSOLE OR MESHLAB2_PYTHON_WHEEL)
    # The application gets nanobind from vcpkg (the manifest's python-console
    # feature); the wheel from pip, through pyproject.toml's build requirements.
    find_package(nanobind CONFIG REQUIRED)
endif()

add_library(MeshLab2Core STATIC
    src/core/assetfolders.h src/core/assetfolders.cpp
    src/core/camerashot.h src/core/camerashot.cpp
    src/core/document.h src/core/document.cpp
    src/core/document_internal.h src/core/document_internal.cpp
    src/core/documentundomanager.h src/core/documentundomanager.cpp
    src/core/document_filters.cpp
    src/core/document_io.cpp
    src/core/document_layers.cpp
    src/core/document_logging.cpp
    src/core/document_memory.cpp
    src/core/document_project.cpp
    src/core/document_colmap.cpp
    src/core/document_textures.cpp
    src/core/document_undo.cpp
    src/core/document_undo_state.cpp
    src/core/headlessrendercontext.h src/core/headlessrendercontext.cpp
    src/core/helperprocess.h src/core/helperprocess.cpp
    src/core/memorypressuremonitor.h src/core/memorypressuremonitor.cpp
    src/core/meshscalars.h src/core/meshscalars.cpp
    src/core/filterparam.h src/core/filterparam.cpp
    src/core/filedialogdirectory.h src/core/filedialogdirectory.cpp
    src/core/textureassociationutils.h src/core/textureassociationutils.cpp
    src/core/textureresampling.h src/core/textureresampling.cpp
    src/core/stbimageimpl.cpp
    src/core/uvlayer.h src/core/uvlayer.cpp
    src/core/uvpacker.h src/core/uvpacker.cpp
    src/core/viewpointoccluder.h src/core/viewpointoccluder.cpp
    src/core/layerdata.h
    src/core/lengthunit.h
    src/core/vcgmesh.h
    src/plugins/filtercategories.h src/plugins/filtercategories.cpp
    src/core/preferences.h src/core/preferences.cpp
    src/core/processmemoryinfo.h src/core/processmemoryinfo.cpp
    src/plugins/filterdescriptorloader.h src/plugins/filterdescriptorloader.cpp
    src/plugins/alignmentlayers.h src/plugins/alignmentlayers.cpp
    src/plugins/selectionscope.h src/plugins/selectionscope.cpp
    src/plugins/meshfilterplugin.h src/plugins/meshfilterplugin.cpp
    src/plugins/meshfilterpluginmanager.h src/plugins/meshfilterpluginmanager.cpp
    src/plugins/meshioplugin.h src/plugins/meshioplugin.cpp
    src/plugins/meshiopluginmanager.h src/plugins/meshiopluginmanager.cpp
    src/render/colormap.h src/render/colormap.cpp
    src/render/environmentmap.h src/render/environmentmap.cpp
    src/render/linerenderer.h src/render/linerenderer.cpp
    src/render/meshgpuresourcecache.h src/render/meshgpuresourcecache.cpp
    src/render/renderingsettings.h
    src/render/rendersettingsjson.h src/render/rendersettingsjson.cpp
    src/render/viewstate.h
    src/render/viewgridlayout.h src/render/viewgridlayout.cpp
    src/render/viewfrustumgizmo.h src/render/viewfrustumgizmo.cpp
    src/render/viewgrid.h src/render/viewgrid.cpp
    src/render/clipplane.h src/render/clipplane.cpp
    src/render/viewsplitterlayout.h src/render/viewsplitterlayout.cpp
    src/render/viewaxisgizmo.h src/render/viewaxisgizmo.cpp
    src/render/lightgizmo.h src/render/lightgizmo.cpp
    src/render/viewtrackball.h src/render/viewtrackball.cpp
)

# Backs the rasterized packers in uvpacker; the only .cpp vcglib needs compiled in.
target_sources(MeshLab2Core PRIVATE ${MESHLAB2_SOURCE_DIR}/vcglib/wrap/qt/outline2_rasterizer.cpp)

# stb_image backs readImageFile's fallback for the formats Qt declines -- notably any
# Targa without the TrueVision 2.0 footer, which QTgaHandler rejects outright. The
# implementation is compiled here, once, and stbimageimpl.cpp is the only translation
# unit that may define STB_IMAGE_IMPLEMENTATION: tinygltf pulls the same header into
# the glTF plugin, so a second definition would collide at link time.
find_path(STB_INCLUDE_DIR stb_image.h PATH_SUFFIXES stb)
if (STB_INCLUDE_DIR)
    target_include_directories(MeshLab2Core PUBLIC ${STB_INCLUDE_DIR})
    target_compile_definitions(MeshLab2Core PUBLIC MESHLAB2_HAS_STB_IMAGE)
else()
    message(WARNING "stb_image.h not found: images Qt cannot decode (legacy .tga) will fail to load.")
endif()

target_include_directories(MeshLab2Core PUBLIC
    ${MESHLAB2_SOURCE_DIR}/src/core
    ${MESHLAB2_SOURCE_DIR}/src/render
    ${MESHLAB2_SOURCE_DIR}/src/plugins
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/vcglib
    ${MESHLAB2_SOURCE_DIR}/vcglib/eigenlib
)

target_link_libraries(MeshLab2Core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::GuiPrivate
    Qt6::Widgets
)

if(WIN32)
    # Prevent the Windows SDK's min/max macros from rewriting std::min and
    # std::max in vcglib, CGAL, and plugins that consume the core target.
    target_compile_definitions(MeshLab2Core PUBLIC NOMINMAX)
    target_link_libraries(MeshLab2Core PRIVATE Psapi)
endif()

# Embree occlusion backend (no-op interface target when embree is unavailable).
target_link_libraries(MeshLab2Core PRIVATE MeshLab2Embree)

qt_add_resources(MeshLab2Core "preferences"
    PREFIX "/"
    FILES
        resources/preferences.json
)

qt_add_resources(MeshLab2Core "colormaps"
    PREFIX "/"
    FILES
        colormaps/rainbow.json
        colormaps/viridis.json
        colormaps/gray.json
        colormaps/plasma.json
        colormaps/cividis.json
        colormaps/turbo.json
)

add_subdirectory(plugins)

if(MESHLAB2_PYTHON_CONSOLE OR MESHLAB2_PYTHON_WHEEL)
    add_subdirectory(src/python)
endif()

add_library(MeshLab2MathHelp STATIC
    src/ui/mathmarkdownrenderer.h
    src/ui/mathmarkdownrenderer.cpp
)
target_link_libraries(MeshLab2MathHelp PUBLIC Qt6::Widgets)
target_include_directories(MeshLab2MathHelp PUBLIC ${MESHLAB2_SOURCE_DIR}/src/ui)
if(MESHLAB2_MATH_HELP)
    target_link_libraries(MeshLab2MathHelp PRIVATE JKQTPlotter6::JKQTMathText6)
    target_compile_definitions(MeshLab2MathHelp PRIVATE MESHLAB2_MATH_HELP)
endif()

qt_add_executable(MeshLab2
    src/app/main.cpp
    src/ui/aboutdialog.h src/ui/aboutdialog.cpp
    src/ui/systeminfo.h src/ui/systeminfo.cpp
    src/ui/mainwindow.h src/ui/mainwindow.cpp
    src/ui/meshfilterpanel.h src/ui/meshfilterpanel.cpp
    src/ui/parameterformbuilder.h src/ui/parameterformbuilder.cpp
    src/ui/preferencesdialog.h src/ui/preferencesdialog.cpp
    src/ui/filterpresentation.h src/ui/filterpresentation.cpp
    src/ui/filterpluginsinfodialog.h src/ui/filterpluginsinfodialog.cpp
    src/ui/meshsaveoptionsdialog.h src/ui/meshsaveoptionsdialog.cpp
    src/ui/snapshotdialog.h src/ui/snapshotdialog.cpp
    src/ui/updatecheck.h src/ui/updatecheck.cpp
    src/render/renderwidget.h src/render/renderwidget.cpp
    src/render/renderwidget_internal.h
    src/render/renderwidget_modes.cpp
    src/render/renderwidget_resources.cpp
    src/render/renderwidget_selection.cpp
    src/render/renderwidget_frame_plan.cpp
    src/render/renderwidget_scene_passes.cpp
    src/render/renderwidget_fill.cpp
    src/render/renderwidget_render.cpp
    src/render/renderwidget_raster.cpp
    src/render/renderwidget_uv.cpp
    src/render/viewtrackball.h
    src/render/viewstate.h
    src/render/renderoverlaypanel.h src/render/renderoverlaypanel.cpp
    src/render/interactivetool.h src/render/interactivetoolfactory.cpp
    src/render/toolstrip.h src/render/toolstrip.cpp
    src/render/tools/rubberbandselecttool.h src/render/tools/rubberbandselecttool.cpp
    src/render/tools/measuretool.h src/render/tools/measuretool.cpp
    src/render/tools/rasteraligntool.h src/render/tools/rasteraligntool.cpp
    src/render/tools/transformtool.h src/render/tools/transformtool.cpp
    src/ui/layerwidget.h src/ui/layerwidget.cpp
    src/ui/undographlayout.h src/ui/undographlayout.cpp
    src/ui/undographwidget.h src/ui/undographwidget.cpp
)

# The target is MeshLab2 (following the repository); the product is MeshLab.
set_target_properties(MeshLab2 PROPERTIES
    OUTPUT_NAME "MeshLab"
    MACOSX_BUNDLE TRUE
    # Also set as target properties, not only in the plist: the Xcode generator and
    # some Qt deployment tooling read these rather than the generated Info.plist.
    MACOSX_BUNDLE_GUI_IDENTIFIER "${MESHLAB2_BUNDLE_IDENTIFIER}"
    MACOSX_BUNDLE_BUNDLE_NAME "${MESHLAB2_BUNDLE_NAME}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${MESHLAB2_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${MESHLAB2_VERSION}"
)

# The shipped environment maps and their catalogue, where AssetFolders::shippedDir looks:
# the bundle's Resources on macOS, beside the executable elsewhere (the packaging scripts copy
# that folder along). Files, not Qt resources, so that the executable stays small and the
# user's own maps are handled the same way.
file(GLOB MESHLAB2_ENVIRONMENT_FILES CONFIGURE_DEPENDS
    "${MESHLAB2_SOURCE_DIR}/environments/*.hdr"
    "${MESHLAB2_SOURCE_DIR}/environments/environments.json")
if (APPLE)
    target_sources(MeshLab2 PRIVATE ${MESHLAB2_ENVIRONMENT_FILES})
    set_source_files_properties(${MESHLAB2_ENVIRONMENT_FILES} PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources/environments")
else()
    add_custom_command(TARGET MeshLab2 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:MeshLab2>/environments"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${MESHLAB2_ENVIRONMENT_FILES}
            "$<TARGET_FILE_DIR:MeshLab2>/environments"
        VERBATIM)
endif()

# Windows version resource. VERSIONINFO wants four numeric fields, so the YYYY.MM
# scheme is padded; the copyright sign is replaced because the .rc is read in the
# ANSI code page.
if (WIN32)
    # GUI subsystem: qt_add_executable leaves a console one, which opens a terminal
    # window behind the application. main() re-attaches the parent console for the
    # command-line-only modes.
    set_target_properties(MeshLab2 PROPERTIES WIN32_EXECUTABLE ON)
    string(REPLACE "." ";" _rc_version "${MESHLAB2_VERSION}.0.0.0")
    list(SUBLIST _rc_version 0 4 _rc_version)
    list(JOIN _rc_version "," MESHLAB2_RC_VERSION)
    string(REPLACE "©" "(C)" MESHLAB2_RC_COPYRIGHT "${MESHLAB2_BUNDLE_COPYRIGHT}")
    configure_file("${MESHLAB2_SOURCE_DIR}/resources/MeshLab.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/MeshLab.rc" @ONLY)
    target_sources(MeshLab2 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/MeshLab.rc")
endif()

option(MESHLAB2_MACOS_BUNDLE_ICON "Generate and embed the macOS app bundle icon" ON)
if (APPLE AND MESHLAB2_MACOS_BUNDLE_ICON)
    # The round eye on a rounded square filling Apple's 824-of-1024 icon grid: since
    # macOS 26 Finder shrinks an icon that does not fill that shape into a grey plate.
    set(MESHLAB2_APP_ICON_PNG "${MESHLAB2_SOURCE_DIR}/img/MeshLab_Icon_macOS_1024.png")
    set(MESHLAB2_APP_ICON_ICNS "${CMAKE_CURRENT_BINARY_DIR}/MeshLab.icns")
    add_custom_command(
        OUTPUT "${MESHLAB2_APP_ICON_ICNS}"
        COMMAND "${CMAKE_COMMAND}"
            -DINPUT_PNG=${MESHLAB2_APP_ICON_PNG}
            -DOUTPUT_ICNS=${MESHLAB2_APP_ICON_ICNS}
            -P "${MESHLAB2_SOURCE_DIR}/cmake/generate_mac_icon.cmake"
        DEPENDS "${MESHLAB2_APP_ICON_PNG}" "${MESHLAB2_SOURCE_DIR}/cmake/generate_mac_icon.cmake"
        COMMENT "Generating macOS app icon"
        VERBATIM
    )
    target_sources(MeshLab2 PRIVATE "${MESHLAB2_APP_ICON_ICNS}")
    set_source_files_properties("${MESHLAB2_APP_ICON_ICNS}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    set(MESHLAB2_BUNDLE_ICON_NAME "MeshLab.icns")
    set_target_properties(MeshLab2 PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "${MESHLAB2_BUNDLE_ICON_NAME}"
    )
endif()

# macOS bundle metadata: identity, version, minimum OS, and the document type
# associations that make double-click open, "Open With", and drag-onto-Dock work.
# Qt's default template supplies none of that — it ships a placeholder identifier,
# reports version 1.0, leaves LSMinimumSystemVersion empty, and registers no
# document types at all. Pre-configured here with @ONLY so every value is
# resolved from this scope rather than by Qt's own substitution pass.
if (APPLE)
    if (NOT DEFINED MESHLAB2_BUNDLE_ICON_NAME)
        set(MESHLAB2_BUNDLE_ICON_NAME "")
    endif()
    configure_file(
        "${MESHLAB2_SOURCE_DIR}/resources/Info.plist.in"
        "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
        @ONLY
    )
    set_target_properties(MeshLab2 PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
    )
endif()

target_include_directories(MeshLab2 PRIVATE
    ${MESHLAB2_SOURCE_DIR}/src/ui
)

foreach(MESHLAB2_GIT_STATE IN ITEMS .git/HEAD .git/logs/HEAD)
    if(EXISTS "${MESHLAB2_SOURCE_DIR}/${MESHLAB2_GIT_STATE}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${MESHLAB2_SOURCE_DIR}/${MESHLAB2_GIT_STATE}")
    endif()
endforeach()
execute_process(
    COMMAND git -C "${MESHLAB2_SOURCE_DIR}" rev-parse --short=12 HEAD
    OUTPUT_VARIABLE MESHLAB2_BUILD_ID
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT MESHLAB2_BUILD_ID)
    set(MESHLAB2_BUILD_ID "unversioned")
endif()
# The name the build goes by in the title bar and the About box, as in the original MeshLab:
# a release by its version (YYYY.MM, YYYY.MM.N for a hotfix), any other build -- a nightly, a
# local one -- by the day it was configured (YYYY.MM.DD, UTC like the artifact names), which
# the git dependency above refreshes at every commit. The packaging workflows turn the option
# on when release.yml calls them with a version.
option(MESHLAB2_RELEASE_BUILD "Name the build by MESHLAB2_VERSION rather than by its date" OFF)
if(MESHLAB2_RELEASE_BUILD)
    set(MESHLAB2_DISPLAY_VERSION "${MESHLAB2_VERSION}")
else()
    string(TIMESTAMP MESHLAB2_DISPLAY_VERSION "%Y.%m.%d" UTC)
endif()
string(TIMESTAMP MESHLAB2_BUILD_DATE "%Y-%m-%d" UTC)
# These values change at every commit, so they go into one generated source that
# configure_file rewrites only when they differ. As compile definitions they would change
# the command line of every file in the executable, and each commit would recompile all
# of them.
configure_file("${MESHLAB2_SOURCE_DIR}/src/ui/buildinfo.cpp.in"
               "${CMAKE_CURRENT_BINARY_DIR}/buildinfo.cpp" @ONLY)
target_sources(MeshLab2 PRIVATE
    src/ui/buildinfo.h
    "${CMAKE_CURRENT_BINARY_DIR}/buildinfo.cpp")
target_compile_definitions(MeshLab2 PRIVATE
    # Only a release checks for updates on its own: every other build is named by the day
    # it was configured, which is not a version and would make the comparison meaningless.
    # Help > Check for Updates stays available everywhere, so the feature can be tried.
    $<$<BOOL:${MESHLAB2_RELEASE_BUILD}>:MESHLAB2_RELEASE_BUILD>)

target_link_libraries(MeshLab2 PRIVATE
    MeshLab2Plugins
    MeshLab2MathHelp
    Qt6::Widgets
    Qt6::GuiPrivate
    Qt6::Network
)

if(COMMAND meshlab2_bundle_zippering)
    meshlab2_bundle_zippering(MeshLab2)
endif()
if(COMMAND meshlab2_bundle_quadwild)
    meshlab2_bundle_quadwild(MeshLab2)
endif()
if(COMMAND meshlab2_bundle_texture_consolidation)
    meshlab2_bundle_texture_consolidation(MeshLab2)
endif()

if(MESHLAB2_PYTHON_CONSOLE)
    target_sources(MeshLab2 PRIVATE
        src/ui/pythonconsole.h
        src/ui/pythonconsole.cpp
        src/ui/scripteditor.h
        src/ui/scripteditor.cpp
    )
    target_link_libraries(MeshLab2 PRIVATE MeshLab2PythonHost _meshlab2_bindings)
    target_compile_definitions(MeshLab2 PRIVATE MESHLAB2_PYTHON_CONSOLE)
    # Embed the Python lib dir in the rpath so the app finds libpython at
    # runtime regardless of where conda / homebrew installed it.
    set_property(TARGET MeshLab2 APPEND PROPERTY
        BUILD_RPATH "${Python_LIBRARY_DIRS}")
    set_property(TARGET MeshLab2 APPEND PROPERTY
        INSTALL_RPATH "${Python_LIBRARY_DIRS}")
endif()

qt_add_shaders(MeshLab2 "shaders"
    PREFIX "/"
    # Qt would otherwise also bake GLSL 100 es and 120. Neither can express
    # gl_ClipDistance -- SPIRV-Cross emits a global `out` that those profiles reject --
    # and qsb does not report it, so the breakage would only appear when the OpenGL
    # backend compiled the shader at run time. The clipping plane needs clip distances,
    # so the OpenGL floor is 3.2 core. Metal, D3D11 and Vulkan are unaffected.
    GLSL "150"
    FILES
        shaders/fill_smooth.vert
        shaders/fill_smooth.frag
        shaders/fill_flat.vert
        shaders/fill_flat.frag
        shaders/fill_radscale_buf.frag
        shaders/points_radscale_buf.frag
        shaders/fill_wire.vert
        shaders/fill_wire_overlay.frag
        shaders/overlay_bbox.vert
        shaders/overlay_bbox.frag
        shaders/overlay_edges.vert
        shaders/overlay_edges.frag
        shaders/overlay_fat_edges.vert
        shaders/overlay_fat_edges.frag
        shaders/overlay_fat_decorator.vert
        shaders/overlay_fat_decorator.frag
        shaders/overlay_points.vert
        shaders/overlay_points.frag
        shaders/overlay_decorator.vert
        shaders/overlay_decorator.frag
        shaders/overlay_trackball_gizmo.vert
        shaders/overlay_trackball_gizmo.frag
        shaders/grid.vert
        shaders/grid.frag
        shaders/selection_mask.vert
        shaders/selection_mask.frag
        shaders/depth_pick.vert
        shaders/depth_pick.frag
        shaders/selection_mask_morph.frag
        shaders/selection_mask_debug.frag
        shaders/selection_outline.vert
        shaders/selection_outline_extract.frag
        shaders/selection_outline.frag
        shaders/scene_background.vert
        shaders/scene_background.frag
        shaders/raster_backplate.vert
        shaders/raster_backplate.frag
        shaders/raster_projected.vert
        shaders/raster_projected.frag
        shaders/uv_background.vert
        shaders/uv_background.frag
        shaders/uv_fill_texture.vert
)

# The shaders that draw sized points, again with POINT_QUADS: each point a screen-aligned quad,
# for the backends that cannot size a point primitive (Direct3D; see shaders/point_quad.glsl).
qt_add_shaders(MeshLab2 "shaders_point_quads"
    PREFIX "/"
    GLSL "150"
    DEFINES "POINT_QUADS=1"
    FILES
        shaders/overlay_points.vert
        shaders/overlay_points.frag
        shaders/points_radscale_buf.frag
        shaders/depth_pick.vert
        shaders/overlay_decorator.vert
    OUTPUTS
        shaders/overlay_points_quads.vert.qsb
        shaders/overlay_points_quads.frag.qsb
        shaders/points_radscale_buf_quads.frag.qsb
        shaders/depth_pick_quads.vert.qsb
        shaders/overlay_decorator_quads.vert.qsb
)

qt_add_resources(MeshLab2 "icons"
    PREFIX "/"
    FILES
        img/options.png
        img/global.png
        img/normals.png
        img/boundary.png
        img/box.png
        img/clipplane.png
        img/points.png
        img/edge-mesh.png
        img/wireframe.png
        img/wire.png
        img/flat.png
        img/selected.png
        img/sel_all.png
        img/sel_none.png
        img/sel_plus.png
        img/sel_minus.png
        img/sel_inv.png
        img/delete_vert.png
        img/delete_face.png
        img/delete_facevert.png
        img/histogram.png
        img/splitH.png
        img/splitV.png
        img/MeshLab_Icon_512x512.png
        img/layer_eye_open.png
        img/layer_eye_close.png
        img/tool_select_rect.png
        img/icon_measure.png
        img/icon_raster_align.png
        img/snapshot.png
        img/axis.png
        img/tool_select_rect_dark.png
        img/icon_measure_dark.png
        img/icon_raster_align_dark.png
        img/snapshot_dark.png
        img/axis_dark.png
        img/cur_measure.png
        img/cur_raster_align.png
        img/cur_trackball.png
        img/cur_sel_rect.png
        img/cur_sel_rect_plus.png
        img/cur_sel_rect_minus.png
        img/cur_sel_rect_eye.png
        img/cur_sel_rect_plus_eye.png
        img/cur_sel_rect_minus_eye.png
        img/cur_badge_cc.png
        img/cur_badge_uv.png
)

qt_add_resources(MeshLab2 "help"
    PREFIX "/"
    FILES
        resources/quick_help_overlay.html
)

enable_testing()

qt_add_executable(MeshLab2Tests
    tests/test_document.cpp
)

target_include_directories(MeshLab2Tests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
)

target_link_libraries(MeshLab2Tests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

target_compile_definitions(MeshLab2Tests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
)

add_test(NAME MeshLab2Tests COMMAND MeshLab2Tests)

# Large test data lives outside git; see tests/datasets/datasets.json. Nothing
# fetches it automatically -- tests that need it skip when it is absent, so a
# fresh clone still runs a green ctest.
add_custom_target(fetch_test_datasets
    COMMAND ${CMAKE_COMMAND} -E echo "Fetching test datasets listed in tests/datasets/datasets.json"
    COMMAND python3 "${MESHLAB2_SOURCE_DIR}/tests/datasets/fetch.py"
    WORKING_DIRECTORY "${MESHLAB2_SOURCE_DIR}"
    USES_TERMINAL
    COMMENT "Fetching large test datasets"
)

qt_add_executable(MeshLab2ColorMapTests
    tests/test_colormap.cpp
)

target_include_directories(MeshLab2ColorMapTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
)

target_link_libraries(MeshLab2ColorMapTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2ColorMapTests COMMAND MeshLab2ColorMapTests)

if(MESHLAB2_MATH_HELP)
    qt_add_executable(MeshLab2MathMarkdownTests
        tests/test_mathmarkdown.cpp
    )
    target_link_libraries(MeshLab2MathMarkdownTests PRIVATE
        MeshLab2MathHelp
        Qt6::Test
    )
    add_test(NAME MeshLab2MathMarkdownTests COMMAND MeshLab2MathMarkdownTests)
endif()

qt_add_executable(MeshLab2FilterTests
    tests/test_filters.cpp
)

target_include_directories(MeshLab2FilterTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    # clipplane.h: the plane the render panel's Trim button hands to the filter is resolved
    # by the same code the viewport uses, so the test can check the two agree.
    ${MESHLAB2_SOURCE_DIR}/src/render
)

target_link_libraries(MeshLab2FilterTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

target_compile_definitions(MeshLab2FilterTests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
)

add_test(NAME MeshLab2FilterTests COMMAND MeshLab2FilterTests)

qt_add_executable(MeshLab2FilterCreationTests
    tests/test_filter_creation.cpp
)

target_include_directories(MeshLab2FilterCreationTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
)

target_link_libraries(MeshLab2FilterCreationTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

target_compile_definitions(MeshLab2FilterCreationTests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
)

add_test(NAME MeshLab2FilterCreationTests COMMAND MeshLab2FilterCreationTests)

qt_add_executable(MeshLab2FilterDescriptorTests
    tests/test_filter_descriptors.cpp
    src/ui/filterpresentation.h src/ui/filterpresentation.cpp
)

target_include_directories(MeshLab2FilterDescriptorTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/ui
)

target_link_libraries(MeshLab2FilterDescriptorTests PRIVATE
    MeshLab2Plugins
    MeshLab2MathHelp
    Qt6::Test
)

target_compile_definitions(MeshLab2FilterDescriptorTests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
)

add_test(NAME MeshLab2FilterDescriptorTests COMMAND MeshLab2FilterDescriptorTests)

# Reads .gitmodules, vcpkg.json and the vendored trees back against the About dialog's
# Libraries tab, so that list cannot go stale unnoticed. Parses sources as text, so it
# links nothing but QtTest.
qt_add_executable(MeshLab2ThirdPartyTests
    tests/test_third_party.cpp
)

target_link_libraries(MeshLab2ThirdPartyTests PRIVATE
    Qt6::Test
)

target_compile_definitions(MeshLab2ThirdPartyTests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
)

add_test(NAME MeshLab2ThirdPartyTests COMMAND MeshLab2ThirdPartyTests)

qt_add_executable(MeshLab2FilterSmokeTests
    tests/test_filter_smoke.cpp
)

target_include_directories(MeshLab2FilterSmokeTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
)

target_link_libraries(MeshLab2FilterSmokeTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

target_compile_definitions(MeshLab2FilterSmokeTests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
)

add_test(NAME MeshLab2FilterSmokeTests COMMAND MeshLab2FilterSmokeTests)
# The whole sweep is one QtTest function (runsOrRefuses, one data row per filter), and
# QtTest's watchdog aborts a function after 300 s. The sweep grows with every filter and took
# 272 s on a CI runner at 2026-12-07, 332 s on the next run: a limit it had nearly met, not
# a hang. Both limits are raised together so the one that fires says what it is.
set_tests_properties(MeshLab2FilterSmokeTests PROPERTIES
    ENVIRONMENT "QTEST_FUNCTION_TIMEOUT=1800000"
    TIMEOUT 2400)

# ParameterFormBuilder deliberately depends on nothing but Document + Qt Widgets,
# so it can be compiled straight into the test rather than dragging in the app.
qt_add_executable(MeshLab2ParameterFormTests
    tests/test_parameterform.cpp
    src/ui/parameterformbuilder.h src/ui/parameterformbuilder.cpp
)

target_include_directories(MeshLab2ParameterFormTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/ui
)

target_link_libraries(MeshLab2ParameterFormTests PRIVATE
    # The document-coupled editors (the layer pickers) can only be exercised against a
    # real Document, whose constructor registers the built-in plugins -- so this widgets
    # test has to link them even though it never runs a filter.
    MeshLab2Plugins
    MeshLab2Core
    Qt6::Test
    Qt6::Widgets
)

add_test(NAME MeshLab2ParameterFormTests COMMAND MeshLab2ParameterFormTests)

# The layer panel only needs Document and Qt Widgets, so it is compiled into its test, which
# can then look at what it lays out (the visibility-set chips).
qt_add_executable(MeshLab2LayerWidgetTests
    tests/test_layerwidget.cpp
    src/ui/layerwidget.h src/ui/layerwidget.cpp
)

target_include_directories(MeshLab2LayerWidgetTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/ui
)

target_link_libraries(MeshLab2LayerWidgetTests PRIVATE
    MeshLab2Plugins
    MeshLab2Core
    Qt6::Test
    Qt6::Widgets
)

add_test(NAME MeshLab2LayerWidgetTests COMMAND MeshLab2LayerWidgetTests)

# The interactive tools' strip only needs the InteractiveTool interface and Qt Widgets, so it is
# compiled into its test, which drives it with a stand-in tool.
qt_add_executable(MeshLab2ToolStripTests
    tests/test_toolstrip.cpp
    src/render/toolstrip.h src/render/toolstrip.cpp
)

target_include_directories(MeshLab2ToolStripTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}/src/render
)

target_link_libraries(MeshLab2ToolStripTests PRIVATE
    Qt6::Test
    Qt6::Widgets
)

add_test(NAME MeshLab2ToolStripTests COMMAND MeshLab2ToolStripTests)

# The render settings panel, compiled into its test with the Core it reads (preferences, color
# maps, environment maps); Preferences reaches the plugin registries, hence MeshLab2Plugins.
qt_add_executable(MeshLab2RenderOverlayPanelTests
    tests/test_renderoverlaypanel.cpp
    src/render/renderoverlaypanel.h src/render/renderoverlaypanel.cpp
)

target_include_directories(MeshLab2RenderOverlayPanelTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}/src/render
)

target_link_libraries(MeshLab2RenderOverlayPanelTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
    Qt6::Widgets
)

add_test(NAME MeshLab2RenderOverlayPanelTests COMMAND MeshLab2RenderOverlayPanelTests)

# OpenGL links a pipeline's two stages into one program, and refuses it when they declare a
# shared uniform differently -- which the other backends never check. This reads the GLSL the
# build baked for the application's shaders, so it runs after the application is built.
qt_add_executable(MeshLab2ShaderInterfaceTests
    tests/test_shader_interfaces.cpp
)

target_compile_definitions(MeshLab2ShaderInterfaceTests PRIVATE
    TEST_SOURCE_DIR="${MESHLAB2_SOURCE_DIR}"
    MESHLAB2_QSB_DIR="${CMAKE_CURRENT_BINARY_DIR}/.qsb/shaders"
)

target_link_libraries(MeshLab2ShaderInterfaceTests PRIVATE
    Qt6::GuiPrivate
    Qt6::Test
)

add_dependencies(MeshLab2ShaderInterfaceTests MeshLab2)
add_test(NAME MeshLab2ShaderInterfaceTests COMMAND MeshLab2ShaderInterfaceTests)

qt_add_executable(MeshLab2PreferencesTests
    tests/test_preferences.cpp
)

target_include_directories(MeshLab2PreferencesTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/core
)

# MeshLab2Core's Document pulls in the plugin registries, so link the same
# aggregate the other document-backed tests use.
target_link_libraries(MeshLab2PreferencesTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

add_test(NAME MeshLab2PreferencesTests COMMAND MeshLab2PreferencesTests)

# The Action History's layout is pure, so it is compiled straight into its test, which
# needs only Core (for the undo types and parameter comparison).
qt_add_executable(MeshLab2UndoGraphLayoutTests
    tests/test_undographlayout.cpp
    src/ui/undographlayout.h src/ui/undographlayout.cpp
)

target_include_directories(MeshLab2UndoGraphLayoutTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/ui
)

target_link_libraries(MeshLab2UndoGraphLayoutTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2UndoGraphLayoutTests COMMAND MeshLab2UndoGraphLayoutTests)

# The update check's version comparison and manifest parsing are pure, so they compile
# straight into their test. Nothing of MeshLab's is linked: keeping Preferences out of
# updatecheck.cpp is what lets this be Qt alone rather than the whole plugin aggregate.
# The request itself is not reachable from ctest -- it needs the network, a TLS backend
# and a live endpoint.
qt_add_executable(MeshLab2UpdateCheckTests
    tests/test_updatecheck.cpp
    src/ui/updatecheck.h src/ui/updatecheck.cpp
)

target_include_directories(MeshLab2UpdateCheckTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}/src/ui
)

target_link_libraries(MeshLab2UpdateCheckTests PRIVATE
    Qt6::Network
    Qt6::Test
)

add_test(NAME MeshLab2UpdateCheckTests COMMAND MeshLab2UpdateCheckTests)

qt_add_executable(MeshLab2ViewLayoutTests
    tests/test_viewsplitterlayout.cpp
)

target_include_directories(MeshLab2ViewLayoutTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Splitter surgery only, so this needs Core rather than the whole plugin aggregate.
target_link_libraries(MeshLab2ViewLayoutTests PRIVATE
    MeshLab2Core
    Qt6::Test
    Qt6::Widgets
)

add_test(NAME MeshLab2ViewLayoutTests COMMAND MeshLab2ViewLayoutTests)

qt_add_executable(MeshLab2ViewGridLayoutTests
    tests/test_viewgridlayout.cpp
)

target_include_directories(MeshLab2ViewGridLayoutTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Tile arithmetic only -- no document, no GPU, not even a widget.
target_link_libraries(MeshLab2ViewGridLayoutTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2ViewGridLayoutTests COMMAND MeshLab2ViewGridLayoutTests)

qt_add_executable(MeshLab2ViewTrackballTests
    tests/test_viewtrackball.cpp
)

target_include_directories(MeshLab2ViewTrackballTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Camera arithmetic only -- no GPU, not even a widget. The trackball reads its defaults from
# the preferences, and MeshLab2Core's Document pulls in the plugin registries, so link the
# aggregate that carries them.
target_link_libraries(MeshLab2ViewTrackballTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

add_test(NAME MeshLab2ViewTrackballTests COMMAND MeshLab2ViewTrackballTests)

qt_add_executable(MeshLab2ViewFrustumGizmoTests
    tests/test_viewfrustumgizmo.cpp
)

target_include_directories(MeshLab2ViewFrustumGizmoTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Frustum arithmetic only -- no document, no GPU, not even a widget.
target_link_libraries(MeshLab2ViewFrustumGizmoTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2ViewFrustumGizmoTests COMMAND MeshLab2ViewFrustumGizmoTests)

qt_add_executable(MeshLab2ViewGridTests
    tests/test_viewgrid.cpp
)

target_include_directories(MeshLab2ViewGridTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Which plane and how finely ruled -- no GPU. The style is read from the preferences, which
# reach the plugin registry, hence the plugins rather than the core alone.
target_link_libraries(MeshLab2ViewGridTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
)

add_test(NAME MeshLab2ViewGridTests COMMAND MeshLab2ViewGridTests)

qt_add_executable(MeshLab2ClipPlaneTests
    tests/test_clipplane.cpp
)

target_include_directories(MeshLab2ClipPlaneTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Plane arithmetic only -- no document, no GPU, not even a widget.
target_link_libraries(MeshLab2ClipPlaneTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2ClipPlaneTests COMMAND MeshLab2ClipPlaneTests)

qt_add_executable(MeshLab2LineGeometryTests
    tests/test_linegeometry.cpp
)

target_include_directories(MeshLab2LineGeometryTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

# Line geometry only -- no document, no GPU, not even a widget.
target_link_libraries(MeshLab2LineGeometryTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2LineGeometryTests COMMAND MeshLab2LineGeometryTests)

qt_add_executable(MeshLab2AxisGizmoTests
    tests/test_viewaxisgizmo.cpp
)

target_include_directories(MeshLab2AxisGizmoTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
    ${MESHLAB2_SOURCE_DIR}/src/core
)

# The gizmo reads Preferences, which drags in Document, which references the plugin
# registries -- so this needs the same aggregate the other document-backed tests link.
target_link_libraries(MeshLab2AxisGizmoTests PRIVATE
    MeshLab2Plugins
    Qt6::Test
    Qt6::Widgets
)

add_test(NAME MeshLab2AxisGizmoTests COMMAND MeshLab2AxisGizmoTests)

qt_add_executable(MeshLab2RenderSettingsJsonTests
    tests/test_rendersettingsjson.cpp
)

target_include_directories(MeshLab2RenderSettingsJsonTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

target_link_libraries(MeshLab2RenderSettingsJsonTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2RenderSettingsJsonTests COMMAND MeshLab2RenderSettingsJsonTests)

qt_add_executable(MeshLab2EnvironmentMapTests
    tests/test_environmentmap.cpp
)

target_include_directories(MeshLab2EnvironmentMapTests PRIVATE
    ${MESHLAB2_SOURCE_DIR}
    ${MESHLAB2_SOURCE_DIR}/src/render
)

target_link_libraries(MeshLab2EnvironmentMapTests PRIVATE
    MeshLab2Core
    Qt6::Test
)

add_test(NAME MeshLab2EnvironmentMapTests COMMAND MeshLab2EnvironmentMapTests)

# Keep every test binary out of the developer's MeshLab settings (see the file). Each test
# above is named after its target.
get_directory_property(MESHLAB2_TEST_NAMES TESTS)
foreach(test_name IN LISTS MESHLAB2_TEST_NAMES)
    if(TARGET ${test_name})
        target_sources(${test_name} PRIVATE tests/isolatedsettings.cpp)
    endif()
endforeach()

# Batch mode: the application itself runs tests/test_script_mode.py with no window. A
# script that raises must fail the process, which the second test inverts.
if(MESHLAB2_PYTHON_CONSOLE)
    foreach(mode pass fail)
        add_test(NAME MeshLab2ScriptMode_${mode}
            COMMAND MeshLab2 --script ${MESHLAB2_SOURCE_DIR}/tests/test_script_mode.py
                    ${MESHLAB2_SOURCE_DIR}/tests/data/simple.off ${mode})
    endforeach()
    set_tests_properties(MeshLab2ScriptMode_fail PROPERTIES WILL_FAIL TRUE)
endif()
