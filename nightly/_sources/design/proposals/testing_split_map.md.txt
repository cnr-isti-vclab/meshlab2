# Detailed Test Split Map

Proposal, not implemented. This is the method-level companion to the
[testing framework proposal](testing_framework.md), updated on 2026-11-30.
No test, helper, fixture or CMake definition has moved. The target paths below
are proposed source ownership, not a commitment to one executable per source.

## Baseline and reconciliation

Baseline commit: `a40b2a88e3acebb691cc812890c523187b132a50`. The working tree was
clean when this audit began. Source fingerprints make the table auditable if
the maintainer adds tests while the proposal is under review. Refresh the map
against the then-current sources before applying it.

| Source | Lines | Out-of-class definitions | SHA-256 |
|---|---:|---:|---|
| `tests/test_filters.cpp` | 20,688 | 290 | `e845149a26920ad1a7eff4386497d5fdb9b8e7290f605d223b4830d81614c27c` |
| `tests/test_document.cpp` | 6,403 | 129 | `462a8285bb578d64558ced3edddf3ddadf0a9c8fc0f9b46e556df5bac9cd17a8` |

All **419 out-of-class definitions** have exactly one target. They comprise
**417 ordinary test methods + 1 benchmark + 1 `_data` factory**. Additionally,
FilterTests has **2 inline lifecycle hooks**, mapped separately below. Counts
are source methods, not runtime data rows or passing assertions.

Verification on the rebuilt Release binaries: `-functions` lists exactly the
mapped **289 FilterTests functions and 129 DocumentTests functions**. The one
`_data` factory is not an independently executable function. Discovery did not
execute these two behavioral suites; the separate smoke timing/results are in
the parent proposal.

| Origin | Per-plugin | Shared filter contracts/descriptors | Integration | Core | UI | Repository | Benchmark | Total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `test_filters.cpp` | 241 | 20 | 23 | 3 | 1 | 2 | 0 | 290 |
| `test_document.cpp` | 34 | 0 | 4 | 89 | 1 | 0 | 1 | 129 |
| **Total** | **275** | **20** | **27** | **92** | **2** | **2** | **1** | **419** |

The 20 shared filter definitions include the `_data` factory. The remaining
21 existing C++ suites retain the file-level ownership in the parent proposal;
they are not split by this table. Five methods join the existing descriptor
suite. There are **61 destination source paths** below, one of which is that
existing suite; this is not a proposal for 61 new executables.

## Ownership decisions

- Resolve a filter ID against `plugins/*/filters.json`. The owning directory,
  rather than a category or an algorithm-name guess, determines its plugin.
- A sphere creator, UV generator, normal estimator or measurement oracle used
  as setup does not automatically own the test. The asserted behavior decides.
- Keep methods that test an actual chain or compare implementations intact in
  integration. Do not split their assertions simply to force per-plugin purity.
- Keep document transaction/revision/undo contracts central even when a concrete
  plugin acts as a witness. Keep adapter-specific regressions with their plugin.
- Metadata-only rules move to the descriptor tier; reconcile the existing
  vocabulary/name checks there without discarding distinct assertions.
- Existing direct vcglib checks remain MeshLab-side regression coverage using
  VCGMesh; this proposal moves nothing into vcglib and creates no sample suite.
- Every method row has verdict **move intact** unless its final column says
  otherwise. Local lambdas and inline fixture construction move with the method.
  Optional-plugin/data skip branches and numerical tolerances stay unchanged.

## Destination catalog

All target paths are relative to `tests/`. References in the evidence column
are current production/manifest owners. The source tables below identify the
actual called filters/APIs and the important shared-boundary exceptions.

| Key | Target source | Definitions | Measured ownership evidence |
|---|---|---:|---|
| T01 | `benchmarks/benchmark_load.cpp` | 1 | Existing QBENCHMARK block; tests/data/simple.off |
| T02 | `core/test_camera.cpp` | 7 | [`src/core/camerashot.cpp`](../../../src/core/camerashot.cpp); APIs/assertions in rows below |
| T03 | `core/test_colmap.cpp` | 3 | [`src/core/document_colmap.cpp`](../../../src/core/document_colmap.cpp); APIs/assertions in rows below |
| T04 | `core/test_geometry_regressions.cpp` | 6 | [`src/core/vcgmesh.h`](../../../src/core/vcgmesh.h); APIs/assertions in rows below |
| T05 | `core/test_helperprocess.cpp` | 3 | [`src/core/helperprocess.cpp`](../../../src/core/helperprocess.cpp); APIs/assertions in rows below |
| T06 | `core/test_io.cpp` | 9 | [`src/core/document_io.cpp`](../../../src/core/document_io.cpp); APIs/assertions in rows below |
| T07 | `core/test_layers.cpp` | 11 | [`src/core/document_layers.cpp`](../../../src/core/document_layers.cpp); APIs/assertions in rows below |
| T08 | `core/test_logging.cpp` | 5 | [`src/core/document_logging.cpp`](../../../src/core/document_logging.cpp); APIs/assertions in rows below |
| T09 | `core/test_memory.cpp` | 5 | [`src/core/document_memory.cpp`](../../../src/core/document_memory.cpp); APIs/assertions in rows below |
| T10 | `core/test_project.cpp` | 11 | [`src/core/document_project.cpp`](../../../src/core/document_project.cpp); APIs/assertions in rows below |
| T11 | `core/test_rasters.cpp` | 8 | [`src/core/document_layers.cpp`](../../../src/core/document_layers.cpp); APIs/assertions in rows below |
| T12 | `core/test_textures.cpp` | 2 | [`src/core/textureresampling.cpp`](../../../src/core/textureresampling.cpp); APIs/assertions in rows below |
| T13 | `core/test_undo.cpp` | 22 | [`src/core/document_undo.cpp`](../../../src/core/document_undo.cpp); APIs/assertions in rows below |
| T14 | `filters/test_execution_contracts.cpp` | 13 | Registry/Document execution, descriptor-only checks, or registry-wide scope enumeration |
| T15 | `filters/test_filter_descriptors.cpp` | 5 | Registry/Document execution, descriptor-only checks, or registry-wide scope enumeration |
| T16 | `filters/test_selection_scope.cpp` | 2 | Registry/Document execution, descriptor-only checks, or registry-wide scope enumeration |
| T17 | `integration/test_filter_workflows.cpp` | 17 | Multiple production owners asserted in the same method; see row evidence |
| T18 | `integration/test_io_workflows.cpp` | 4 | Multiple production owners asserted in the same method; see row evidence |
| T19 | `integration/test_texmetro_report.cpp` | 1 | Multiple production owners asserted in the same method; see row evidence |
| T20 | `integration/test_texture_workflows.cpp` | 5 | Multiple production owners asserted in the same method; see row evidence |
| T21 | `plugins/filter_camera/test_filters.cpp` | 11 | [`plugins/filter_camera/filters.json`](../../../plugins/filter_camera/filters.json); plugin CMake target in same directory |
| T22 | `plugins/filter_cgal/test_filters.cpp` | 10 | [`plugins/filter_cgal/filters.json`](../../../plugins/filter_cgal/filters.json); plugin CMake target in same directory |
| T23 | `plugins/filter_clean/test_filters.cpp` | 4 | [`plugins/filter_clean/filters.json`](../../../plugins/filter_clean/filters.json); plugin CMake target in same directory |
| T24 | `plugins/filter_color_projection/test_filters.cpp` | 2 | [`plugins/filter_color_projection/filters.json`](../../../plugins/filter_color_projection/filters.json); plugin CMake target in same directory |
| T25 | `plugins/filter_colorproc/test_filters.cpp` | 3 | [`plugins/filter_colorproc/filters.json`](../../../plugins/filter_colorproc/filters.json); plugin CMake target in same directory |
| T26 | `plugins/filter_create/test_filters.cpp` | 4 | [`plugins/filter_create/filters.json`](../../../plugins/filter_create/filters.json); plugin CMake target in same directory |
| T27 | `plugins/filter_embree/test_filters.cpp` | 2 | [`plugins/filter_embree/filters.json`](../../../plugins/filter_embree/filters.json); plugin CMake target in same directory |
| T28 | `plugins/filter_expression/test_filters.cpp` | 7 | [`plugins/filter_expression/filters.json`](../../../plugins/filter_expression/filters.json); plugin CMake target in same directory |
| T29 | `plugins/filter_geodesic/test_filters.cpp` | 2 | [`plugins/filter_geodesic/filters.json`](../../../plugins/filter_geodesic/filters.json); plugin CMake target in same directory |
| T30 | `plugins/filter_geogram/test_filters.cpp` | 8 | [`plugins/filter_geogram/filters.json`](../../../plugins/filter_geogram/filters.json); plugin CMake target in same directory |
| T31 | `plugins/filter_icp/test_filters.cpp` | 2 | [`plugins/filter_icp/filters.json`](../../../plugins/filter_icp/filters.json); plugin CMake target in same directory |
| T32 | `plugins/filter_igl/test_filters.cpp` | 3 | [`plugins/filter_igl/filters.json`](../../../plugins/filter_igl/filters.json); plugin CMake target in same directory |
| T33 | `plugins/filter_isoparam/test_filters.cpp` | 6 | [`plugins/filter_isoparam/filters.json`](../../../plugins/filter_isoparam/filters.json); plugin CMake target in same directory |
| T34 | `plugins/filter_layer/test_filters.cpp` | 3 | [`plugins/filter_layer/filters.json`](../../../plugins/filter_layer/filters.json); plugin CMake target in same directory |
| T35 | `plugins/filter_measure/test_filters.cpp` | 9 | [`plugins/filter_measure/filters.json`](../../../plugins/filter_measure/filters.json); plugin CMake target in same directory |
| T36 | `plugins/filter_meshfix/test_filters.cpp` | 1 | [`plugins/filter_meshfix/filters.json`](../../../plugins/filter_meshfix/filters.json); plugin CMake target in same directory |
| T37 | `plugins/filter_meshing/test_filters.cpp` | 47 | [`plugins/filter_meshing/filters.json`](../../../plugins/filter_meshing/filters.json); plugin CMake target in same directory |
| T38 | `plugins/filter_open3d/test_filters.cpp` | 18 | [`plugins/filter_open3d/filters.json`](../../../plugins/filter_open3d/filters.json); plugin CMake target in same directory |
| T39 | `plugins/filter_qslim/test_filters.cpp` | 1 | [`plugins/filter_qslim/filters.json`](../../../plugins/filter_qslim/filters.json); plugin CMake target in same directory |
| T40 | `plugins/filter_sampling/test_filters.cpp` | 5 | [`plugins/filter_sampling/filters.json`](../../../plugins/filter_sampling/filters.json); plugin CMake target in same directory |
| T41 | `plugins/filter_screened_poisson/test_filters.cpp` | 2 | [`plugins/filter_screened_poisson/filters.json`](../../../plugins/filter_screened_poisson/filters.json); plugin CMake target in same directory |
| T42 | `plugins/filter_select/test_filters.cpp` | 18 | [`plugins/filter_select/filters.json`](../../../plugins/filter_select/filters.json); plugin CMake target in same directory |
| T43 | `plugins/filter_texture/test_filters.cpp` | 14 | [`plugins/filter_texture/filters.json`](../../../plugins/filter_texture/filters.json); plugin CMake target in same directory |
| T44 | `plugins/filter_texture_consolidation/test_filters.cpp` | 2 | [`plugins/filter_texture_consolidation/filters.json`](../../../plugins/filter_texture_consolidation/filters.json); plugin CMake target in same directory |
| T45 | `plugins/filter_texture_defragmentation/test_filters.cpp` | 5 | [`plugins/filter_texture_defragmentation/filters.json`](../../../plugins/filter_texture_defragmentation/filters.json); plugin CMake target in same directory |
| T46 | `plugins/filter_texture_signal_processing/test_filters.cpp` | 8 | [`plugins/filter_texture_signal_processing/filters.json`](../../../plugins/filter_texture_signal_processing/filters.json); plugin CMake target in same directory |
| T47 | `plugins/filter_trioptimize/test_filters.cpp` | 2 | [`plugins/filter_trioptimize/filters.json`](../../../plugins/filter_trioptimize/filters.json); plugin CMake target in same directory |
| T48 | `plugins/filter_trueform/test_filters.cpp` | 31 | [`plugins/filter_trueform/filters.json`](../../../plugins/filter_trueform/filters.json); plugin CMake target in same directory |
| T49 | `plugins/filter_unsharp/test_filters.cpp` | 3 | [`plugins/filter_unsharp/filters.json`](../../../plugins/filter_unsharp/filters.json); plugin CMake target in same directory |
| T50 | `plugins/filter_vertex_displacement/test_filters.cpp` | 1 | [`plugins/filter_vertex_displacement/filters.json`](../../../plugins/filter_vertex_displacement/filters.json); plugin CMake target in same directory |
| T51 | `plugins/filter_voronoi/test_filters.cpp` | 7 | [`plugins/filter_voronoi/filters.json`](../../../plugins/filter_voronoi/filters.json); plugin CMake target in same directory |
| T52 | `plugins/io_3mf/test_io.cpp` | 2 | [`plugins/io_3mf/threemfplugin.cpp`](../../../plugins/io_3mf/threemfplugin.cpp); plugin CMake target in same directory |
| T53 | `plugins/io_e57/test_io.cpp` | 5 | [`plugins/io_e57/e57importplugin.cpp`](../../../plugins/io_e57/e57importplugin.cpp); plugin CMake target in same directory |
| T54 | `plugins/io_gltf/test_io.cpp` | 5 | [`plugins/io_gltf/gltfimportplugin.cpp`](../../../plugins/io_gltf/gltfimportplugin.cpp); plugin CMake target in same directory |
| T55 | `plugins/io_las/test_io.cpp` | 2 | [`plugins/io_las/lasplugin.cpp`](../../../plugins/io_las/lasplugin.cpp); plugin CMake target in same directory |
| T56 | `plugins/io_trueform/test_io.cpp` | 1 | [`plugins/io_trueform/trueformioplugin.cpp`](../../../plugins/io_trueform/trueformioplugin.cpp); plugin CMake target in same directory |
| T57 | `plugins/io_usd/test_io.cpp` | 5 | [`plugins/io_usd/usdplugin.cpp`](../../../plugins/io_usd/usdplugin.cpp); plugin CMake target in same directory |
| T58 | `plugins/io_vcg/test_io.cpp` | 14 | [`plugins/io_vcg/vcgimportplugin.cpp`](../../../plugins/io_vcg/vcgimportplugin.cpp); plugin CMake target in same directory |
| T59 | `repository/test_ui_references.cpp` | 2 | Source-text scan against app resource CMake / registered filter IDs |
| T60 | `ui/test_filedialogdirectory.cpp` | 1 | SelectionShortcuts or FileDialogDirectory API calls in method body |
| T61 | `ui/test_selectionshortcuts.cpp` | 1 | SelectionShortcuts or FileDialogDirectory API calls in method body |

## FilterTests: current → target → evidence → verdict

Source links and line numbers refer to the fingerprinted baseline. Manifest
IDs shown are literal IDs in the method body; the catalog resolves ownership.
When a row has additional fixture/oracle calls, its boundary explanation takes
precedence over simply counting plugin references.

| Current method (source line) | Target | Measured calls / boundary evidence | Verdict |
|---|---|---|---|
| [`filterRegistryExposesBuiltins`](../../../tests/test_filters.cpp#L724) (724) | T15 | Registry identity/provenance assertions; no filter execution. | Join descriptor tier; preserve assertions |
| [`filterApplicabilityReflectsDocumentState`](../../../tests/test_filters.cpp#L868) (868) | T14 | Applicability changes with Document state; shared execution contract. | Move intact |
| [`planarSectionSurfaceUsesCpuTessellator`](../../../tests/test_filters.cpp#L926) (926) | T37 | Manifest IDs: `create_polyline_from_planar_section`. | Move intact |
| [`basicFiltersRunOnLoadedMesh`](../../../tests/test_filters.cpp#L1000) (1000) | T17 | Runs summary, normalization, scale, duplication and creation as a workflow. | Move intact |
| [`trimByPlaneCutsAtThePlaneAndKeepsTheScalar`](../../../tests/test_filters.cpp#L1082) (1082) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneClosesTheCutOnRequest`](../../../tests/test_filters.cpp#L1139) (1139) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneSaysWhyACutStaysOpen`](../../../tests/test_filters.cpp#L1249) (1249) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneClosesAConcentricCutAsAnAnnulus`](../../../tests/test_filters.cpp#L1274) (1274) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneClosesTwoDisjointCutsSeparately`](../../../tests/test_filters.cpp#L1354) (1354) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneClosesShellsThatPassThroughEachOther`](../../../tests/test_filters.cpp#L1422) (1422) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneCutsExactlyByDefault`](../../../tests/test_filters.cpp#L1469) (1469) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`isosurfaceFromExpressionSitsWhereTheFieldIsZero`](../../../tests/test_filters.cpp#L1508) (1508) | T28 | Manifest IDs: `create_isosurface_from_expression`. | Move intact |
| [`isosurfacesCloseAtTheVolumeBoundary`](../../../tests/test_filters.cpp#L1529) (1529) | T17 | Asserts volume closure for both basic-noise and expression isosurfaces. | Move intact |
| [`trimByPlaneReproducesTheViewportClippingPlane`](../../../tests/test_filters.cpp#L1587) (1587) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneClosesObliqueCutsToo`](../../../tests/test_filters.cpp#L1679) (1679) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`trimPointCloudByPlaneDropsThePointsBehindIt`](../../../tests/test_filters.cpp#L1739) (1739) | T37 | Manifest IDs: `trim_point_cloud_by_plane`. | Move intact |
| [`trimByPlaneOnAMovedLayerReproducesTheViewportClippingPlane`](../../../tests/test_filters.cpp#L1813) (1813) | T37 | Manifest IDs: `trim_point_cloud_by_plane`, `trim_surface_by_plane`. | Move intact |
| [`trimByPlaneRefusesRatherThanEmptyTheLayer`](../../../tests/test_filters.cpp#L1873) (1873) | T37 | Manifest IDs: `trim_surface_by_plane`. | Move intact |
| [`cameraFramingFiltersMakeAndKeepOrthographicShots`](../../../tests/test_filters.cpp#L1911) (1911) | T21 | Manifest IDs: `set_camera_from_direction`. | Move intact |
| [`setCameraToViewSelectionFacesTheSelection`](../../../tests/test_filters.cpp#L1960) (1960) | T21 | Manifest IDs: `set_camera_to_view_selection`. | Move intact |
| [`setCameraToFrameFromViewpointKeepsTheEye`](../../../tests/test_filters.cpp#L1986) (1986) | T21 | Manifest IDs: `set_camera_to_frame_from_viewpoint`. | Move intact |
| [`setRasterCameraFromViewSeesWhatTheViewSees`](../../../tests/test_filters.cpp#L2049) (2049) | T21 | Manifest IDs: `set_raster_camera`. | Move intact |
| [`alignRasterByCorrespondencesRecoversTheGargoyleCameras`](../../../tests/test_filters.cpp#L2133) (2133) | T21 | Manifest IDs: `align_current_raster_to_mesh_by_point_correspondences`. | Move intact |
| [`alignRasterByMutualInformationRecoversTheGargoyleCameras`](../../../tests/test_filters.cpp#L2209) (2209) | T21 | Manifest IDs: `align_current_raster_to_mesh_by_mutual_information`. | Move intact |
| [`alignRasterByMutualInformationOnARealScan`](../../../tests/test_filters.cpp#L2265) (2265) | T21 | Manifest IDs: `align_current_raster_to_mesh_by_mutual_information`. | Move intact |
| [`alignRastersGloballyByMutualInformation`](../../../tests/test_filters.cpp#L2312) (2312) | T21 | Manifest IDs: `align_visible_rasters_globally_by_mutual_information`. | Move intact |
| [`alignRasterByMutualInformationWithPointPairs`](../../../tests/test_filters.cpp#L2373) (2373) | T21 | Manifest IDs: `align_current_raster_to_mesh_by_mutual_information`. | Move intact |
| [`alignRasterByCorrespondencesRefitsAColmapCamera`](../../../tests/test_filters.cpp#L2423) (2423) | T21 | Manifest IDs: `align_current_raster_to_mesh_by_point_correspondences`. | Move intact |
| [`visibleOnlySelectionCastsParallelRaysInAnOrthographicView`](../../../tests/test_filters.cpp#L2485) (2485) | T42 | Manifest IDs: `select_by_screen_rectangle`. | Move intact |
| [`screenSelectionFollowsTheLayerMatrix`](../../../tests/test_filters.cpp#L2547) (2547) | T42 | Manifest IDs: `select_by_screen_polygon`, `select_by_screen_rectangle`. | Move intact |
| [`visibleOnlySelectionLooksThroughTheLayerMatrix`](../../../tests/test_filters.cpp#L2616) (2616) | T42 | Manifest IDs: `select_by_screen_rectangle`. | Move intact |
| [`polygonSelectionTakesWhatTheLassoEncloses`](../../../tests/test_filters.cpp#L2679) (2679) | T42 | Manifest IDs: `select_by_screen_polygon`. | Move intact |
| [`filterParameterValidation`](../../../tests/test_filters.cpp#L2744) (2744) | T14 | Manifest IDs: `create_isosurface_from_perlin_noise`, `measure_mesh_summary`, `normalize_reference_frame`. | Move intact |
| [`meshFixRepairsOpenCube`](../../../tests/test_filters.cpp#L2807) (2807) | T36 | Manifest IDs: `repair_watertight_mesh_meshfix`. | Move intact |
| [`qslimSimplifiesCube`](../../../tests/test_filters.cpp#L2843) (2843) | T39 | Manifest IDs: `simplify_by_quadric_edge_collapse_qslim`. | Move intact |
| [`instantMeshesRemeshesCube`](../../../tests/test_filters.cpp#L2882) (2882) | T17 | Asserts Instant Meshes output and then executes meshing 4–8 subdivision; keep whole workflow. | Move intact |
| [`catmullClarkSubdividesCube`](../../../tests/test_filters.cpp#L2929) (2929) | T37 | Manifest IDs: `subdivide_by_catmull_clark`. | Move intact |
| [`dooSabinHonoursItsIterations`](../../../tests/test_filters.cpp#L2952) (2952) | T37 | Manifest IDs: `subdivide_by_doo_sabin`. | Move intact |
| [`rasterProjectionSkipsTheDepthTestWhenAsked`](../../../tests/test_filters.cpp#L3000) (3000) | T24 | Manifest IDs: `transfer_color_from_current_raster_to_vertex`. | Move intact |
| [`curvatureDirectionsRemoveUnreferencedVerticesOnlyWhenAsked`](../../../tests/test_filters.cpp#L3042) (3042) | T37 | Manifest IDs: `compute_principal_curvature_directions_vcglib`. | Move intact |
| [`poissonReadsTheLayerAndLeavesItAlone`](../../../tests/test_filters.cpp#L3074) (3074) | T41 | Manifest IDs: `reconstruct_surface_by_screened_poisson`. | Move intact |
| [`polygonFaceCountCacheTracksFilterChanges`](../../../tests/test_filters.cpp#L3141) (3141) | T37 | Manifest IDs: `convert_to_pure_triangles`, `convert_to_quads_by_triangle_pairing`. | Move intact |
| [`triangleSubdivisionDropsThePolygonStructure`](../../../tests/test_filters.cpp#L3181) (3181) | T37 | Manifest IDs: `subdivide_by_loop`, `subdivide_by_midpoint`. | Move intact |
| [`isolatedFoldRepairPreservesFlagsAndConverges`](../../../tests/test_filters.cpp#L3211) (3211) | T23 | Manifest IDs: `remove_isolated_folded_faces_by_edge_flip`. | Move intact |
| [`isolatedFoldRepairRejectsUnsupportedMeshes`](../../../tests/test_filters.cpp#L3249) (3249) | T23 | Manifest IDs: `remove_isolated_folded_faces_by_edge_flip`. | Move intact |
| [`vertexDisplacementFiltersRunOnCube`](../../../tests/test_filters.cpp#L3305) (3305) | T50 | Manifest IDs: `displace_vertices_by_fractal_brownian_motion`, `displace_vertices_by_heterogeneous_multifractal_noise`, `displace_vertices_by_hybrid_multifractal_noise`; 3 further IDs in body. | Move intact |
| [`sphericalCapPointCreationIsAreaUniform`](../../../tests/test_filters.cpp#L3377) (3377) | T26 | Manifest IDs: `create_points_on_spherical_cap`. | Move intact |
| [`splitConnectedComponentsAfterDuplicateVertexRemoval`](../../../tests/test_filters.cpp#L3414) (3414) | T17 | Duplicate removal followed by connected-component splitting. | Move intact |
| [`splitIntoComponentsHandlesEdgesAndLeavesSelectionAlone`](../../../tests/test_filters.cpp#L3466) (3466) | T34 | Manifest IDs: `split_into_connected_components`. | Move intact |
| [`hausdorffRunsOnTransientMeshCopies`](../../../tests/test_filters.cpp#L3537) (3537) | T40 | Manifest IDs: `measure_hausdorff_distance`. | Move intact |
| [`cgalAlphaWrapRunsWhenAvailable`](../../../tests/test_filters.cpp#L3589) (3589) | T22 | Manifest IDs: `reconstruct_surface_by_alpha_wrapping`. | Move intact |
| [`cgalAlphaWrapAcceptsPointClouds`](../../../tests/test_filters.cpp#L3626) (3626) | T22 | Manifest IDs: `reconstruct_surface_by_alpha_wrapping`. | Move intact |
| [`convexHullOfIcosahedronIsTheIcosahedron`](../../../tests/test_filters.cpp#L3669) (3669) | T26 | Manifest IDs: `create_convex_hull`, `create_icosahedron`. | Move intact |
| [`selectVisibleVerticesSelectsNearSideOnly`](../../../tests/test_filters.cpp#L3708) (3708) | T42 | Manifest IDs: `select_visible_vertices`. | Move intact |
| [`selectVisibleVerticesRejectsEnclosedViewpoint`](../../../tests/test_filters.cpp#L3752) (3752) | T42 | Manifest IDs: `select_visible_vertices`. | Move intact |
| [`selectCoplanarFacesGrowsToThePlaneOfTheSelection`](../../../tests/test_filters.cpp#L3784) (3784) | T42 | Manifest IDs: `select_coplanar_faces`. | Move intact |
| [`selectCoplanarFacesRefusesSelectionsOffOnePlane`](../../../tests/test_filters.cpp#L3832) (3832) | T42 | Manifest IDs: `select_coplanar_faces`. | Move intact |
| [`selectCoplanarFacesCanStayConnectedToTheSelection`](../../../tests/test_filters.cpp#L3864) (3864) | T42 | Manifest IDs: `select_coplanar_faces`. | Move intact |
| [`alphaShapeConvergesToConvexHull`](../../../tests/test_filters.cpp#L3913) (3913) | T22 | Manifest IDs: `reconstruct_surface_by_alpha_shape`. | Move intact |
| [`alphaShapeHandlesALargePointSet`](../../../tests/test_filters.cpp#L3956) (3956) | T22 | Manifest IDs: `reconstruct_surface_by_alpha_shape`. | Move intact |
| [`voronoiFilteringReconstructsASphere`](../../../tests/test_filters.cpp#L4004) (4004) | T22 | Manifest IDs: `reconstruct_surface_by_voronoi_filtering`. | Move intact |
| [`advancingFrontReconstructsASphere`](../../../tests/test_filters.cpp#L4046) (4046) | T22 | Manifest IDs: `reconstruct_surface_by_advancing_front`. | Move intact |
| [`scaleSpaceReconstructsASphere`](../../../tests/test_filters.cpp#L4094) (4094) | T22 | Manifest IDs: `reconstruct_surface_by_scale_space`. | Move intact |
| [`orientNormalsFlipsInvertedNormals`](../../../tests/test_filters.cpp#L4146) (4146) | T22 | Manifest IDs: `orient_point_cloud_normals`. | Move intact |
| [`cgalPoissonReconstructsASphere`](../../../tests/test_filters.cpp#L4209) (4209) | T22 | Manifest IDs: `reconstruct_surface_by_poisson_cgal`. | Move intact |
| [`kineticReconstructsABox`](../../../tests/test_filters.cpp#L4262) (4262) | T22 | Manifest IDs: `reconstruct_surface_by_kinetic_partition`. | Move intact |
| [`trueFormAlignmentRecoversAKnownTransform`](../../../tests/test_filters.cpp#L4321) (4321) | T48 | Manifest IDs: `align_layer_to_reference_by_bounding_box_trueform`, `align_layer_to_reference_by_corresponding_points_trueform`, `align_layer_to_reference_by_icp_trueform`. | Move intact |
| [`trueFormBooleansAgreeWithVolume`](../../../tests/test_filters.cpp#L4421) (4421) | T48 | Manifest IDs: `extract_outer_shell_trueform`, `mesh_difference_trueform`, `mesh_intersection_trueform`; 2 further IDs in body. | Move intact |
| [`geogramBooleansAgreeWithVolume`](../../../tests/test_filters.cpp#L4492) (4492) | T30 | Manifest IDs: `mesh_difference_geogram`, `mesh_intersection_geogram`, `mesh_symmetric_difference_geogram`; 1 further IDs in body. | Move intact |
| [`geogramAbfBeatsLscmOnAngleDistortion`](../../../tests/test_filters.cpp#L4614) (4614) | T30 | Manifest IDs: `parametrize_by_angle_based_flattening_geogram`, `parametrize_by_least_squares_conformal_maps_geogram`. | Move intact |
| [`geogramAtlasPacksChartsIntoUnitSquare`](../../../tests/test_filters.cpp#L4674) (4674) | T30 | Manifest IDs: `parametrize_by_atlas_geogram`. | Move intact |
| [`geogramSegmentationWritesScalarNotColor`](../../../tests/test_filters.cpp#L4728) (4728) | T30 | Manifest IDs: `compute_chart_segmentation_geogram`. | Move intact |
| [`geogramCvtRemeshHitsTargetAndImprovesTriangles`](../../../tests/test_filters.cpp#L4822) (4822) | T30 | Manifest IDs: `remesh_by_centroidal_voronoi_tessellation_geogram`. | Move intact |
| [`geogramAnisotropicRemeshElongatesTriangles`](../../../tests/test_filters.cpp#L4864) (4864) | T30 | Manifest IDs: `remesh_by_centroidal_voronoi_tessellation_geogram`. | Move intact |
| [`geogramSpectralPathsResolveArpack`](../../../tests/test_filters.cpp#L4908) (4908) | T30 | Manifest IDs: `compute_chart_segmentation_geogram`, `parametrize_by_least_squares_conformal_maps_geogram`, `parametrize_by_spectral_conformal_maps_geogram`. | Move intact |
| [`geogramBooleanTransfersAttributes`](../../../tests/test_filters.cpp#L4980) (4980) | T30 | Manifest IDs: `mesh_union_geogram`. | Move intact |
| [`open3dPointCloudPipelineIsCoherent`](../../../tests/test_filters.cpp#L5049) (5049) | T38 | Manifest IDs: `compute_point_cloud_normals_open3d`, `reconstruct_surface_by_ball_pivoting_open3d`, `sample_point_cloud_by_voxel_grid_open3d`; 1 further IDs in body. | Move intact |
| [`open3dIcpRecoversAKnownTransform`](../../../tests/test_filters.cpp#L5170) (5170) | T38 | Manifest IDs: `align_layer_to_reference_by_point_to_plane_icp_open3d`, `compute_point_cloud_normals_open3d`. | Move intact |
| [`open3dGlobalAlignmentDistributesErrorAcrossLayers`](../../../tests/test_filters.cpp#L5274) (5274) | T38 | Manifest IDs: `align_meshes_globally_open3d`, `compute_point_cloud_normals_open3d`. | Move intact |
| [`open3dGlobalInitializersRecoverACoarsePose`](../../../tests/test_filters.cpp#L5369) (5369) | T38 | Manifest IDs: `align_layer_to_reference_by_fast_global_registration_open3d`, `align_layer_to_reference_by_ransac_feature_matching_open3d`, `compute_point_cloud_normals_open3d`. | Move intact |
| [`open3dGlobalAlignmentNeedsNoPriorPlacement`](../../../tests/test_filters.cpp#L5457) (5457) | T38 | Manifest IDs: `align_meshes_globally_open3d`, `compute_point_cloud_normals_open3d`. | Move intact |
| [`open3dIcpReachesTheKnownFineAlignment`](../../../tests/test_filters.cpp#L5580) (5580) | T38 | Manifest IDs: `align_layer_to_reference_by_point_to_plane_icp_open3d`. | Move intact |
| [`open3dGlobalAlignmentOnRealRangeMaps`](../../../tests/test_filters.cpp#L5697) (5697) | T38 | Manifest IDs: `align_meshes_globally_open3d`. | Move intact |
| [`open3dSequentialInitialRegistrationFromRawScans`](../../../tests/test_filters.cpp#L5822) (5822) | T38 | Manifest IDs: `align_layer_to_reference_by_point_to_plane_icp_open3d`, `align_layer_to_reference_by_ransac_feature_matching_open3d`. | Move intact |
| [`open3dAlignMeshesSequentiallyRegistersRawRangeMaps`](../../../tests/test_filters.cpp#L5911) (5911) | T38 | Manifest IDs: `align_meshes_sequentially_open3d`. | Move intact |
| [`open3dAlignMeshesSequentiallyCanUseFastGlobalRegistration`](../../../tests/test_filters.cpp#L6035) (6035) | T38 | Manifest IDs: `align_meshes_sequentially_open3d`. | Move intact |
| [`open3dAlignMeshesSequentiallyReferenceModes`](../../../tests/test_filters.cpp#L6103) (6103) | T38 | Manifest IDs: `align_meshes_sequentially_open3d`. | Move intact |
| [`open3dAlignMeshesSequentiallyChecksThePairErrorAndTriesAgain`](../../../tests/test_filters.cpp#L6197) (6197) | T38 | Manifest IDs: `align_meshes_sequentially_open3d`. | Move intact |
| [`open3dAlignMeshesSequentiallyRestartsAfterAFailedPair`](../../../tests/test_filters.cpp#L6272) (6272) | T38 | Manifest IDs: `align_meshes_sequentially_open3d`. | Move intact |
| [`open3dAlignSetsByFeatureMatchingMovesTheWholeMovingSet`](../../../tests/test_filters.cpp#L6403) (6403) | T38 | Manifest IDs: `align_sets_by_fast_global_registration_open3d`, `align_sets_by_ransac_feature_matching_open3d`. | Move intact |
| [`open3dFastGlobalRegistrationCanUseAllVisibleLayersAsReference`](../../../tests/test_filters.cpp#L6543) (6543) | T38 | Manifest IDs: `align_layer_to_reference_by_fast_global_registration_open3d`. | Move intact |
| [`open3dFeatureMatchingCanEstimateItsQualityWithIcp`](../../../tests/test_filters.cpp#L6596) (6596) | T38 | Manifest IDs: `align_layer_to_reference_by_fast_global_registration_open3d`, `align_layer_to_reference_by_ransac_feature_matching_open3d`. | Move intact |
| [`open3dFeatureMatchingCanUseAllVisibleLayersAsReference`](../../../tests/test_filters.cpp#L6666) (6666) | T38 | Manifest IDs: `align_layer_to_reference_by_point_to_plane_icp_open3d`, `align_layer_to_reference_by_ransac_feature_matching_open3d`. | Move intact |
| [`open3dVoxelDownsamplingKeepsNormalsUnitLength`](../../../tests/test_filters.cpp#L6826) (6826) | T38 | Manifest IDs: `sample_point_cloud_by_voxel_grid_open3d`. | Move intact |
| [`textureConsolidationCameraMatchesShotProjection`](../../../tests/test_filters.cpp#L6857) (6857) | T44 | Calls texture_consolidation::toPinholeCamera and compares Shot projection. | Move intact |
| [`textureConsolidationBuildsTextureFromRasters`](../../../tests/test_filters.cpp#L6926) (6926) | T44 | xatlas supplies input UVs; assertions concern the consolidation helper result. | Move intact |
| [`textureSignalProcessingRepairsAndDilatesSeams`](../../../tests/test_filters.cpp#L7023) (7023) | T46 | Seam measurement is the oracle for TSP repair/dilation, not the subject. | Move intact |
| [`textureSignalProcessingSmoothsAndSharpens`](../../../tests/test_filters.cpp#L7104) (7104) | T46 | Seam measurement is the oracle for TSP smoothing/sharpening. | Move intact |
| [`textureSignalProcessingInpaintsTransfersAndRenormalizes`](../../../tests/test_filters.cpp#L7208) (7208) | T46 | Manifest IDs: `inpaint_texture_on_selected_faces`, `smooth_texture`, `transfer_texture_detail`. | Move intact |
| [`principalCurvatureDirectionsPerFaceAndTransfers`](../../../tests/test_filters.cpp#L7360) (7360) | T17 | Asserts TSP face directions and colorproc face/vertex transfers together. | Move intact |
| [`textureSignalProcessingDetailSizeIsTheCrossover`](../../../tests/test_filters.cpp#L7505) (7505) | T46 | Manifest IDs: `sharpen_texture`, `smooth_texture`. | Move intact |
| [`textureSignalProcessingGrowsReactionDiffusion`](../../../tests/test_filters.cpp#L7569) (7569) | T46 | Manifest IDs: `colorize_texture_by_reaction_diffusion`. | Move intact |
| [`pointInterpolantContoursAndTransfersAScalar`](../../../tests/test_filters.cpp#L7662) (7662) | T41 | Manifest IDs: `create_isosurface_from_vertex_scalar`, `transfer_vertex_scalar_by_smooth_interpolation`. | Move intact |
| [`adaptiveUnsharpMaskAmplifiesItsBand`](../../../tests/test_filters.cpp#L7741) (7741) | T49 | Manifest IDs: `sharpen_vertices_by_adaptive_unsharp_mask`. | Move intact |
| [`textureSignalProcessingTakesUvsAlignedWithTheTexels`](../../../tests/test_filters.cpp#L7811) (7811) | T46 | Manifest IDs: `colorize_texture_by_principal_directions_line_integral_convolution`, `smooth_texture`. | Move intact |
| [`filtersMakingTexturesAddOneOnEachRun`](../../../tests/test_filters.cpp#L7842) (7842) | T20 | Repeated texture creation across TSP and texture adapters. | Move intact |
| [`textureSignalProcessingDrawsStreaksOfTheLengthAsked`](../../../tests/test_filters.cpp#L7880) (7880) | T46 | Manifest IDs: `colorize_texture_by_principal_directions_line_integral_convolution`. | Move intact |
| [`textureSignalProcessingColorizesByPrincipalDirections`](../../../tests/test_filters.cpp#L7941) (7941) | T46 | Manifest IDs: `colorize_texture_by_principal_directions_line_integral_convolution`, `compute_principal_curvature_directions_per_face_texture_signal_processing`. | Move intact |
| [`trueFormCsgExpressionMatchesPairwiseBooleans`](../../../tests/test_filters.cpp#L8057) (8057) | T48 | Manifest IDs: `mesh_csg_expression_trueform`, `mesh_union_trueform`. | Move intact |
| [`trueFormCsgSheetsCutWithoutEnclosing`](../../../tests/test_filters.cpp#L8128) (8128) | T48 | Manifest IDs: `mesh_csg_expression_trueform`. | Move intact |
| [`trueFormSolidDomainsSplitTheEnclosedVolume`](../../../tests/test_filters.cpp#L8219) (8219) | T48 | Manifest IDs: `split_into_solid_domains_trueform`. | Move intact |
| [`trueFormComponentSplitSeparatesDisjointSurfaces`](../../../tests/test_filters.cpp#L8334) (8334) | T48 | Manifest IDs: `split_into_connected_components_trueform`. | Move intact |
| [`trueFormComponentConnectivityChoosesWhatJoins`](../../../tests/test_filters.cpp#L8401) (8401) | T48 | Manifest IDs: `split_into_connected_components_trueform`. | Move intact |
| [`trueFormCurveFamilyProducesPolylines`](../../../tests/test_filters.cpp#L8489) (8489) | T17 | Geodesic scalar preparation and multiple TrueForm curve consumers; keep workflow intact. | Move intact |
| [`newMeshFiltersReportTheirLayers`](../../../tests/test_filters.cpp#L8574) (8574) | T14 | Success/newMeshIndices contract swept over multiple producers. | Move intact |
| [`trueFormDistanceAndContainment`](../../../tests/test_filters.cpp#L8694) (8694) | T48 | Manifest IDs: `compute_signed_distance_to_mesh_trueform`, `measure_chamfer_distance_trueform`, `select_vertices_inside_mesh_trueform`. | Move intact |
| [`trueFormAttributeFiltersBehaveAsDocumented`](../../../tests/test_filters.cpp#L8795) (8795) | T48 | Manifest IDs: `compute_curvature_trueform`, `compute_normals_trueform`, `smooth_vertices_by_laplacian_trueform`; 1 further IDs in body. | Move intact |
| [`trueFormRemeshingChangesResolutionAsAsked`](../../../tests/test_filters.cpp#L8901) (8901) | T48 | Manifest IDs: `remesh_isotropically_trueform`, `simplify_by_decimation_trueform`, `simplify_by_error_bound_trueform`. | Move intact |
| [`trueFormOrientationAndEdgeSelection`](../../../tests/test_filters.cpp#L8993) (8993) | T48 | Manifest IDs: `orient_faces_consistently_trueform`, `orient_faces_outward_trueform`, `select_crease_edges_trueform`; 1 further IDs in body. | Move intact |
| [`trueFormRepairAndIsobands`](../../../tests/test_filters.cpp#L9122) (9122) | T17 | Combines geodesic scalars, TrueForm repair and isoband cutting; keep method intact. | Move intact |
| [`trueFormImproveTriangulationRaisesQuality`](../../../tests/test_filters.cpp#L9227) (9227) | T48 | Manifest IDs: `remesh_by_edge_flipping_trueform`. | Move intact |
| [`trueFormIsocontoursLandOnTheRequestedValues`](../../../tests/test_filters.cpp#L9301) (9301) | T48 | Manifest IDs: `create_polyline_from_scalar_isocontour_trueform`. | Move intact |
| [`trueFormIsobandCutSplitsOnlyAlongTheContours`](../../../tests/test_filters.cpp#L9407) (9407) | T48 | Manifest IDs: `cut_along_scalar_isocontour_trueform`. | Move intact |
| [`trueFormIntersectionCurveTracesTheCrossingLoop`](../../../tests/test_filters.cpp#L9446) (9446) | T48 | Manifest IDs: `create_polyline_from_mesh_intersection_trueform`. | Move intact |
| [`trueFormTubesSweepTheWholePolyline`](../../../tests/test_filters.cpp#L9497) (9497) | T48 | Manifest IDs: `create_tube_from_polyline_trueform`. | Move intact |
| [`trueFormSignedDistanceReportsExactMagnitudes`](../../../tests/test_filters.cpp#L9594) (9594) | T48 | Manifest IDs: `compute_signed_distance_to_mesh_trueform`. | Move intact |
| [`trueFormContainmentSelectionModesCompose`](../../../tests/test_filters.cpp#L9643) (9643) | T48 | Manifest IDs: `select_vertices_inside_mesh_trueform`. | Move intact |
| [`trueFormChamferDistanceMeasuresAKnownOffset`](../../../tests/test_filters.cpp#L9702) (9702) | T48 | Manifest IDs: `measure_chamfer_distance_trueform`. | Move intact |
| [`repairNonManifoldEdgesBySplittingVerticesSeparatesTheFins`](../../../tests/test_filters.cpp#L9743) (9743) | T23 | Manifest IDs: `repair_non_manifold_edges`. | Move intact |
| [`trueFormNonManifoldSelectionFindsTheSharedEdge`](../../../tests/test_filters.cpp#L9806) (9806) | T48 | Manifest IDs: `select_non_manifold_edges_trueform`. | Move intact |
| [`trueFormShellAndRepairOfOverlappingCubes`](../../../tests/test_filters.cpp#L9854) (9854) | T48 | Manifest IDs: `extract_outer_shell_trueform`, `repair_self_intersections_trueform`. | Move intact |
| [`voronoiAtlasHandlesCoarseMeshes`](../../../tests/test_filters.cpp#L9914) (9914) | T43 | Manifest IDs: `parametrize_by_voronoi_atlas_vcglib`. | Move intact |
| [`geodesicQualityFilterDoesNotBakeVertexColors`](../../../tests/test_filters.cpp#L9965) (9965) | T29 | Manifest IDs: `compute_geodesic_distance_from_border`. | Move intact |
| [`triOptimizeFiltersRunOnLoadedMesh`](../../../tests/test_filters.cpp#L9994) (9994) | T47 | Manifest IDs: `flip_edges_by_curvature`, `flip_edges_by_planarity`, `smooth_vertices_by_surface_preserving_laplacian_vcglib`. | Move intact |
| [`smoothFaceScalarAveragesAcrossEdges`](../../../tests/test_filters.cpp#L10043) (10043) | T49 | Manifest IDs: `smooth_face_scalar`. | Move intact |
| [`smoothEdgeScalarAveragesAcrossVertices`](../../../tests/test_filters.cpp#L10079) (10079) | T49 | Manifest IDs: `smooth_edge_scalar`. | Move intact |
| [`voronoiSurfaceSamplingRunsOnCube`](../../../tests/test_filters.cpp#L10107) (10107) | T51 | Manifest IDs: `sample_surface_by_voronoi_relaxation`. | Move intact |
| [`voronoiSurfaceSamplingCellsCloseAndFaceOutOnSharpCorners`](../../../tests/test_filters.cpp#L10165) (10165) | T51 | Manifest IDs: `sample_surface_by_voronoi_relaxation`. | Move intact |
| [`voronoiSurfaceSamplingPreprocessesACoarseMesh`](../../../tests/test_filters.cpp#L10258) (10258) | T51 | Manifest IDs: `sample_surface_by_voronoi_relaxation`. | Move intact |
| [`voronoiSurfaceSamplingVariesTheRadiusOnlyWhereTheScalarDoes`](../../../tests/test_filters.cpp#L10295) (10295) | T51 | Manifest IDs: `sample_surface_by_voronoi_relaxation`. | Move intact |
| [`voronoiSurfaceSamplingExtendsTheDelaunayTriangulationToTheBorder`](../../../tests/test_filters.cpp#L10318) (10318) | T51 | Manifest IDs: `sample_surface_by_voronoi_relaxation`. | Move intact |
| [`voronoiSurfaceSamplingKeepsOnlyTheSamplesWhenARegionIsNotADisk`](../../../tests/test_filters.cpp#L10388) (10388) | T51 | Manifest IDs: `sample_surface_by_voronoi_relaxation`. | Move intact |
| [`voronoiSolidWireframeRunsOnLoadedMesh`](../../../tests/test_filters.cpp#L10422) (10422) | T51 | Manifest IDs: `create_solid_wireframe`. | Move intact |
| [`icpBetweenPointCloudsUpdatesSourceTransform`](../../../tests/test_filters.cpp#L10465) (10465) | T31 | Manifest IDs: `align_layer_to_reference_by_icp_vcglib`. | Move intact |
| [`translateFilterMovesOnlyCurrentMesh`](../../../tests/test_filters.cpp#L10517) (10517) | T37 | Manifest IDs: `translate`. | Move intact |
| [`applyToAllVisibleLayersIsASingleUndoStep`](../../../tests/test_filters.cpp#L10590) (10590) | T14 | Document apply-to-visible batching must make one undo step. | Move intact |
| [`setUnitIsAScriptedUndoStep`](../../../tests/test_filters.cpp#L10635) (10635) | T34 | Manifest IDs: `set_unit`. | Move intact |
| [`scaleToKnownLengthReachesTheLengthInTheDocumentsUnit`](../../../tests/test_filters.cpp#L10672) (10672) | T37 | Manifest IDs: `scale_to_known_length`. | Move intact |
| [`scaleToKnownLengthKeepsTheRastersRegistered`](../../../tests/test_filters.cpp#L10712) (10712) | T37 | Manifest IDs: `scale_to_known_length`. | Move intact |
| [`cameraFiltersMoveTheCamerasWithTheMeshes`](../../../tests/test_filters.cpp#L10751) (10751) | T17 | Asserts camera and mesh transforms stay registered across adapters. | Move intact |
| [`importImageToCurrentRasterKeepsTheCamera`](../../../tests/test_filters.cpp#L10798) (10798) | T34 | Manifest IDs: `import_image_to_current_raster`. | Move intact |
| [`applyToAllVisibleLayersDoesNotConsumeItsOwnOutput`](../../../tests/test_filters.cpp#L10899) (10899) | T14 | Batch iteration must not consume layers it just created. | Move intact |
| [`applyToAllVisibleLayersReportsSkippedLayers`](../../../tests/test_filters.cpp#L10925) (10925) | T14 | Batch execution reports incompatible layers it skipped. | Move intact |
| [`packTextureImagesCreatesGutteredAtlas`](../../../tests/test_filters.cpp#L10954) (10954) | T43 | Manifest IDs: `pack_texture_images`. | Move intact |
| [`setTextureUvGridTellsUAndVApart`](../../../tests/test_filters.cpp#L11037) (11037) | T43 | Manifest IDs: `set_dummy_texture`. | Move intact |
| [`setTextureAcceptsPerVertexTexCoords`](../../../tests/test_filters.cpp#L11075) (11075) | T43 | Manifest IDs: `set_dummy_texture`, `set_texture_from_file`. | Move intact |
| [`removeTexturesKeepsTheUvsUnlessAsked`](../../../tests/test_filters.cpp#L11134) (11134) | T43 | Manifest IDs: `remove_textures`, `set_dummy_texture`. | Move intact |
| [`removeTexturesCanTakeOne`](../../../tests/test_filters.cpp#L11176) (11176) | T43 | Manifest IDs: `remove_textures`. | Move intact |
| [`faceQualityFiltersAreSplit`](../../../tests/test_filters.cpp#L11268) (11268) | T25 | Manifest IDs: `compute_face_scalar_from_geometry`, `compute_uv_distortion`. | Move intact |
| [`texelDensityCountsTexelsPerUnit`](../../../tests/test_filters.cpp#L11353) (11353) | T25 | Manifest IDs: `compute_uv_distortion`. | Move intact |
| [`quasiConformalAndUvScalingTellShapeFromDensity`](../../../tests/test_filters.cpp#L11398) (11398) | T25 | Manifest IDs: `compute_uv_distortion`. | Move intact |
| [`measureReportsFaceDefectsOrientationAndBoundaryLength`](../../../tests/test_filters.cpp#L11510) (11510) | T35 | Manifest IDs: `measure_geometric_properties`, `measure_topological_properties`. | Move intact |
| [`measureUvMappingCountsIslandsEdgesAndDistortionInTexels`](../../../tests/test_filters.cpp#L11588) (11588) | T35 | Manifest IDs: `measure_uv_mapping`. | Move intact |
| [`textureFiltersWriteNoFile`](../../../tests/test_filters.cpp#L11677) (11677) | T43 | Manifest IDs: `convert_object_space_normal_map_to_tangent_space`, `rename_texture`, `transfer_color_from_vertex_to_texture`. | Move intact |
| [`closestPointTransfersWriteTheCurrentLayer`](../../../tests/test_filters.cpp#L11795) (11795) | T43 | Manifest IDs: `transfer_texture_color_from_another_layer_to_vertex`, `transfer_texture_from_another_layer`, `transfer_vertex_attributes_from_another_layer_to_texture`. | Move intact |
| [`faceScalarFromRastersMeasuresTheViews`](../../../tests/test_filters.cpp#L11875) (11875) | T17 | Asserts raster coverage scalar, scaling, UV resolution and registered-raster parametrization together. | Move intact |
| [`samplingTwoLayerFiltersWriteTheCurrentLayer`](../../../tests/test_filters.cpp#L12001) (12001) | T40 | Manifest IDs: `colorize_vertices_by_disk_distance`, `colorize_vertices_by_voronoi_regions`, `compute_distance_from_reference_mesh`. | Move intact |
| [`voronoiColoringKeepsColorsOnTheirVerticesPastAnUnreferencedOne`](../../../tests/test_filters.cpp#L12057) (12057) | T40 | Manifest IDs: `colorize_vertices_by_voronoi_regions`. | Move intact |
| [`foldedUvFacesAreFoundAgainstTheirIslandInBothUvKinds`](../../../tests/test_filters.cpp#L12102) (12102) | T17 | Compares selection with measurement of folded UV faces. | Move intact |
| [`aThinFoldedUvTriangleIsFoundWhereFloatArithmeticMissesIt`](../../../tests/test_filters.cpp#L12188) (12188) | T17 | Compares measurement and selection on a numerically thin UV triangle. | Move intact |
| [`measureUvMappingAgreesWithTexMetroOnARealAtlas`](../../../tests/test_filters.cpp#L12229) (12229) | T35 | Manifest IDs: `measure_uv_mapping`. | Move intact |
| [`measureTexelCoverageCountsAKnownLayoutExactly`](../../../tests/test_filters.cpp#L12303) (12303) | T35 | Manifest IDs: `measure_texel_coverage`. | Move intact |
| [`texelCoverageInBandsGivesTheCountsOfOnePass`](../../../tests/test_filters.cpp#L12393) (12393) | T04 | Calls vcg::tri::TexelCoverage directly; existing library regression retained here. | Move intact |
| [`measureUvMappingReportsOccupancyAndUvScaling`](../../../tests/test_filters.cpp#L12439) (12439) | T35 | Manifest IDs: `measure_uv_mapping`. | Move intact |
| [`measureTexelCoverageAgreesWithTheRasterPrototypeOnARealAtlas`](../../../tests/test_filters.cpp#L12484) (12484) | T35 | Manifest IDs: `measure_texel_coverage`, `measure_uv_mapping`. | Move intact |
| [`measureSeamDiscrepancyComparesTheColorsAcrossASeam`](../../../tests/test_filters.cpp#L12566) (12566) | T35 | Manifest IDs: `measure_texture_seam_discrepancy`. | Move intact |
| [`measureSeamDiscrepancyAgreesWithTexMetroOnARealAtlas`](../../../tests/test_filters.cpp#L12628) (12628) | T35 | Manifest IDs: `measure_texture_seam_discrepancy`. | Move intact |
| [`selectOverlappingUvFacesFindsTheFacesOnSharedTexels`](../../../tests/test_filters.cpp#L12677) (12677) | T42 | Manifest IDs: `select_overlapping_uv_faces`. | Move intact |
| [`selectOverlappingUvFacesFindsTheFacesAtIslandClashes`](../../../tests/test_filters.cpp#L12738) (12738) | T42 | Manifest IDs: `select_overlapping_uv_faces`. | Move intact |
| [`selectOverlappingUvFacesLeavesNothingOverwrittenOnceRemoved`](../../../tests/test_filters.cpp#L12771) (12771) | T17 | Select/remove overlaps then measure coverage; cross-plugin postcondition. | Move intact |
| [`seamPolylineCarriesTheDiscrepancyOfEachSeam`](../../../tests/test_filters.cpp#L12803) (12803) | T37 | Manifest IDs: `create_polyline_from_uv_seams`. | Move intact |
| [`seamPolylineAgreesWithTheMeasureOnARealAtlas`](../../../tests/test_filters.cpp#L12866) (12866) | T17 | Compares generated seam scalars with measured seam discrepancy. | Move intact |
| [`texmetroReportScriptNamesKeysThatTheFiltersReturn`](../../../tests/test_filters.cpp#L12902) (12902) | T19 | Reads docs/examples/texmetro_report.py and validates returned keys. | Move intact |
| [`libiglParametrizationFiltersRunWhenAvailable`](../../../tests/test_filters.cpp#L12948) (12948) | T32 | Manifest IDs: `parametrize_by_as_rigid_as_possible_libigl`, `parametrize_by_harmonic_map_libigl`, `parametrize_by_least_squares_conformal_maps_libigl`; 1 further IDs in body. | Move intact |
| [`libiglQuantityFiltersRunWhenAvailable`](../../../tests/test_filters.cpp#L13007) (13007) | T32 | Manifest IDs: `compute_exact_geodesic_distance_from_selection_libigl`, `compute_gaussian_curvature_libigl`, `compute_generalized_winding_number_libigl`; 3 further IDs in body. | Move intact |
| [`meshBooleanFiltersRunWhenAvailable`](../../../tests/test_filters.cpp#L13126) (13126) | T32 | Manifest IDs: `mesh_difference_libigl`, `mesh_intersection_libigl`, `mesh_symmetric_difference_libigl`; 1 further IDs in body. | Move intact |
| [`ambientOcclusionIsScaleInvariant`](../../../tests/test_filters.cpp#L13589) (13589) | T27 | Manifest IDs: `compute_mesh_ambient_occlusion`. | Move intact |
| [`ambientOcclusionSupportsPointCloudsAndDirectionalLighting`](../../../tests/test_filters.cpp#L13654) (13654) | T27 | Manifest IDs: `compute_point_cloud_ambient_occlusion`. | Move intact |
| [`randomSeedMakesSamplingReproducible`](../../../tests/test_filters.cpp#L13758) (13758) | T14 | Same explicit seed through Document must reproduce sampling. | Move intact |
| [`randomSeedZeroVariesBetweenRuns`](../../../tests/test_filters.cpp#L13776) (13776) | T14 | Zero-seed policy through Document must vary samples. | Move intact |
| [`randomSeedControlsExpressionRnd`](../../../tests/test_filters.cpp#L13789) (13789) | T28 | Manifest IDs: `compute_vertex_scalar_by_expression`. | Move intact |
| [`randomizedFiltersDeclareARandomSeed`](../../../tests/test_filters.cpp#L13830) (13830) | T15 | Checks descriptor randomSeed declarations without running filters. | Join descriptor tier; preserve assertions |
| [`capFiltersAgreeOnTheHalfAngleConvention`](../../../tests/test_filters.cpp#L13901) (13901) | T26 | Manifest IDs: `create_points_on_spherical_cap`, `create_sphere_cap`. | Move intact |
| [`elementSamplingEmitsOneSamplePerElement`](../../../tests/test_filters.cpp#L13969) (13969) | T40 | Manifest IDs: `sample_mesh_elements`. | Move intact |
| [`normalizeReferenceFrameIsOrientationInvariant`](../../../tests/test_filters.cpp#L14100) (14100) | T37 | Manifest IDs: `normalize_reference_frame`, `scale`. | Move intact |
| [`normalizeReferenceFrameControlsAreIndependent`](../../../tests/test_filters.cpp#L14165) (14165) | T37 | Manifest IDs: `normalize_reference_frame`, `scale`. | Move intact |
| [`bboxCentrePivotIsWorldSpace`](../../../tests/test_filters.cpp#L14253) (14253) | T37 | Manifest IDs: `rotate`, `scale`. | Move intact |
| [`unfrozenTransformFilterKeepsTheMatrix`](../../../tests/test_filters.cpp#L14324) (14324) | T37 | Manifest IDs: `translate`. | Move intact |
| [`displayNamesLeadWithALexiconVerb`](../../../tests/test_filters.cpp#L14374) (14374) | T15 | Parses vocabulary and checks descriptor names; reconcile overlap with existing descriptor checks. | Join descriptor tier; preserve assertions |
| [`structuredReferencesRenderCitations`](../../../tests/test_filters.cpp#L14489) (14489) | T15 | Checks references and citation/BibTeX rendering; no geometry run. | Join descriptor tier; preserve assertions |
| [`toolIconsResolveFromResources`](../../../tests/test_filters.cpp#L14626) (14626) | T59 | Scans source icon references against the app CMake resource block. | Move intact |
| [`layerFiltersRunFromTheContextMenuAreTheParameterlessOnes`](../../../tests/test_filters.cpp#L14696) (14696) | T15 | Checks descriptor-only category/parameter contract for immediate context-menu actions. | Join descriptor tier; preserve assertions |
| [`abstractDomainIsBuiltAndAttachedToTheLayer`](../../../tests/test_filters.cpp#L14729) (14729) | T33 | Manifest IDs: `parametrize_by_abstract_domain`. | Move intact |
| [`abstractDomainMeasureReportsItsStructureAndCatchesABrokenOne`](../../../tests/test_filters.cpp#L14762) (14762) | T33 | Manifest IDs: `measure_abstract_domain`, `parametrize_by_abstract_domain`. | Move intact |
| [`atlasedMeshPacksOneUvSpaceForEveryChartShape`](../../../tests/test_filters.cpp#L14832) (14832) | T33 | Manifest IDs: `create_atlased_mesh_from_abstract_domain`, `parametrize_by_abstract_domain`. | Move intact |
| [`islandMergeSurvivesATextureItCannotDecode`](../../../tests/test_filters.cpp#L14950) (14950) | T45 | Trivial UV creation prepares input; assertions concern island merge refusal. | Move intact |
| [`islandMergeCanTakeItsIslandsFromTheSelection`](../../../tests/test_filters.cpp#L15039) (15039) | T45 | Trivial UV creation prepares input; assertions concern island selection. | Move intact |
| [`isocontourEdgesCarryTheirContourValue`](../../../tests/test_filters.cpp#L15127) (15127) | T48 | Sphere and expression scalar prepare input; asserts TrueForm contour edge scalar. | Move intact |
| [`triOptimizeLeavesTheSelectionAsItFoundIt`](../../../tests/test_filters.cpp#L15208) (15208) | T47 | Manifest IDs: `flip_edges_by_curvature`, `flip_edges_by_planarity`, `smooth_vertices_by_surface_preserving_laplacian_vcglib`. | Move intact |
| [`rotateToFittedPlaneUsesSelectionWithoutChangingIt`](../../../tests/test_filters.cpp#L15252) (15252) | T37 | Manifest IDs: `rotate_to_fitted_plane`. | Move intact |
| [`rotateToFittedPlaneOrientsTheAverageNormal`](../../../tests/test_filters.cpp#L15367) (15367) | T37 | Manifest IDs: `rotate_to_fitted_plane`. | Move intact |
| [`rotateToFittedPlaneMovesTheSelectionToTheOrigin`](../../../tests/test_filters.cpp#L15398) (15398) | T37 | Manifest IDs: `rotate_to_fitted_plane`. | Move intact |
| [`colorAndScalarFiltersUndo`](../../../tests/test_filters.cpp#L15439) (15439) | T13 | Asserts color/scalar edits survive undo/redo with correct snapshot state. | Move intact |
| [`selectionToolShortcutsActOnTheKindOfElementBeingPicked`](../../../tests/test_filters.cpp#L15541) (15541) | T61 | Calls SelectionShortcuts helpers with Document and Qt key modifiers. | Move intact |
| [`dilateAndErodeCanWorkOnOneKindOfSelection`](../../../tests/test_filters.cpp#L15688) (15688) | T42 | Manifest IDs: `dilate_selection`, `erode_selection`. | Move intact |
| [`incrementalSelectionPreservesEdges`](../../../tests/test_filters.cpp#L15817) (15817) | T28 | Manifest IDs: `select_edges_by_expression`. | Move intact |
| [`documentedExpressionExamplesRun`](../../../tests/test_filters.cpp#L15867) (15867) | T28 | Manifest IDs: `compute_edge_color_by_expression`, `compute_face_color_by_expression`, `compute_face_normals_by_expression`; 10 further IDs in body. | Move intact |
| [`expressionsReadCustomAttributesAsTheirOwnType`](../../../tests/test_filters.cpp#L16198) (16198) | T28 | Manifest IDs: `compute_face_scalar_by_expression`, `compute_vertex_scalar_by_expression`, `define_custom_face_scalar_attribute`; 1 further IDs in body. | Move intact |
| [`edgeExpressionsSelectColorAndScaleAPolyline`](../../../tests/test_filters.cpp#L16299) (16299) | T17 | Checks expression edge selection/scalar/color and colorproc scalar visualization. | Move intact |
| [`polylineComponentsColorsAndEdgeAttributes`](../../../tests/test_filters.cpp#L16427) (16427) | T17 | Checks custom edge attributes, component colors and edge-to-vertex color transfer. | Move intact |
| [`edgeExpressionsMeasureAlongChains`](../../../tests/test_filters.cpp#L16522) (16522) | T28 | Manifest IDs: `compute_edge_scalar_by_expression`. | Move intact |
| [`selectAllNoneAndInvertCoverPolylineEdges`](../../../tests/test_filters.cpp#L16584) (16584) | T42 | Manifest IDs: `invert_selection`, `select_all`, `select_none`. | Move intact |
| [`screenSelectionTakesEdgesByTheirMidpoint`](../../../tests/test_filters.cpp#L16639) (16639) | T42 | Manifest IDs: `remove_selected_edges`, `select_by_screen_rectangle`. | Move intact |
| [`screenSelectionTouchingTakesWhatTheRegionGrazes`](../../../tests/test_filters.cpp#L16781) (16781) | T42 | Manifest IDs: `select_by_screen_polygon`, `select_by_screen_rectangle`. | Move intact |
| [`expressionsReadIntegerAttributes`](../../../tests/test_filters.cpp#L16903) (16903) | T28 | Manifest IDs: `select_faces_by_expression`, `select_vertices_by_expression`. | Move intact |
| [`preparedAdjacencyIsReleasedAfterTheFilter`](../../../tests/test_filters.cpp#L16941) (16941) | T14 | Document preparation releases algorithm-only adjacency. | Move intact |
| [`preparationSurvivesAFilterRemovingItsLayer`](../../../tests/test_filters.cpp#L16963) (16963) | T14 | Document preparation cleanup survives removal of the layer being prepared. | Move intact |
| [`reebGraphOfATorusHasOneCycle`](../../../tests/test_filters.cpp#L17004) (17004) | T37 | Manifest IDs: `create_reeb_graph_from_vertex_scalar`. | Move intact |
| [`torusHasOneHandleAndOneTunnelLoop`](../../../tests/test_filters.cpp#L17033) (17033) | T37 | Manifest IDs: `create_handle_and_tunnel_loops`. | Move intact |
| [`cutAlongSelectedEdgesDuplicatesOnlyWhatTheCutNeeds`](../../../tests/test_filters.cpp#L17104) (17104) | T37 | Manifest IDs: `cut_along_selected_edges`. | Move intact |
| [`cutAlongSelectedEdgesMatchesCutAlongCreaseEdges`](../../../tests/test_filters.cpp#L17147) (17147) | T17 | Compares selected-edge cutting with crease-edge cutting/selection. | Move intact |
| [`embedPolylineThenCutSplitsTheSurface`](../../../tests/test_filters.cpp#L17205) (17205) | T37 | Manifest IDs: `cut_along_selected_edges`, `embed_polyline_in_surface`. | Move intact |
| [`embedPolylineRefusesWhatItCannotEmbed`](../../../tests/test_filters.cpp#L17236) (17236) | T37 | Manifest IDs: `embed_polyline_in_surface`. | Move intact |
| [`signedDistanceTransferBakesABump`](../../../tests/test_filters.cpp#L17285) (17285) | T43 | Manifest IDs: `transfer_vertex_attributes_from_another_layer_to_texture`. | Move intact |
| [`vertexTransferAlongTheNormalKeepsVerticesAbove`](../../../tests/test_filters.cpp#L17348) (17348) | T40 | Manifest IDs: `transfer_vertex_attributes_from_another_layer`. | Move intact |
| [`localFlatteningUnrollsACylinderIsometrically`](../../../tests/test_filters.cpp#L17391) (17391) | T43 | Manifest IDs: `parametrize_surface_along_polyline_local_flattening`. | Move intact |
| [`smoothPolylineOnSurfaceStaysOnItAndShortens`](../../../tests/test_filters.cpp#L17486) (17486) | T37 | Manifest IDs: `smooth_polyline_on_surface`. | Move intact |
| [`smoothPolylineOnCylinderKeepsTheHelixWinding`](../../../tests/test_filters.cpp#L17543) (17543) | T37 | Manifest IDs: `smooth_polyline_on_surface`. | Move intact |
| [`smoothPolylineWithoutControlPointsFindsTheClosedGeodesic`](../../../tests/test_filters.cpp#L17592) (17592) | T37 | Manifest IDs: `smooth_polyline_on_surface`. | Move intact |
| [`cutGraphThenEmbedThenCutGivesADisk`](../../../tests/test_filters.cpp#L17665) (17665) | T37 | Manifest IDs: `create_polyline_from_cut_graph`, `cut_along_selected_edges`, `embed_polyline_in_surface`; 1 further IDs in body. | Move intact |
| [`geodesicPathFollowsMeshEdgesBetweenTwoPoints`](../../../tests/test_filters.cpp#L17713) (17713) | T29 | Manifest IDs: `create_polyline_from_geodesic_path`. | Move intact |
| [`derivedLayersKeepTheSourceLayerMatrix`](../../../tests/test_filters.cpp#L17753) (17753) | T14 | Checks source transform propagation across unrelated layer producers. | Move intact |
| [`measureFiltersReportPolylines`](../../../tests/test_filters.cpp#L17813) (17813) | T35 | Meshing creates the polyline fixture; geometric/topological report is the subject. | Move intact |
| [`handleAndTunnelLoopsEmbeddedThenCutGiveADisk`](../../../tests/test_filters.cpp#L17886) (17886) | T37 | Manifest IDs: `create_handle_and_tunnel_loops`, `cut_along_selected_edges`, `embed_polyline_in_surface`. | Move intact |
| [`embeddingStraightCurvesWithAllVerticesLeavesNoInvertedFace`](../../../tests/test_filters.cpp#L17935) (17935) | T37 | Manifest IDs: `embed_polyline_in_surface`. | Move intact |
| [`planeCapsAreRefinedToTheMinimumAngle`](../../../tests/test_filters.cpp#L17987) (17987) | T37 | Manifest IDs: `create_polyline_from_planar_section`, `trim_surface_by_plane`. | Move intact |
| [`handleLoopsLocalMinimaFindEveryNeck`](../../../tests/test_filters.cpp#L18066) (18066) | T37 | Manifest IDs: `create_handle_and_tunnel_loops`. | Move intact |
| [`surfaceFromPolylineLoopSpansIt`](../../../tests/test_filters.cpp#L18113) (18113) | T37 | Manifest IDs: `create_handle_and_tunnel_loops`, `create_surface_from_polyline_loop_hrbf`. | Move intact |
| [`cutGraphIsReproducibleAndRefusesWhatItCannotCut`](../../../tests/test_filters.cpp#L18213) (18213) | T37 | Manifest IDs: `create_polyline_from_cut_graph`. | Move intact |
| [`createdCylinderHonoursRadiusHeightAndAxis`](../../../tests/test_filters.cpp#L18249) (18249) | T26 | Manifest IDs: `create_cylinder`. | Move intact |
| [`stateJsonAcceptsBothNameSpellings`](../../../tests/test_filters.cpp#L18299) (18299) | T42 | Manifest IDs: `select_by_screen_rectangle`. | Move intact |
| [`countHolesIsDefinedWhereverTheBoundaryIsClean`](../../../tests/test_filters.cpp#L18342) (18342) | T04 | Calls vcg::tri::Clean<VCGMesh>::CountHoles under VCGMeshFFAdjScope; no plugin runs. | Move intact |
| [`libraryExceptionFailsTheRunInsteadOfAborting`](../../../tests/test_filters.cpp#L18409) (18409) | T14 | Registers ThrowingPlugin, checks exception boundary and real seam-filter refusal. | Move intact |
| [`rubberBandExpandsToComponentsAndUvIslands`](../../../tests/test_filters.cpp#L18442) (18442) | T42 | Manifest IDs: `select_all`, `select_by_screen_rectangle`. | Move intact |
| [`setMatrixComposesOnTheLeftOfTheLayerTransform`](../../../tests/test_filters.cpp#L18593) (18593) | T37 | Manifest IDs: `set_matrix_from_values_or_layer`. | Move intact |
| [`setMatrixReplacesTheLayerMatrixUnlessComposing`](../../../tests/test_filters.cpp#L18629) (18629) | T37 | Manifest IDs: `set_matrix_from_values_or_layer`. | Move intact |
| [`transformResultAssignsOrBakesTheFilterMatrix`](../../../tests/test_filters.cpp#L18656) (18656) | T14 | Shared transformResult assign/bake policy exercised with rotate/freeze witnesses. | Move intact |
| [`alignmentBakesOnlyTheLayerItMoved`](../../../tests/test_filters.cpp#L18709) (18709) | T31 | Manifest IDs: `align_layer_to_reference_by_icp_vcglib`. | Move intact |
| [`cameraTransformsMoveVisibleLayersOnce`](../../../tests/test_filters.cpp#L18797) (18797) | T21 | Manifest IDs: `translate_cameras`. | Move intact |
| [`hardcodedFilterKeysInTheUiStillResolve`](../../../tests/test_filters.cpp#L18856) (18856) | T59 | Scans src UI filter keys and resolves them against registry. | Move intact |
| [`bothBallPivotingsInterpolateTheirInputPoints`](../../../tests/test_filters.cpp#L18893) (18893) | T17 | Compares vcglib and Gruber ball-pivoting interpolation contracts. | Move intact |
| [`ballPivotingRebuildsAfterDeletingTheInitialFaces`](../../../tests/test_filters.cpp#L18943) (18943) | T23 | Manifest IDs: `reconstruct_surface_by_ball_pivoting_vcglib`. | Move intact |
| [`abstractDomainIndexesRegionsOnFaces`](../../../tests/test_filters.cpp#L18960) (18960) | T33 | Manifest IDs: `parametrize_by_abstract_domain`. | Move intact |
| [`abstractDomainConsumersRunAndRefuseWithoutIt`](../../../tests/test_filters.cpp#L19030) (19030) | T33 | Manifest IDs: `create_atlased_mesh_from_abstract_domain`, `parametrize_by_abstract_domain`, `remesh_by_abstract_domain`; 1 further IDs in body. | Move intact |
| [`abstractDomainRefusesAnOpenMesh`](../../../tests/test_filters.cpp#L19093) (19093) | T33 | Manifest IDs: `parametrize_by_abstract_domain`. | Move intact |
| [`selfIntersectionCurvesFindTheCrossing`](../../../tests/test_filters.cpp#L19122) (19122) | T48 | Manifest IDs: `create_polyline_from_self_intersections_trueform`. | Move intact |
| [`packUvChartsSurvivesAnyRotationCount`](../../../tests/test_filters.cpp#L19161) (19161) | T45 | Trivial UVs prepare input; packing rotation-count handling is defragmentation-owned. | Move intact |
| [`parametrizationFiltersCarryTheirTextures`](../../../tests/test_filters.cpp#L19266) (19266) | T20 | Checks texture carriage across xatlas and trivial parametrization. | Move intact |
| [`bakingKeepsTheMaterialsOtherMaps`](../../../tests/test_filters.cpp#L19318) (19318) | T43 | Manifest IDs: `transfer_color_from_vertex_to_texture`. | Move intact |
| [`projectingRastersRefusesSeveralTextures`](../../../tests/test_filters.cpp#L19349) (19349) | T24 | Manifest IDs: `transfer_color_from_visible_rasters_to_texture`. | Move intact |
| [`transferBySameFacesCarriesEveryMap`](../../../tests/test_filters.cpp#L19372) (19372) | T43 | Manifest IDs: `parametrize_by_trivial_per_triangle_layout`, `transfer_texture_from_another_layer`. | Move intact |
| [`tangentNormalConversionKeepsItsConvention`](../../../tests/test_filters.cpp#L19408) (19408) | T43 | Manifest IDs: `convert_object_space_normal_map_to_tangent_space`. | Move intact |
| [`packUvChartsWorksWithoutATexture`](../../../tests/test_filters.cpp#L19443) (19443) | T20 | Runs several defragmentation packers and texture-only primitives without textures. | Move intact |
| [`atlasFiltersLeaveUntexturedFacesAlone`](../../../tests/test_filters.cpp#L19527) (19527) | T20 | Checks trimmed untextured faces survive packing/defragmentation. | Move intact |
| [`textureFiltersLeaveUntexturedFacesOut`](../../../tests/test_filters.cpp#L19597) (19597) | T20 | Checks untextured faces through measurement, seams, packing, expression and simplification. | Move intact |
| [`packUvChartsRunsEveryAlgorithm`](../../../tests/test_filters.cpp#L19697) (19697) | T45 | Trivial UV setup; iterates pack_uv_charts_vcglib algorithm choices. | Move intact |
| [`textureIslandMergeCanSkipResampling`](../../../tests/test_filters.cpp#L19769) (19769) | T45 | Trivial UV setup; tests merge_texture_islands resampling toggle. | Move intact |
| [`voronoiAtlasKeepsSelectionAndColorAlone`](../../../tests/test_filters.cpp#L19842) (19842) | T43 | Manifest IDs: `parametrize_by_voronoi_atlas_vcglib`. | Move intact |
| [`quadPairingChoosesGoodDiagonals`](../../../tests/test_filters.cpp#L19896) (19896) | T37 | Manifest IDs: `convert_to_quads_by_triangle_pairing`. | Move intact |
| [`trueFormNonManifoldVertexSelectionFindsThePinch`](../../../tests/test_filters.cpp#L19975) (19975) | T48 | Manifest IDs: `select_non_manifold_edges_trueform`, `select_non_manifold_vertices_trueform`. | Move intact |
| [`trueFormMeshHealthReportsTheStructuralFacts`](../../../tests/test_filters.cpp#L20041) (20041) | T48 | Manifest IDs: `measure_mesh_health_trueform`. | Move intact |
| [`trueFormVertexSplitSeparatesTheFansItCan`](../../../tests/test_filters.cpp#L20113) (20113) | T48 | Manifest IDs: `select_non_manifold_vertices_trueform`, `split_non_manifold_vertices_trueform`. | Move intact |
| [`trueFormFaceQualityMeasuresTheEquilateralCase`](../../../tests/test_filters.cpp#L20182) (20182) | T48 | Manifest IDs: `compute_face_quality_trueform`. | Move intact |
| [`trueFormBoundaryRimsComeBackOnePerCurve`](../../../tests/test_filters.cpp#L20244) (20244) | T48 | Manifest IDs: `create_polyline_from_boundary_rims_trueform`. | Move intact |
| [`scopedFiltersConfineThemselvesToTheSelection_data`](../../../tests/test_filters.cpp#L20307) (20307) | T16 | Data factory enumerates selectionScope descriptors; moves with its consumer. | Move with consumer; retain generated rows |
| [`scopedFiltersConfineThemselvesToTheSelection`](../../../tests/test_filters.cpp#L20321) (20321) | T16 | Runs all declared selection scopes, snapshots outside selection and omitted/default parameters. | Move intact |
| [`trueFormMeshHealthTellsHolesFromFlaps`](../../../tests/test_filters.cpp#L20494) (20494) | T48 | Manifest IDs: `measure_mesh_health_trueform`. | Move intact |
| [`trueFormGeodesicDistanceIsStraightOnAPlane`](../../../tests/test_filters.cpp#L20524) (20524) | T48 | Manifest IDs: `compute_geodesic_distance_from_selection_trueform`. | Move intact |
| [`trueFormCloseHolesSealsInPlace`](../../../tests/test_filters.cpp#L20570) (20570) | T48 | Manifest IDs: `close_holes_trueform`, `measure_mesh_health_trueform`. | Move intact |
| [`removeSelectedVerticesTakesTheirEdges`](../../../tests/test_filters.cpp#L20657) (20657) | T42 | Manifest IDs: `remove_selected_vertices`. | Move intact |

## DocumentTests: current → target → evidence → verdict

Source links and line numbers refer to the fingerprinted baseline. Manifest
IDs shown are literal IDs in the method body; the catalog resolves ownership.
When a row has additional fixture/oracle calls, its boundary explanation takes
precedence over simply counting plugin references.

| Current method (source line) | Target | Measured calls / boundary evidence | Verdict |
|---|---|---|---|
| [`cameraShotProjectsThroughImageCenter`](../../../tests/test_document.cpp#L194) (194) | T02 | Calls `cameraType()`, `depth()`, `isValid()`, `project()`, `viewportPx()`. | Move intact |
| [`cameraShotUnprojectsImageCenter`](../../../tests/test_document.cpp#L207) (207) | T02 | Calls `isValid()`, `project()`, `unproject()`. | Move intact |
| [`cameraShotRenderMatricesMatchProjection`](../../../tests/test_document.cpp#L222) (222) | T02 | Calls `isValid()`, `project()`, `projectionMatrix()`, `viewMatrix()`. | Move intact |
| [`cameraShotRenderMatricesMatchProjectionOffCentreAndOrthographic`](../../../tests/test_document.cpp#L293) (293) | T02 | Calls `isValid()`, `project()`, `projectionMatrix()`, `viewMatrix()`. | Move intact |
| [`cameraShotRaysAndDirectionsFollowTheProjection`](../../../tests/test_document.cpp#L338) (338) | T02 | Calls `directionToCamera()`, `isOrthographic()`, `isValid()`, `project()`, `viewDirection()`. | Move intact |
| [`cameraShotReadsUnsupportedTypesAsPerspective`](../../../tests/test_document.cpp#L380) (380) | T02 | Calls CameraShot::fromVcgShot for ISOMETRIC/CAVALIERI and asserts perspective fallback. | Move intact |
| [`cameraFrustumRoundTripsThroughSetFrustum`](../../../tests/test_document.cpp#L389) (389) | T02 | Calls vcg::Camera<float>::SetFrustum/GetFrustum and compares all five returned values. | Move intact |
| [`logReplaceLastEntryOnCarriageReturn`](../../../tests/test_document.cpp#L402) (402) | T08 | Calls `logMessages()`, `writeLog()`. | Move intact |
| [`logEntriesCarryASeverityLevel`](../../../tests/test_document.cpp#L417) (417) | T08 | Calls `logMessages()`, `writeLog()`. | Move intact |
| [`logEntriesCarryATimestampOutsideTheMessage`](../../../tests/test_document.cpp#L445) (445) | T08 | Calls `logMessages()`, `writeLog()`. | Move intact |
| [`everyFilterRunReportsItsDuration`](../../../tests/test_document.cpp#L464) (464) | T08 | Runs measure_mesh_summary and checks Document duration logging. | Move intact |
| [`undoRestoresDynamicFilterBounds`](../../../tests/test_document.cpp#L512) (512) | T13 | Simplifies, undoes and re-resolves dynamic parameter bounds from Document state. | Move intact |
| [`undoNodeActionIsTheOneThatProducedTheState`](../../../tests/test_document.cpp#L569) (569) | T13 | Checks undo-node script actions against the operation that produced each state. | Move intact |
| [`layerDataSurvivesUndoAndRedo`](../../../tests/test_document.cpp#L693) (693) | T13 | Calls `beginUndoStep()`, `canRedo()`, `canUndo()`, `endUndoStep()`, `layerData()`. | Move intact |
| [`perMeshColorSurvivesUndoAndRedo`](../../../tests/test_document.cpp#L725) (725) | T13 | Calls `beginUndoStep()`, `canRedo()`, `canUndo()`, `endUndoStep()`, `markMeshGeometryChanged()`. | Move intact |
| [`setMeshColorFilterUndoesAndRedoesWithoutACopy`](../../../tests/test_document.cpp#L765) (765) | T13 | Calls `mesh()`, `redo()`, `runFilter()`, `setCurrentMeshIndex()`, `undo()`. | Move intact |
| [`undoKeepsUnchangedLayers`](../../../tests/test_document.cpp#L793) (793) | T13 | Calls `beginUndoStep()`, `endUndoStep()`, `markMeshGeometryChanged()`, `mesh()`, `redo()`. | Move intact |
| [`undoRootAndPurgeKeepTheDocumentOnTheCurrentNode`](../../../tests/test_document.cpp#L823) (823) | T13 | Calls `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `makeUndoRoot()`, `markMeshSelectionChanged()`. | Move intact |
| [`rasterRevisionsDoNotCollideAcrossBranches`](../../../tests/test_document.cpp#L866) (866) | T13 | Calls `addRasterImage()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `jumpToUndoNode()`. | Move intact |
| [`rasterPlaneEditedInMemoryIsChanged`](../../../tests/test_document.cpp#L889) (889) | T11 | Calls `beginUndoStep()`, `endUndoStep()`, `loadRasterImage()`, `markRasterImageChanged()`, `raster()`. | Move intact |
| [`reloadKeepsTheLayerName`](../../../tests/test_document.cpp#L910) (910) | T06 | Calls `loadMesh()`, `mesh()`, `reloadMesh()`, `setMeshName()`. | Move intact |
| [`customAttributesSurviveUndoAndDuplication`](../../../tests/test_document.cpp#L923) (923) | T13 | Calls `beginUndoStep()`, `canRedo()`, `canUndo()`, `duplicateMesh()`, `endUndoStep()`. | Move intact |
| [`layerDataIsDroppedWhenGeometryChanges`](../../../tests/test_document.cpp#L1001) (1001) | T07 | Calls `layerData()`, `markMeshGeometryChanged()`, `setLayerData()`. | Move intact |
| [`layerDataIsSharedByADuplicatedLayer`](../../../tests/test_document.cpp#L1018) (1018) | T07 | Calls `duplicateMesh()`, `layerData()`, `setLayerData()`. | Move intact |
| [`layerDataIsCountedInTheMemoryReport`](../../../tests/test_document.cpp#L1038) (1038) | T09 | Calls `cpuMeshMemoryStats()`, `setLayerData()`. | Move intact |
| [`layerDataKeyMustBeNamespaced`](../../../tests/test_document.cpp#L1060) (1060) | T07 | Calls `layerData()`, `setLayerData()`. | Move intact |
| [`helperProcessLoopEndsWhenTheEventPumpReapsTheChild`](../../../tests/test_document.cpp#L1074) (1074) | T05 | Calls HelperProcess::run while the event pump reaps the child; checks completion. | Move intact |
| [`helperProcessEchoesHelperOutputAndItsPid`](../../../tests/test_document.cpp#L1106) (1106) | T05 | Calls HelperProcess::run and asserts helper stdout/PID logging. | Move intact |
| [`helperProcessCancelKillsTheWholeProcessGroup`](../../../tests/test_document.cpp#L1131) (1131) | T05 | Starts a shell process group and checks cancellation terminates descendants. | Move intact |
| [`progressLogIsTransientAndRemovedOnCompletion`](../../../tests/test_document.cpp#L1158) (1158) | T08 | Runs simplification and verifies transient progress-log cleanup. | Move intact |
| [`loadMeshAddsLayerAndEmitsSignal`](../../../tests/test_document.cpp#L1208) (1208) | T06 | Calls `loadMesh()`, `logMessages()`, `mesh()`, `meshCount()`. | Move intact |
| [`loadComputesFaceNormalsAndKeepsImportedVertexNormals`](../../../tests/test_document.cpp#L1225) (1225) | T06 | Document load/reload normal preparation preserves imported normals; PLY is the witness. | Move intact |
| [`planarPolygonTessellationHandlesConcavity`](../../../tests/test_document.cpp#L1256) (1256) | T04 | Calls vcg::TessellatePlanarPolygon3 and TessellatePlanarContours2/3 on concavity, holes and projection fallback. | Move intact |
| [`planarContoursTessellateToConstrainedDelaunayOnRequest`](../../../tests/test_document.cpp#L1379) (1379) | T04 | Calls vcg::TessellatePlanarContours2/3 with constrained-Delaunay option and checks triangulation. | Move intact |
| [`planarRefinementReachesTheMinimumAngle`](../../../tests/test_document.cpp#L1432) (1432) | T04 | Calls vcg::RefinePlanarTriangulation2 with PlanarRefinement options and checks minimum angles. | Move intact |
| [`loadConcavePolygonFormatsPreserveFauxEdges`](../../../tests/test_document.cpp#L1519) (1519) | T58 | Pins io_vcg for OBJ and checks OFF/OBJ/PLY faux edges plus direct ImporterOBJ fallback. | Move intact |
| [`failedLoadSaysWhyNotJustThatItFailed`](../../../tests/test_document.cpp#L1577) (1577) | T06 | Calls `loadMesh()`. | Move intact |
| [`fileDialogsRememberWhereYouWere`](../../../tests/test_document.cpp#L1623) (1623) | T60 | Exercises FileDialogDirectory and remembered QSettings paths across open/save directories. | Move intact |
| [`factoryDefaultObjImporterIsVcglib`](../../../tests/test_document.cpp#L1701) (1701) | T06 | Checks factory preference and registry dispatch, not one reader algorithm. | Move intact |
| [`loadObjWithMissingMaterialLibrary`](../../../tests/test_document.cpp#L1737) (1737) | T58 | Calls `loadMesh()`, `logMessages()`, `mesh()`, `meshCount()`, `preferredImportPluginForExtension()`. Explicit importer: `io_obj_rapidobj`, `io_vcg`. | Move intact |
| [`addRasterImageCreatesDocumentLayer`](../../../tests/test_document.cpp#L1777) (1777) | T11 | Calls `addRasterImage()`, `canUndo()`, `currentLayerKind()`, `currentRasterIndex()`, `raster()`. | Move intact |
| [`currentLayerKindFollowsMeshAndRasterSelection`](../../../tests/test_document.cpp#L1811) (1811) | T07 | Calls `addMesh()`, `addRasterImage()`, `currentLayerKind()`, `currentMeshIndex()`, `currentRasterIndex()`. | Move intact |
| [`loadRasterImageReadsFile`](../../../tests/test_document.cpp#L1833) (1833) | T11 | Calls `loadRasterImage()`, `raster()`, `rasterCount()`. | Move intact |
| [`unreadableImageSaysWhyItCannotBeRead`](../../../tests/test_document.cpp#L1857) (1857) | T11 | Checks raster decoding of unreadable/corrupt image inputs and useful diagnostics. | Move intact |
| [`legacyTargaLoadsThroughTheStbFallback`](../../../tests/test_document.cpp#L1904) (1904) | T11 | Writes a legacy Targa fixture and checks the stb-backed image decode fallback. | Move intact |
| [`theDocumentFolderComesFromTheFirstFileThenTheProject`](../../../tests/test_document.cpp#L1962) (1962) | T10 | Calls `clearAllLayers()`, `directory()`, `displayPath()`, `loadMesh()`, `saveMeshLabProject()`. | Move intact |
| [`saveMeshLabProjectWritesWhatChangedUnderUniqueNames`](../../../tests/test_document.cpp#L2013) (2013) | T10 | Calls `markMeshSelectionChanged()`, `mesh()`, `meshStoredState()`, `saveMeshLabProject()`. | Move intact |
| [`saveMeshLabProjectKeepsLayersWithoutAFile`](../../../tests/test_document.cpp#L2096) (2096) | T10 | Calls `mesh()`, `saveMeshLabProject()`. | Move intact |
| [`visibilitySetsShowTheirLayersAndSayWhenTheyAreShown`](../../../tests/test_document.cpp#L2116) (2116) | T07 | Calls `addVisibilitySet()`, `clearAllLayers()`, `mesh()`, `meshCount()`, `removeMesh()`. | Move intact |
| [`visibilitySetsSurviveAProjectRoundTripWhateverIsLeftOut`](../../../tests/test_document.cpp#L2169) (2169) | T10 | Calls `addVisibilitySet()`, `mesh()`, `saveMeshLabProject()`, `setMeshVisible()`. | Move intact |
| [`definingRenamingRedefiningAndDeletingASetAreUndoSteps`](../../../tests/test_document.cpp#L2214) (2214) | T07 | Calls `addVisibilitySet()`, `redo()`, `removeVisibilitySet()`, `renameVisibilitySet()`, `setMeshVisible()`. | Move intact |
| [`aFiltersSetGetsAUniqueName`](../../../tests/test_document.cpp#L2262) (2262) | T07 | Calls `addVisibilitySet()`, `mesh()`, `removeVisibilitySet()`, `uniqueVisibilitySetName()`, `visibilitySets()`. | Move intact |
| [`layersCanBeAddedToAndRemovedFromASet`](../../../tests/test_document.cpp#L2282) (2282) | T07 | Calls `addToVisibilitySet()`, `addVisibilitySet()`, `mesh()`, `removeFromVisibilitySet()`, `undo()`. | Move intact |
| [`aSetCanBeMovedInTheOrder`](../../../tests/test_document.cpp#L2311) (2311) | T07 | Calls `addVisibilitySet()`, `mesh()`, `moveVisibilitySet()`, `undo()`, `undoTreeInfo()`. | Move intact |
| [`theUnitIsUnknownUntilSetAndIsPartOfTheUndoStateAndTheProject`](../../../tests/test_document.cpp#L2347) (2347) | T10 | Calls `redo()`, `saveMeshLabProject()`, `setUnit()`, `undo()`, `undoTreeInfo()`. | Move intact |
| [`aFilesOwnUnitBecomesTheDocumentsOnlyWhenNothingElseHasSaidSo`](../../../tests/test_document.cpp#L2405) (2405) | T18 | Compares file-provided unit with document precedence across formats. | Move intact |
| [`aThreeMFRecordsTheDocumentsUnit`](../../../tests/test_document.cpp#L2495) (2495) | T52 | Saves/reloads .3mf across six supported LengthUnit values and checks unknown/kilometer fallback to millimeters. | Move intact |
| [`loadMeshLabProjectLoadsMeshesAndTransforms`](../../../tests/test_document.cpp#L2519) (2519) | T10 | Calls `loadMeshLabProject()`, `mesh()`, `meshCount()`, `rasterCount()`. | Move intact |
| [`loadMeshLabProjectLoadsRastersAndCamera`](../../../tests/test_document.cpp#L2539) (2539) | T10 | Calls `focalMm()`, `isValid()`, `loadMeshLabProject()`, `mesh()`, `meshCount()`. | Move intact |
| [`rasterCameraUndoRedoRestoresShot`](../../../tests/test_document.cpp#L2569) (2569) | T13 | Calls `addRasterImage()`, `isValid()`, `raster()`, `rasterCount()`, `redo()`. | Move intact |
| [`lensUndistortsWhatItDistortsUpToItsFold`](../../../tests/test_document.cpp#L2599) (2599) | T11 | Calls vcg lens distortion directly; keep with raster lens integration, no vcglib move. | Move intact |
| [`projectKeepsTheLensAndPlanesSavedFromMemory`](../../../tests/test_document.cpp#L2636) (2636) | T10 | Calls `IsIdentity()`, `addRasterImage()`, `loadMeshLabProject()`, `raster()`, `rasterCount()`. | Move intact |
| [`undistortedPlanesMatchThePhotosBeforeTheLens`](../../../tests/test_document.cpp#L2691) (2691) | T11 | Calls `Undistort()`, `centerPx()`, `focalMm()`, `loadMeshLabProject()`, `pixelSizeMm()`. | Move intact |
| [`lensChangeIsOneUndoStepAndRedecodesThePhotos`](../../../tests/test_document.cpp#L2794) (2794) | T11 | Calls `IsIdentity()`, `loadRasterImage()`, `raster()`, `redo()`, `setRasterLens()`. | Move intact |
| [`colmapModelOpensAsTheProjectItWasMadeFrom`](../../../tests/test_document.cpp#L2840) (2840) | T03 | Calls `IsIdentity()`, `loadMeshLabProject()`, `mesh()`, `meshCount()`, `project()`. | Move intact |
| [`colmapCameraModelsMapOntoTheLens`](../../../tests/test_document.cpp#L2883) (2883) | T03 | Calls `IsIdentity()`, `centerPx()`, `focalMm()`, `pixelSizeMm()`. | Move intact |
| [`colmapReprojectsARealScanUnderAPixel`](../../../tests/test_document.cpp#L2932) (2932) | T03 | Calls DocumentInternal::parseColmapModel/colmapReprojectionErrors on 2930Colmap; asserts 35 rasters and median error below one pixel. | Move intact |
| [`movingALayerChangesItsPositionAndNotItsId`](../../../tests/test_document.cpp#L2949) (2949) | T07 | Calls `currentMeshIndex()`, `indexOfMeshId()`, `mesh()`, `meshCount()`, `moveMesh()`. | Move intact |
| [`movingARasterChangesItsPositionAndNotItsId`](../../../tests/test_document.cpp#L2995) (2995) | T07 | Calls `addRasterImage()`, `currentRasterIndex()`, `moveRaster()`, `raster()`, `rasterCount()`. | Move intact |
| [`undoRedoRestoresMeshList`](../../../tests/test_document.cpp#L3031) (3031) | T13 | Calls `canRedo()`, `canUndo()`, `loadMesh()`, `meshCount()`, `redo()`. | Move intact |
| [`undoTreeBranchingPreservesAlternateFuture`](../../../tests/test_document.cpp#L3055) (3055) | T13 | Calls `canRedo()`, `jumpToUndoNode()`, `loadMesh()`, `meshCount()`, `undo()`. | Move intact |
| [`undoSerialsSurviveRenumbering`](../../../tests/test_document.cpp#L3105) (3105) | T13 | Calls `jumpToUndoNode()`, `loadMesh()`, `mesh()`, `setMeshName()`, `setUndoLimit()`. | Move intact |
| [`memoryStatsCountCustomAttributes`](../../../tests/test_document.cpp#L3140) (3140) | T09 | Calls `addMesh()`, `clearUndoHistory()`, `cpuMeshMemoryStats()`, `mesh()`, `setSuppressUndo()`. | Move intact |
| [`polylineLayerWalksItsEdgeGraph`](../../../tests/test_document.cpp#L3167) (3167) | T04 | Calls vcg::tri::StreamOrder<VCGMesh>::Hack/Strahler and checks Document OCF memory accounting. | Move intact |
| [`memoryStatsDeduplicateImagesAndTrackUndoOwnership`](../../../tests/test_document.cpp#L3212) (3212) | T09 | Calls `addRaster()`, `cpuImageMemoryStats()`, `undo()`, `undoMemoryStats()`. | Move intact |
| [`selectionDeltaUndoCoversEdges`](../../../tests/test_document.cpp#L3246) (3246) | T13 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `markMeshSelectionChanged()`. | Move intact |
| [`attributeLayersStoreOnlyTheElementsThatDifferFromTheCopy`](../../../tests/test_document.cpp#L3304) (3304) | T13 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `markMeshColorChanged()`. | Move intact |
| [`memoryStatsIncludeSelectionAndPendingSnapshots`](../../../tests/test_document.cpp#L3353) (3353) | T09 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `markMeshSelectionChanged()`. | Move intact |
| [`aSelectionChangeCostsTheNextStateNoCopyOfTheMesh`](../../../tests/test_document.cpp#L3386) (3386) | T13 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `markMeshGeometryChanged()`. | Move intact |
| [`aFullStepUndoesAFaceEdgeSelection`](../../../tests/test_document.cpp#L3433) (3433) | T13 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `markMeshSelectionChanged()`. | Move intact |
| [`colorAndScalarChangesShareTheGeometryCopy`](../../../tests/test_document.cpp#L3459) (3459) | T13 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `jumpToUndoNode()`. | Move intact |
| [`jumpingRestoresTheTargetAcrossFullAndDeltaSteps`](../../../tests/test_document.cpp#L3512) (3512) | T13 | Calls `addMesh()`, `beginUndoStep()`, `clearUndoHistory()`, `endUndoStep()`, `jumpToUndoNode()`. | Move intact |
| [`aMemoryBudgetKeepsTheNewestStatesThatFit`](../../../tests/test_document.cpp#L3575) (3575) | T13 | Calls `addMesh()`, `beginUndoStep()`, `canUndo()`, `clearUndoHistory()`, `endUndoStep()`. | Move intact |
| [`undoMemoryBudgetAndPressurePurgeSafely`](../../../tests/test_document.cpp#L3611) (3611) | T13 | Calls `addMesh()`, `beginUndoStep()`, `canUndo()`, `clearUndoHistory()`, `endUndoStep()`. | Move intact |
| [`processMemoryInfoReportsCurrentProcess`](../../../tests/test_document.cpp#L3647) (3647) | T09 | Calls queryCurrentProcessMemoryInfo and checks positive process/physical-footprint bytes. | Move intact |
| [`openDialogFilterContainsKnownFormats`](../../../tests/test_document.cpp#L3656) (3656) | T06 | Calls `openDialogFilter()`. | Move intact |
| [`textFormatsIgnoreTheNumericLocale`](../../../tests/test_document.cpp#L3676) (3676) | T18 | Locale-independent numeric parsing across format implementations. | Move intact |
| [`saveAndLoad3MFRoundTrip`](../../../tests/test_document.cpp#L3760) (3760) | T52 | Calls `loadMesh()`, `mesh()`, `meshCount()`. | Move intact |
| [`polygonalOffExportSurvivesMalformedFaces`](../../../tests/test_document.cpp#L3817) (3817) | T58 | Calls `loadMesh()`, `saveMesh()`. | Move intact |
| [`polygonalOffExportKeepsEveryWellFormedQuad`](../../../tests/test_document.cpp#L3874) (3874) | T58 | Calls `loadMesh()`, `mesh()`, `saveMesh()`. | Move intact |
| [`plyEdgeScalarsRoundTrip`](../../../tests/test_document.cpp#L3921) (3921) | T58 | Calls `addMesh()`, `saveMesh()`. | Move intact |
| [`plyEdgeColorsLoadAndRoundTrip`](../../../tests/test_document.cpp#L3983) (3983) | T58 | Calls `beginUndoStep()`, `clearUndoHistory()`, `duplicateMesh()`, `endUndoStep()`, `loadMesh()`. | Move intact |
| [`plyWithLongPerVertexListLoads`](../../../tests/test_document.cpp#L4051) (4051) | T58 | Calls `loadMesh()`, `mesh()`, `meshCount()`. | Move intact |
| [`plyFloatVertexColorsLoad`](../../../tests/test_document.cpp#L4111) (4111) | T58 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`trueFormRoundTripsObjAndStl`](../../../tests/test_document.cpp#L4151) (4151) | T56 | Explicit meshlab2.io.trueform preference for OBJ/STL; compares geometry through both formats. | Move intact |
| [`stlOpensWithDuplicateVerticesMerged`](../../../tests/test_document.cpp#L4216) (4216) | T58 | Explicit io_vcg STL preference; checks import vertex merging and load option. | Move intact |
| [`stlFaceColorsLoadInBothConventions`](../../../tests/test_document.cpp#L4298) (4298) | T58 | Explicit io_vcg STL preference; writes both binary face-color encodings and checks decoded colors. | Move intact |
| [`saveAndLoadEmbeddedGLBTexture`](../../../tests/test_document.cpp#L4355) (4355) | T54 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`saveAndLoadDracoGLB`](../../../tests/test_document.cpp#L4406) (4406) | T54 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`polygonExportKeepsAQuadWithItsOtherHalfDeleted`](../../../tests/test_document.cpp#L4463) (4463) | T58 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`savingIgnoresTextureCoordinatesTheMeshLacks`](../../../tests/test_document.cpp#L4490) (4490) | T58 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`gltfPolylineRoundTrips`](../../../tests/test_document.cpp#L4512) (4512) | T54 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`gltfKeepsItsFrameUnlessAskedToRotate`](../../../tests/test_document.cpp#L4535) (4535) | T54 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`usdReadsPolygonsSubsetsAndTextures`](../../../tests/test_document.cpp#L4570) (4570) | T57 | Calls `loadMesh()`, `mesh()`, `saveMaskCapability()`, `unit()`. | Move intact |
| [`usdReadsYUpLeftHandedAndUnauthoredUnit`](../../../tests/test_document.cpp#L4615) (4615) | T57 | Calls `loadMesh()`, `logMessages()`, `mesh()`, `saveMaskCapability()`, `unit()`. | Move intact |
| [`usdReadsReferencesAndMirroredInstances`](../../../tests/test_document.cpp#L4656) (4656) | T57 | Calls `loadMesh()`, `mesh()`, `saveMaskCapability()`, `unit()`. | Move intact |
| [`usdRoundTripsALayer`](../../../tests/test_document.cpp#L4685) (4685) | T57 | Calls `loadMesh()`, `logMessages()`, `mesh()`, `unit()`. | Move intact |
| [`savingWithoutAMaskWritesWhatTheLayerHolds`](../../../tests/test_document.cpp#L4780) (4780) | T06 | Shared save-mask default policy tested through multiple saved attributes. | Move intact |
| [`e57SavesAConstantColor`](../../../tests/test_document.cpp#L4811) (4811) | T53 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`e57RoundTripsPointAttributes`](../../../tests/test_document.cpp#L4833) (4833) | T53 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`e57PinholeImagesBecomeRasters`](../../../tests/test_document.cpp#L4872) (4872) | T53 | Calls `Project()`, `toVcgShot()`. | Move intact |
| [`e57PanoramasBecomePinholeViews`](../../../tests/test_document.cpp#L4955) (4955) | T53 | Calls `ConvertWorldToCameraCoordinates()`, `Project()`, `toVcgShot()`. | Move intact |
| [`e57FarFromZeroKeepsItsPrecision`](../../../tests/test_document.cpp#L5124) (5124) | T53 | Calls `loadMesh()`, `mesh()`, `meshCount()`, `origin()`, `raster()`. | Move intact |
| [`lasFarFromZeroKeepsItsPrecision`](../../../tests/test_document.cpp#L5312) (5312) | T55 | Calls `loadMesh()`, `mesh()`, `origin()`, `saveMesh()`, `unit()`. | Move intact |
| [`lasLoadOptions`](../../../tests/test_document.cpp#L5400) (5400) | T55 | Calls `loadMesh()`, `loadParameters()`, `mesh()`, `origin()`, `saveMesh()`. | Move intact |
| [`layersFloatCannotHoldAreRefused`](../../../tests/test_document.cpp#L5461) (5461) | T18 | Loads LAS-origin then PLY layers and checks document precision refusal. | Move intact |
| [`theDocumentOriginTravelsWithTheProject`](../../../tests/test_document.cpp#L5507) (5507) | T10 | Project saves origin and subsequent georeferenced import uses it; Document owns persistence. | Move intact |
| [`usdScenesRoundTripVisibleLayers`](../../../tests/test_document.cpp#L5542) (5542) | T57 | Calls exportVisibleLayers/importLayers for USD; checks names, transforms, curves, import undo and flattened reload. | Move intact |
| [`reloadKeepsMaterialChannelTextures`](../../../tests/test_document.cpp#L5625) (5625) | T06 | Document reload preserves material-channel association. | Move intact |
| [`gltfFacesUseTheirOwnMaterial`](../../../tests/test_document.cpp#L5702) (5702) | T54 | Calls `loadMesh()`, `mesh()`. | Move intact |
| [`materialsRoundTripThroughGltfAndUsd`](../../../tests/test_document.cpp#L5743) (5743) | T18 | Compares material channels across both glTF and USD round trips. | Move intact |
| [`textureNumberingPutsBaseColorsFirst`](../../../tests/test_document.cpp#L5855) (5855) | T12 | Calls TextureAssociationUtils material texture numbering. | Move intact |
| [`resamplingCopiesWhatMovedByTexelSymmetries`](../../../tests/test_document.cpp#L5944) (5944) | T12 | Calls TextureResampling with known texel symmetry transforms. | Move intact |
| [`savingWritesTheTexturesNoFileHolds`](../../../tests/test_document.cpp#L6043) (6043) | T10 | Calls `addMesh()`, `mesh()`, `meshTextureStoredState()`, `saveMesh()`. | Move intact |
| [`savingNamesTheLayersFileAndUndoKeepsIt`](../../../tests/test_document.cpp#L6115) (6115) | T06 | Calls `loadMesh()`, `markMeshMaterialChanged()`, `markMeshSelectionChanged()`, `mesh()`, `meshStoredState()`. | Move intact |
| [`savingOneTextureOrPlaneNamesItsFile`](../../../tests/test_document.cpp#L6158) (6158) | T10 | Calls `addRasterImage()`, `mesh()`, `meshStoredState()`, `meshTextureStoredState()`, `rasterPlaneStoredState()`. | Move intact |
| [`savePlyPreservesWedgeTexcoordsWhenVertexTexcoordsExist`](../../../tests/test_document.cpp#L6198) (6198) | T58 | Calls `addMesh()`, `mesh()`, `saveMesh()`. | Move intact |
| [`savePolygonalFormatsHonorFauxEdgesAndTriangulationOption`](../../../tests/test_document.cpp#L6259) (6259) | T58 | Calls `addMesh()`, `loadMesh()`, `mesh()`, `saveMesh()`, `setPreferredImportPluginForExtension()`. Explicit importer: `io_vcg`. | Move intact |
| [`benchmarkLoadMesh`](../../../tests/test_document.cpp#L6389) (6389) | T01 | QBENCHMARK loads tests/data/simple.off; retain opt-in, not representative throughput. | Move intact; opt-in benchmark |

## Shared helpers and fixtures

All **79 free helper functions** in the two sources are accounted for: **78
are retained**, and **1 has no callers and is proposed for removal**. There are
69 in the filter source and 10 in the document source. Consumer sets below
include transitive helper calls, so utilities used by another helper are not
mistaken for dead code. The count excludes class methods and local lambdas.

A helper with one destination stays private to that source. Reused helpers move
to the small support files named below; declarations go in the header and each
definition is compiled once. This preserves existing fixtures, not a new fixture
framework. Keep the support library test-only. QTest assertion helpers must
continue reporting through Qt Test, with callers retaining their current checks.

| Current helper | Target | Consuming destinations (including indirect calls) | Verdict |
|---|---|---|---|
| [`makeCubeMesh`](../../../tests/test_filters.cpp#L55) | `support/meshfixtures.h + .cpp` | T14, T17, T20, T21, T27, T28, T32, T36, T37, T39, T40, T42, T48, T49, T50, T51 | Share one definition |
| [`makeOpenDiskMesh`](../../../tests/test_filters.cpp#L87) | `support/meshfixtures.h + .cpp` | T17, T25, T32, T35, T37, T40, T43, T48, T51 | Share one definition |
| [`makeSquareSheetMesh`](../../../tests/test_filters.cpp#L108) | T48 | T48 | Retain privately |
| [`makeOpenCubeMesh`](../../../tests/test_filters.cpp#L122) | `support/meshfixtures.h + .cpp` | T36, T48 | Share one definition |
| [`makeIsolatedFoldMesh`](../../../tests/test_filters.cpp#L130) | T23 | T23 | Retain privately |
| [`isSelectedEdge`](../../../tests/test_filters.cpp#L152) | `support/meshfixtures.h + .cpp` | T23, T48 | Share one definition |
| [`makeTwoTextureTriangles`](../../../tests/test_filters.cpp#L167) | `support/meshfixtures.h + .cpp` | T24, T43 | Share one definition |
| [`makeIcpPointCloud`](../../../tests/test_filters.cpp#L185) | `support/meshfixtures.h + .cpp` | T14, T31 | Share one definition |
| [`makeScalarStripMesh`](../../../tests/test_filters.cpp#L203) | T48 | T48 | Retain privately |
| [`makeNonManifoldFanMesh`](../../../tests/test_filters.cpp#L223) | `support/meshfixtures.h + .cpp` | T23, T48 | Share one definition |
| [`makeBowtieMesh`](../../../tests/test_filters.cpp#L244) | T48 | T48 | Retain privately |
| [`makeSquareWithHoleMesh`](../../../tests/test_filters.cpp#L262) | T48 | T48 | Retain privately |
| [`makeEquilateralTriangleMesh`](../../../tests/test_filters.cpp#L286) | T48 | T48 | Retain privately |
| [`addPolylineSegment`](../../../tests/test_filters.cpp#L298) | T48 | T48 | Retain privately |
| [`polylineLength`](../../../tests/test_filters.cpp#L305) | `support/meshfixtures.h + .cpp` | T37, T48 | Share one definition |
| [`polylinePathCount`](../../../tests/test_filters.cpp#L316) | T48 | T48 | Retain privately |
| [`polylineLooseEndCount`](../../../tests/test_filters.cpp#L356) | T48 | T48 | Retain privately |
| [`verticesLieAtXValues`](../../../tests/test_filters.cpp#L378) | T48 | T48 | Retain privately |
| [`matrixNear`](../../../tests/test_filters.cpp#L400) | `support/meshfixtures.h + .cpp` | T14, T21, T31, T36, T37, T39 | Share one definition |
| [`correspondencesJson`](../../../tests/test_filters.cpp#L2094) | T21 | T21 | Retain privately |
| [`perturbedShot`](../../../tests/test_filters.cpp#L2105) | T21 | T21 | Retain privately |
| [`projectedDisplacement`](../../../tests/test_filters.cpp#L2117) | T21 | T21 | Retain privately |
| [`meanAngleDistortion`](../../../tests/test_filters.cpp#L4566) | T30 | T30 | Retain privately |
| [`meanTriangleQuality`](../../../tests/test_filters.cpp#L4779) | T30 | T30 | Retain privately |
| [`makeCylinder`](../../../tests/test_filters.cpp#L4805) | T30 | T30 | Retain privately |
| [`poseFromProject`](../../../tests/test_filters.cpp#L5543) | T38 | T38 | Retain privately |
| [`worstElementDifference`](../../../tests/test_filters.cpp#L5557) | T38 | T38 | Retain privately |
| [`posePointError`](../../../tests/test_filters.cpp#L5673) | T38 | T38 | Retain privately |
| [`expectedRelativePoses`](../../../tests/test_filters.cpp#L5771) | T38 | T38 | Retain privately |
| [`makePhotoTexturedGargoyle`](../../../tests/test_filters.cpp#L7005) | T46 | T46 | Retain privately |
| [`makeUvGridMesh`](../../../tests/test_filters.cpp#L7467) | `support/meshfixtures.h + .cpp` | T20, T46 | Share one definition |
| [`addCubeLayer`](../../../tests/test_filters.cpp#L10564) | `support/meshfixtures.h + .cpp` | T14, T17, T28, T37 | Share one definition |
| [`translateAlongXParams`](../../../tests/test_filters.cpp#L10576) | T14 | T14 | Retain privately |
| [`makeUvSquares`](../../../tests/test_filters.cpp#L12258) | `support/meshfixtures.h + .cpp` | T19, T35, T42 | Share one definition |
| [`coverageLevel`](../../../tests/test_filters.cpp#L12290) | `support/meshfixtures.h + .cpp` | T17, T35 | Share one definition |
| [`addSeamRampLayer`](../../../tests/test_filters.cpp#L12522) | `support/meshfixtures.h + .cpp` | T35, T37 | Share one definition |
| [`selectedFaceIndices`](../../../tests/test_filters.cpp#L12658) | `support/meshfixtures.h + .cpp` | T17, T42 | Share one definition |
| [`filterKeyForId`](../../../tests/test_filters.cpp#L13182) | `support/filterlookup.h + .cpp` | T13, T14, T17, T19, T20, T21, T23, T24, T25, T26, T27, T28, T29, T30, T31, T33, T34, T35, T37, T38, T40, T41, T42, T43, T44, T45, T46, T47, T48, T49, T51, T61 | Share one definition |
| [`makeScopeSurface`](../../../tests/test_filters.cpp#L13199) | T16 | T16 | Retain privately |
| [`scopeSurfaceMask`](../../../tests/test_filters.cpp#L13225) | T16 | T16 | Retain privately |
| [`makeScopePolyline`](../../../tests/test_filters.cpp#L13235) | T16 | T16 | Retain privately |
| [`scopePolylineMask`](../../../tests/test_filters.cpp#L13259) | T16 | T16 | Retain privately |
| [`selectWestHalf`](../../../tests/test_filters.cpp#L13266) | T16 | T16 | Retain privately |
| [`deriveInside`](../../../tests/test_filters.cpp#L13295) | T16 | T16 | Retain privately |
| [`scopeKey`](../../../tests/test_filters.cpp#L13326) | T16 | T16 | Retain privately |
| [`scopeTriangle`](../../../tests/test_filters.cpp#L13334) | T16 | T16 | Retain privately |
| [`scopeSnapshot`](../../../tests/test_filters.cpp#L13367) | T16 | T16 | Retain privately |
| [`sameVertexData`](../../../tests/test_filters.cpp#L13402) | T16 | T16 | Retain privately |
| [`scopeViolations`](../../../tests/test_filters.cpp#L13408) | T16 | T16 | Retain privately |
| [`nearlySame`](../../../tests/test_filters.cpp#L13506) | T16 | T16 | Retain privately |
| [`sameResultIgnoringSelection`](../../../tests/test_filters.cpp#L13515) | T16 | T16 | Retain privately |
| [`scopeTestParameters`](../../../tests/test_filters.cpp#L13542) | T16 | T16 | Retain privately |
| [`scopeTestUnrunnable`](../../../tests/test_filters.cpp#L13566) | T16 | T16 | Retain privately |
| [`montecarloSamples`](../../../tests/test_filters.cpp#L13733) | T14 | T14 | Retain privately |
| [`makeAsymmetricBlock`](../../../tests/test_filters.cpp#L14063) | T37 | T37 | Retain privately |
| [`probeRotations`](../../../tests/test_filters.cpp#L14076) | T37 | T37 | Retain privately |
| [`makeTurnedGrid`](../../../tests/test_filters.cpp#L15341) | T37 | T37 | Retain privately |
| [`averageFaceNormal`](../../../tests/test_filters.cpp#L15354) | T37 | T37 | Retain privately |
| [`addTorusLayer`](../../../tests/test_filters.cpp#L16988) | T37 | T37 | Retain privately |
| [`makeGridMesh`](../../../tests/test_filters.cpp#L17072) | `support/meshfixtures.h + .cpp` | T29, T37, T40, T43, T48 | Share one definition |
| [`selectGridRow`](../../../tests/test_filters.cpp#L17089) | T37 | T37 | Retain privately |
| [`addGridWithCrossingPolyline`](../../../tests/test_filters.cpp#L17175) | T37 | T37 | Retain privately |
| [`makePolyline`](../../../tests/test_filters.cpp#L17261) | `support/meshfixtures.h + .cpp` | T37, T42, T43 | Share one definition |
| [`curveLength`](../../../tests/test_filters.cpp#L17274) | T37 | T37 | Retain privately |
| [`verifyTopologicalDisk`](../../../tests/test_filters.cpp#L17645) | T37 | T37 | Retain privately |
| [`addGradientTexturedGrid`](../../../tests/test_filters.cpp#L19210) | `support/meshfixtures.h + .cpp` | T20, T43 | Share one definition |
| [`colorAt`](../../../tests/test_filters.cpp#L19254) | `support/meshfixtures.h + .cpp` | T20, T43 | Share one definition |
| [`reportValue`](../../../tests/test_filters.cpp#L20472) | T48 | T48 | Retain privately |
| [`makeCubeWithFinMesh`](../../../tests/test_filters.cpp#L20483) | T48 | T48 | Retain privately |
| [`firstVertexPosition`](../../../tests/test_document.cpp#L46) | `Retire after approval (unused)` | None: only definition found by source search | Remove after approval; currently left untouched |
| [`shellRequest`](../../../tests/test_document.cpp#L640) | T05 | T05 | Retain privately |
| [`addTinyMesh`](../../../tests/test_document.cpp#L677) | `support/meshfixtures.h + .cpp` | T06, T07, T09, T10, T13, T18, T52 | Share one definition |
| [`windingNormal`](../../../tests/test_document.cpp#L4560) | T57 | T57 | Retain privately |
| [`writeSurveyGrid`](../../../tests/test_document.cpp#L5072) | `support/georeferencedfixtures.h + .cpp` | T10, T53 | Share one definition |
| [`lasInteger`](../../../tests/test_document.cpp#L5227) | `support/georeferencedfixtures.h + .cpp` | T18, T55 | Share one definition |
| [`writeLasGrid`](../../../tests/test_document.cpp#L5232) | `support/georeferencedfixtures.h + .cpp` | T18, T55 | Share one definition |
| [`lasGridIndex`](../../../tests/test_document.cpp#L5291) | T55 | T55 | Retain privately |
| [`logContains`](../../../tests/test_document.cpp#L5300) | T55 | T55 | Retain privately |
| [`referencedImage`](../../../tests/test_document.cpp#L5726) | T18 | T18 | Retain privately |

### Non-function support and lifecycle

These **8 type/constant groups** are separate from the 79 free functions; nested
methods and static storage move with their type. This includes the survey
constant used across E57, LAS and document-origin cases.

| Current | Target | Measured evidence | Verdict |
|---|---|---|---|
| FilterTests `ScopeTriangle` alias, line 13324 | T16 (`test_selection_scope.cpp`) | Used by scopeTriangle/scopeSnapshot | Move with scope helpers |
| FilterTests `ScopeVertexData`, line 13342 | T16 | Snapshot/comparison payload | Move whole type |
| FilterTests `ScopeSnapshot`, line 13355 | T16 | Snapshot/comparison payload | Move whole type |
| FilterTests `ThrowingPlugin`, line 18384 | T14 (`test_execution_contracts.cpp`) | Instantiated by libraryExceptionFailsTheRunInsteadOfAborting | Keep test-only; move whole type |
| DocumentTests `ProbeLayerData`, lines 655–673, including s_live definition | `support/documentfixtures.h + .cpp` | Layer, memory and undo tests instantiate it/check its live count | Share one type and one static counter definition |
| DocumentTests `kProbeKey`, line 675 | `support/documentfixtures.h` | Same layer-data tests use the same key | One named constant |
| DocumentTests `kSurveyPlace`, line 5068 | `support/georeferencedfixtures.h` | E57 writer, LAS writer and document-origin tests reference it | Shared numeric fixture; keep independent of writer availability |
| DocumentTests `kLasOffset`, line 5225 | `support/georeferencedfixtures.h` | LAS writer and decoding/index assertions | Shared named fixture constant |

FilterTests `initTestCase` (line 423), `cleanupTestCase` (line 430), and members
`m_scratch`/`m_startDirectory` (lines 419–420) form one lifecycle unit. Preserve
a fresh scratch working directory and restore it before deletion for every
resulting suite that executes filters. Do not leave these hooks solely in the
central suite while moving file-writing filters elsewhere. They are **2 hooks
+ 2 members**, additional to the method/helper counts.

The two original QObject class shells, QTEST_MAIN invocations and .moc includes
are harness scaffolding, not independent tests. Replace them only when the
executable grouping is settled; keep unique QObject names and correct AUTOMOC
inputs. Do not simply include the old .cpp files or create one main per object
linked into an aggregate executable.

### Input and build dependencies to carry with the split

| Current dependency | Destination policy | Evidence / constraint |
|---|---|---|
| `tests/data/`, `tests/sample_mesh/` | Keep paths unchanged | Tiny I/O fixtures, spheres, gargoyle/COLMAP; no fixture relocation |
| `testdatasets.h` and `MESHLAB2_REQUIRE_DATASET` | Existing optional-data support, shared by consumers | Keep skip-when-absent behavior and lookup roots |
| `TEST_SOURCE_DIR` | Explicit root definition for every consumer | Methods read manifests, docs, scripts, sources and fixtures |
| `isolatedsettings.cpp` | Link once into each resulting Qt test executable | Moving CMake must not lose settings isolation |
| Current `MeshLab2Plugins` + `Qt6::Test` linkage | Preserve for split cases that construct Document/use registry | Root CMake lines 649–725; source ownership does not remove static registry dependencies |
| `src/render` include path | Preserve where clip-plane/selection helpers are used | Filter suite currently includes clipplane.h and selectionshortcuts.h |
| `plugins/filter_texture_consolidation/pinholecamera.h` | Consolidation suite only | Direct camera-conversion test calls the adapter |
| `document_internal.h` / VCGMesh / vcglib includes | Keep with actual consumers, not all plugins | Snapshot, OCF, image/material, and direct geometry checks |
| E57 and LASzip headers and `__has_include` branches | Guard each writer/test by its own capability | Current survey constant is inside E57 guard yet used by LAS; shared constants must not inherit that guard after splitting |
| Temporary files, local lambdas and per-method setup | Move with owning method | They are not free shared helpers and should not be copied to support |

## Approval and implementation checks

Approve the destination map and helper dispositions before applying any move.
The intended migration is mechanical: no algorithm changes, weakened tolerances,
new suppressions, or fixture changes. The one dead helper is an explicit removal
candidate rather than something silently carried into a shared header.

1. Reconcile current declarations and definitions again; update this table for
   any new methods. Compare the full named Qt Test function/data-tag inventory
   before and after, accounting explicitly for renamed QObject containers.
2. Preserve all 417 ordinary methods, the benchmark and its opt-in execution,
   the scope data factory, lifecycle isolation, and the 78 live helper functions.
   Descriptor consolidation must preserve any distinct assertions.
3. Treat source directories and test executables independently. Measure linking
   and startup before choosing per-plugin binaries versus a few aggregates.
   The existing real Document/plugin integration should remain intact.
4. Run affected suites on the same build/plugin set, compare skips as well as
   passes, and rebuild build-release. GPU/native UI checks are separate; this
   mapping does not claim new coverage of either.

## 2026-12-10 additions

The table below supplements the 2026-11-30 map; **old source line links and
helper counts above are historical** and need refreshing before any move. The
current working tree includes uncommitted changes to `test_filters.cpp`; it is
not an approved or stable baseline. Methods retained from the original map: 419;
new definitions: **38 = 27 filter + 11 document**; none of the original 419
are missing by name. Current total: **457 = 317 + 140**. This counts two
`_data` factories and one benchmark as definitions, not independent test runs.

| Current method | Proposed target under tests/ | Measured evidence | Verdict |
|---|---|---|---|
| [`zipperingMergesAlignedScansAndRefinesTheirGeometry`](../../../tests/test_filters.cpp#L959) | `plugins/filter_zippering/test_filters.cpp` | `reconstruct_surface_by_zippering` (filter_zippering) | Move intact; ownership proposed |
| [`basReliefCreatesAClosedPlate`](../../../tests/test_filters.cpp#L1029) | `plugins/filter_bas_relief/test_filters.cpp` | `create_bas_relief_cignoni` (filter_bas_relief) | Move intact; ownership proposed |
| [`basReliefFitsTheCurrentMeshFromTheCameraEye`](../../../tests/test_filters.cpp#L1122) | `plugins/filter_bas_relief/test_filters.cpp` | `create_bas_relief_cignoni` (filter_bas_relief) | Move intact; ownership proposed |
| [`filterCallbacksHandleCancelAtFixedProgress`](../../../tests/test_filters.cpp#L1174) | `filters/test_execution_contracts.cpp` | Document progress callback and cancellation | Move intact; ownership proposed |
| [`poissonKeepsColorOnlyWhenTheInputHasIt`](../../../tests/test_filters.cpp#L3420) | `plugins/filter_screened_poisson/test_filters.cpp` | `reconstruct_surface_by_screened_poisson` (filter_screened_poisson) | Move intact; ownership proposed |
| [`poissonDensityIsFinite`](../../../tests/test_filters.cpp#L3473) | `plugins/filter_screened_poisson/test_filters.cpp` | `reconstruct_surface_by_screened_poisson` (filter_screened_poisson) | Move intact; ownership proposed |
| [`volumetricMergingMergesTwoScans`](../../../tests/test_filters.cpp#L3521) | `plugins/filter_plymc/test_filters.cpp` | `reconstruct_surface_by_volumetric_merging` (filter_plymc) | Move intact; ownership proposed |
| [`quadricSimplificationReachesItsTargetWithoutQualityPenalty`](../../../tests/test_filters.cpp#L3583) | `plugins/filter_meshing/test_filters.cpp` | `create_sphere` (filter_create), `simplify_by_quadric_edge_collapse_vcglib` (filter_meshing) | Move intact; ownership proposed |
| [`simplificationSaysWhenItStopsShort`](../../../tests/test_filters.cpp#L3608) | `integration/test_filter_workflows.cpp` | `create_sphere` (filter_create), `simplify_by_quadric_edge_collapse_vcglib` (filter_meshing), `simplify_by_decimation_trueform` (filter_trueform) | Move intact; ownership proposed |
| [`geogramAtlasPacksChartsIntoUnitSquare_data`](../../../tests/test_filters.cpp#L5198) | `plugins/filter_geogram/test_filters.cpp` | data factory for geogramAtlasPacksChartsIntoUnitSquare | Move with consumer; preserve data rows |
| [`cgalPointSetProcessingStage1`](../../../tests/test_filters.cpp#L8360) | `plugins/filter_cgal/test_filters.cpp` | `smooth_point_cloud_by_jet_fitting_cgal` (filter_cgal), `smooth_point_cloud_by_bilateral_projection_cgal` (filter_cgal), `compute_point_cloud_normals_by_jet_fitting_cgal` (filter_cgal) | Move intact; ownership proposed |
| [`cgalPointSetProcessingStage2`](../../../tests/test_filters.cpp#L8580) | `plugins/filter_cgal/test_filters.cpp` | `simplify_point_cloud_by_hierarchy_clustering_cgal` (filter_cgal), `simplify_point_cloud_by_grid_cgal` (filter_cgal), `sample_point_cloud_by_poisson_elimination_cgal` (filter_cgal) | Move intact; ownership proposed |
| [`cgalPointSetProcessingStage3`](../../../tests/test_filters.cpp#L8814) | `plugins/filter_cgal/test_filters.cpp` | `compute_point_cloud_planes_by_efficient_ransac_cgal` (filter_cgal), `sample_point_cloud_by_plane_structuring_cgal` (filter_cgal) | Move intact; ownership proposed |
| [`openGRAlignsRangeMaps`](../../../tests/test_filters.cpp#L8942) | `plugins/filter_opengr/test_filters.cpp` | `align_layer_to_reference_by_congruent_point_sets_opengr` (filter_opengr), `align_sets_by_congruent_point_sets_opengr` (filter_opengr) | Move intact; ownership proposed |
| [`normalizeVertexScalarMapsTheRangeOntoZeroToOne`](../../../tests/test_filters.cpp#L11256) | `plugins/filter_colorproc/test_filters.cpp` | `normalize_vertex_scalar` (filter_colorproc) | Move intact; ownership proposed |
| [`normalizeFaceScalarMapsTheRangeOntoZeroToOne`](../../../tests/test_filters.cpp#L11307) | `plugins/filter_colorproc/test_filters.cpp` | `normalize_face_scalar` (filter_colorproc) | Move intact; ownership proposed |
| [`selectFacesByScalarAcceptsThresholdsPastTheMeshRange`](../../../tests/test_filters.cpp#L11331) | `plugins/filter_select/test_filters.cpp` | `select_faces_by_scalar` (filter_select) | Move intact; ownership proposed |
| [`sphereAccessibilityMeasuresTheRadiusOfAConcaveSphere`](../../../tests/test_filters.cpp#L12590) | `plugins/filter_colorproc/test_filters.cpp` | `compute_sphere_accessibility` (filter_colorproc) | Move intact; ownership proposed |
| [`ambientOcclusionWeighsRaysByTheEnvironment`](../../../tests/test_filters.cpp#L15167) | `plugins/filter_embree/test_filters.cpp` | `compute_point_cloud_ambient_occlusion` (filter_embree) | Move intact; ownership proposed |
| [`visibleOnlyTouchingCountsAFaceSeenByACorner`](../../../tests/test_filters.cpp#L18437) | `plugins/filter_select/test_filters.cpp` | `select_by_screen_polygon` (filter_select), `select_by_screen_rectangle` (filter_select) | Move intact; ownership proposed |
| [`namedScalarsAreKeptSwappedAndUndone`](../../../tests/test_filters.cpp#L18511) | `integration/test_filter_workflows.cpp` | `normalize_vertex_scalar` (filter_colorproc), `compute_curvature_discrete` (filter_colorproc), `transfer_scalar_from_vertex_to_face` (filter_colorproc) | Move intact; ownership proposed |
| [`scalarNameFollowsABooleanOrIsLeftAlone`](../../../tests/test_filters.cpp#L18658) | `integration/test_filter_workflows.cpp` | `set_current_scalar` (filter_colorproc), `remove_scalar` (filter_colorproc), `compute_harmonic_scalar_field` (filter_unsharp) | Move intact; ownership proposed |
| [`scratchScalarIsPutBack`](../../../tests/test_filters.cpp#L18715) | `integration/test_filter_workflows.cpp` | `rename_scalar` (filter_colorproc), `remove_scalar` (filter_colorproc), `flip_edges_by_curvature` (filter_trioptimize) | Move intact; ownership proposed |
| [`expressionScalarIsNamedByItsParameter`](../../../tests/test_filters.cpp#L18744) | `plugins/filter_expression/test_filters.cpp` | `compute_vertex_scalar_by_expression` (filter_expression) | Move intact; ownership proposed |
| [`expressionsReadScalarsByName`](../../../tests/test_filters.cpp#L18790) | `integration/test_filter_workflows.cpp` | `rename_scalar` (filter_colorproc), `select_vertices_by_expression` (filter_expression), `compute_edge_scalar_by_expression` (filter_expression) | Move intact; ownership proposed |
| [`createdLayersNameTheirScalars`](../../../tests/test_filters.cpp#L18905) | `integration/test_filter_workflows.cpp` | `split_into_connected_components` (filter_layer), `merge_visible_layers` (filter_layer), `transfer_vertex_scalar_by_smooth_interpolation` (filter_screened_poisson) | Move intact; ownership proposed |
| [`selectionKeepsPolygonsWhole`](../../../tests/test_filters.cpp#L19002) | `integration/test_filter_workflows.cpp` | `select_faces_by_expression` (filter_expression), `erode_selection` (filter_select), `dilate_selection` (filter_select) | Move intact; ownership proposed |
| [`plyListLongerThanItsDestinationIsRefused`](../../../tests/test_document.cpp#L1642) | `plugins/io_vcg/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`objEdgeOutsideTheVerticesIsRefused`](../../../tests/test_document.cpp#L1717) | `plugins/io_vcg/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`ptxScansOpenMergedOrAsLayers`](../../../tests/test_document.cpp#L1748) | `plugins/io_vcg/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`plyScalarsRoundTrip`](../../../tests/test_document.cpp#L4209) | `plugins/io_vcg/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`plyReadsOtherToolsProperties`](../../../tests/test_document.cpp#L4279) | `plugins/io_vcg/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`usdWritesEachVertexScalarByName`](../../../tests/test_document.cpp#L4349) | `plugins/io_usd/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`lasScalarsKeepTheirFields`](../../../tests/test_document.cpp#L5887) | `plugins/io_las/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`fbxImportsLayersAndMaterials`](../../../tests/test_document.cpp#L5974) | `plugins/io_fbx/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`misnamedTexturesAreFound`](../../../tests/test_document.cpp#L6141) | `core/test_textures.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`gltfNodeMatricesAndMirroring`](../../../tests/test_document.cpp#L6194) | `plugins/io_gltf/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |
| [`gltfAccessorsRespectBufferViews`](../../../tests/test_document.cpp#L6283) | `plugins/io_gltf/test_io.cpp` | format/API assertions in linked method body | Move intact; ownership proposed |

New intact suites in root CMake: `test_renderoverlaypanel.cpp` → `ui/`,
`test_updatecheck.cpp` → `ui/`, `test_environmentmap.cpp` → `render/`
(3 suites). Existing 23 + 3 = 26; the 21 previously proposed intact files
become 24, plus 2 suites to split. Including 2 support files and 1 app script,
the intact mechanical move would affect 27 files, not the historical 24.
These proposals also await approval. Reconcile all helpers, source line links,
fixtures, class hooks and target counts against the final source before moving.

The additional `python/tests/test_mcp.py` remains with Python tests and the
13th GPU probe remains under `render_probes/`; neither is a C++ suite move.
