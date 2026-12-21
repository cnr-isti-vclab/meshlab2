option(MESHLAB2_PLUGIN_FILTER_UNFOLDING "Build the unfolding filters (Zawallich's tabu search and Surface Flows)" ON)

if (NOT MESHLAB2_PLUGIN_FILTER_UNFOLDING)
    message(STATUS "Skipping filter_unfolding - plugin disabled")
    return()
endif()

find_package(Eigen3 CONFIG QUIET)
if (NOT TARGET Eigen3::Eigen)
    message(STATUS "Skipping filter_unfolding - Eigen3 not found")
    return()
endif()

# The part of LZaw/Unfolding the two filters need: the Steepest Edge and MST unfolders, the unfold
# tree, the 2D layout and its collision detector, the tabu solver, and the surface flows with their
# solver. Left out: the other solvers, the GUI and the command line. See UPSTREAM.md.
set(_unfolding_upstream
    Collisions/Detector/CollisionDetector
    Collisions/Solver/2D/CollisionSolver2DBase
    Collisions/Solver/2D/TabuSolver
    Collisions/Solver/CollisionSolverBase
    Collisions/Solver/Holistic/CollisionSolverHolisticBase
    Collisions/Solver/Holistic/Geometric/CollisionSolverHolisticGeometric
    Datastructures/Matrices/LaplaceMatrix
    Datastructures/Matrices/MassMatrix
    Datastructures/Mesh/DualGraph
    Datastructures/Mesh/DualGraphNode
    Datastructures/Mesh/FaceList
    Datastructures/Mesh/Mesh
    Datastructures/Mesh/MeshIO
    Datastructures/Mesh/OriginalMesh
    Datastructures/Mesh/UnfoldMesh
    Datastructures/Polygon/Polygon2D
    Datastructures/Polygon/PolygonList
    Datastructures/Unfolding/UnfoldTree
    Datastructures/Unfolding/UnfoldTreeList
    Datastructures/Unfolding/UnfoldTreeListIO
    Model/Model2D
    Model/Model3D
    SVG/SVGWriter
    Transformer/AngleEqualizeTransformer
    Transformer/CCF/CCFLaplaceTransformer
    Transformer/CCF/CCFTransformer
    Transformer/CCF/CCFWillmoreTransformer
    Transformer/CCF/CCFZeroTransformer
    Transformer/CCF/DerivedQuaterniond
    Transformer/ConformalizedMeanCurvatureTransformer
    Transformer/EdgeNormalAlignTransformer
    Transformer/GenericTransformer
    Transformer/MassSpringTransformer
    Unfolding/BFSUnfolder
    Unfolding/DFSUnfolder
    Unfolding/MSTDiffUnfolder
    Unfolding/MSTQuotientUnfolder
    Unfolding/MSTUnfolder
    Unfolding/SteepestEdgeUnfolder
    Unfolding/Unfolder
    Unfolding/WeightedSteepestEdgeUnfolder
    Util/DDGUtil
    Util/FileUtil
    Util/PolygonUtil)
list(TRANSFORM _unfolding_upstream PREPEND upstream/src/)
list(TRANSFORM _unfolding_upstream APPEND .cpp)

add_library(MeshLab2PluginFilterUnfolding STATIC
    unfoldingfilterplugin.h
    unfoldingfilterplugin.cpp
    foldableprint.h
    foldableprint.cpp
    ${_unfolding_upstream}
)

target_include_directories(MeshLab2PluginFilterUnfolding
    PUBLIC
        ${MESHLAB2_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/upstream/src
)

# UNFOLDING_NO_LIBIGL: no file reading, writing or decimation through libigl (a patch, see UPSTREAM.md).
# UNFOLDING_EXACT_OVERLAP: faces collide when their interiors overlap (vcglib), not only when their
#   edges cross (a patch, see UPSTREAM.md).
target_compile_definitions(MeshLab2PluginFilterUnfolding PRIVATE
    UNFOLDING_NO_LIBIGL UNFOLDING_EXACT_OVERLAP)
if (MSVC)
    # MSVC hides the non-standard M_PI constant used by the upstream sources
    # unless this is defined before any of the C/C++ math headers are included.
    target_compile_definitions(MeshLab2PluginFilterUnfolding PRIVATE _USE_MATH_DEFINES)
endif()

# Nothing here needs moc, and scanning the vendored tree for it costs build time.
set_target_properties(MeshLab2PluginFilterUnfolding PROPERTIES AUTOMOC OFF)

target_link_libraries(MeshLab2PluginFilterUnfolding
    PUBLIC
        MeshLab2Core
        Qt6::Core
    PRIVATE
        Eigen3::Eigen
)

qt_add_resources(MeshLab2PluginFilterUnfolding "filter_unfolding_descriptors"
    PREFIX "/filters/meshlab2.filter.unfolding"
    FILES filters.json
)
