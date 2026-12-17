# Design Documents

Three kinds of document live here, and the distinction is worth keeping:

- **Reference** (this directory) — how MeshLab works *today*. Read these to
  understand or change the code; correct them when the code changes.
- **[Proposals](proposals/)** — proposed and in-progress work. The opening status
  identifies what is implemented and what remains.
- **[History](history/)** — dated records of work that is finished. They are
  evidence of how something came to be, not statements about the present.
  **Records are never edited after the fact**; if one turns out to be wrong,
  that is itself a fact about the record. Where a record's conclusions are still
  in force, the rule lives in a reference document and the record only shows the
  reasoning.

## From proposal to history

For a library, package, or feature that needs design work, start a document in
[proposals](proposals/) before implementation. Record the goal, alternatives,
dependencies, license where relevant, decisions, and the intended implementation
and verification. Link it from the proposals table below. Small routine changes
can go straight to implementation.

Keep the proposal current while the work proceeds. Record decisions, changes of
direction, implementation stages and measurements, and distinguish completed
work from what remains. Update the table below as the status changes.

When the work is complete, document how the shipped behavior works in the
appropriate reference documents, and move the completed proposal to
[history](history/) as a dated record. Update its status and links, replace its
proposal-table entry with a history entry, and fix links to its former path.
The history record preserves the decisions and evidence; the reference documents
are maintained as the code evolves. Partially completed work remains a proposal
while its remaining scope is active.

**Code cites the live document.** A comment in the source, a test or a build file
that points at a rule or at how something works names the reference document
that states it, with its section anchor (`docs/design/data_model.md#texture-numbering`),
never a proposal or a history record: those stop being maintained, and a rule
read there may since have changed. A history record is cited only for what it
alone holds and what cannot change: a dated measurement, a mapping table, the
provenance of vendored code (`UPSTREAM.md` files cite them for that). So before a
proposal moves to history, the rules code cites from it are written into a
reference document and the comments repointed there.

## Reference

| Document | What it covers |
| --- | --- |
| [Architecture](architecture.md) | Single-document, multi-view structure; ownership and signals. |
| [Data Model](data_model.md) | Layers, revisions, undo, what a snapshot holds. |
| [Rendering](rendering.md) | The QRhi pipeline, pass planning, render modes. |
| [Memory Accounting](memory_accounting.md) | Why there are several different numbers for "size". |
| [Preferences](preferences.md) | Application settings, sharing the filter-parameter schema. |
| [User Interface](user_interface.md) | How the panels, gestures, interactive tools and the Action History behave. |
| [Third-Party Code](third_party.md) | How libraries and vendored algorithm code enter the build, what a vendored tree records, the About dialog's lists. |
| [Adding a Filter](adding_a_filter.md) | The practical how-to: descriptor schema, plugin class, wiring. |
| [Vocabulary](vocabulary.md) | The controlled vocabulary: categories, verb lexicon, naming grammar, layer naming. |
| [Filter Organization](filter_organization.md) | Settled naming and organization principles, plus parameter conventions. |
| [Raster Alignment](raster_alignment.md) | Aligning a raster's camera to the mesh: by point pairs, by mutual information on a CPU rendering, both at once, and globally over a set; what changes and what does not, the pixel convention, the parametrization, the renderings. |
| [Surface Reuse Experiment](surface_reuse.md) | Python baseline for Voronoi panels, rigid alignment, distance rejection and sampled target coverage; differences from the SGP 2025 method. |
| [Test Data](test_data.md) | Where test inputs live by size, the fetched-dataset manifest, and the skip-when-absent rule. |
| [TrueForm Plugin](trueform_plugin.md) | How the TrueForm-backed plugins relate to the rest of the tree. |
| [Branches and Releases](release_process.md) | The `devel`/`main` model, version tags, the release workflow and what is still open. |

> **[Vocabulary](vocabulary.md) is read by the test suite at runtime.**
> `test_filter_descriptors.cpp` opens it by path and parses
> the `## 3. Verb lexicon` section. Renaming the file or that heading breaks the
> build. Adding or retiring a verb there changes what the tests enforce, which is
> the intent.

## Proposals

| Document | Status |
| --- | --- |
| [Hoppe's Mesh Processing Library](proposals/hoppe_port.md) | Six of Hugues Hoppe's papers (reconstruction, mesh optimization, piecewise smooth reconstruction, progressive meshes, vertex caching, spherical parametrization) called in process from a vendored, patched copy of his library. Decided 2026-12-12; stages 1 (reconstruction, vertex-cache face reordering) and 2 (mesh optimization) implemented 2026-12-12/13 in `filter_hoppe`. |
| [Mesh Unfolding for Papercraft](proposals/mesh_unfolding.md) | Rigid unfolding into nets with the true edge lengths: a single-net tabu search (Zawallich) with a multi-piece fallback, its search and overlap test in vcglib, results as per-wedge UVs checked with the TexMetro injectivity measures; SVG patterns, then surface approximation (Surface Flows, EvoDevelop pending permission, panel deformation with no reference code). Proposed and revised 2026-12-17; Stage 0 done the same day (solver built, baseline up to 2,000 faces, its collision test shown to miss overlaps); not implemented. |
| [Image Comparison](proposals/image_comparison.md) | Image difference maps, masks and numerical reports, with color, structural, perceptual, depth and normal metrics. Implementation in progress: the first two filters, *Measure Raster Image Difference* and *Measure Texture Difference*, ship in `filter_image_comparison`; the remaining stages and estimates await review. |
| [Neural Network Inference](proposals/neural_inference.md) | One inference engine and one model store for the filters that need a trained network: LPIPS first (OpenCV `dnn`, already linked), texture super-resolution later (ncnn with Vulkan, the only port with a GPU on macOS), weights never shipped but downloaded on demand, pinned by commit and checksum, through the asset catalogue Environment Lighting designed. Proposed 2026-12-11. |
| [Testing Framework](proposals/testing_framework.md) | Hybrid per-plugin/shared test organization, [419-definition split map](proposals/testing_split_map.md), smoke timings, execution metadata, and document/view/Python boundary coverage. Not implemented beyond the root CMake test helper and the smoke timeout (2026-12-10); maps await approval. |
| [LLM Integration](proposals/llm_integration.md) | Option space for driving MeshLab from a model. The headless MCP server (`python -m pymeshlab2.mcp`) has landed; rendering, undo, the live-document bridge and evaluation are not implemented. |
| [Filter Representation](proposals/filter_representation.md) | What a filter works on and produces (`Mesh/Triangle`, `Point Cloud`, ...) as a classification facet beside the category; moved out of Vocabulary. Not implemented. |
| [Usage Statistics](proposals/usage_statistics.md) | Aggregate usage collection in two channels: an update check that counts installs by version and platform without an identifier, and an opt-in session digest the census lets you reweight. Privacy by construction — no free text, no timestamps, a budgeted fingerprint, country counted unlinked. The update check that carries the census has landed (see [Branches and Releases](release_process.md#how-installs-learn-about-a-release)); the counting endpoint and the opt-in digest are not implemented. |
| [Local Usage Model](proposals/local_usage_model.md) | The other half: a local journal of the user's own actions, never transmitted, and the statistics built on it — search ranked by use, parameter defaults that learn, runtime estimates, next-filter and repeated-pipeline suggestions; the views that show a user their own record (session recap as a script, per-document provenance, comparison against the shipped prior) and four exports, including an air-gapped contribution bundle. Not implemented. |
| [Gaussian Splatting](proposals/gaussian_splatting.md) | Splat loading, rendering and editing. Not implemented; some decisions taken, the renderer plan revised for Open3D 0.20's MIT splat pipeline, and the core prerequisite (named attributes surviving undo) landed for `float`, `Point3f` and `int`. Revised 2026-12-09: a splat layer is a point cloud with one typed `GaussianSplat<D>` per-vertex attribute (in vcglib), so its fields never appear as scalars; every format reads into that type, and the SH degree is a load option. |
| [Integer Labels](proposals/integer_labels.md) | Decision 2 of Named Scalars: an integer label (LAS classification, a chart, a cluster) is a float scalar flagged categorical by its manifest, its loader or a new *Convert Scalar* filter, drawn with a categorical palette, and refused by default by the filters that do arithmetic on values: the flag's sources, a verdict for each scalar reader, and where the flag must survive. Settled 2026-12-03, split out of Named Scalars 2026-12-11; not implemented, tables to re-measure. |
| [Coral Branch Phenotyping](proposals/coral_branch_phenotyping.md) | Mapping table for porting Yuri Andraccio's curve-skeleton branch segmentation and measurement plugin (and its three vcglib additions, redone and landed 2026-09-28). Plugin not implemented; awaiting approval; `curve skeleton` approved, five issues open. |
| [CinoLib Port](proposals/cinolib_port.md) | Nine proposed surface filters in three stages: UV mapping, polyharmonic fields, topology and polygon tools; source-verified integration constraints and a deferred-candidate survey. Not implemented. |
| [Open3D RGB-D Reconstruction](proposals/open3d_scan_processing.md) | RGB-D sequence reconstruction with Open3D (odometry, pose refinement, TSDF integration of raster layers with a depth plane), plus the Open3D candidates deliberately not taken (alpha shape, Poisson, persisting the pose graph). Not implemented; its share of the vendored Open3D code is not yet traced. Phases 0-2 shipped as `filter_open3d` and are in history. |
| [Layer Selection Model](proposals/layer_selection_model.md) | Merging *visible* and *current* into one *selected* set with a last-selected member, from the Tarini and Callieri sessions: the 136-reference mapping table, seven open decisions and a seven-step staging. Not implemented; awaiting approval of the table and the names. |
| [Directional and Frame Fields](proposals/directional_port.md) | Ten proposed field synthesis, visualization, analysis, seamless parametrization and polygon remeshing filters, plus QuadWild and Instant Meshes consumers. Not implemented. |
| [DiWR through QRhi Compute](proposals/diwr_qrhi.md) | Feasibility of porting the CUDA DiWR reconstructor (joint orientation, area weight and confidence for unoriented, noisy point clouds, extracted by weighted Screened Poisson) to QRhi compute: a measured source inventory, what CUDA, Thrust and cudaKDTree leave to rewrite, and a first experiment. Assessed 2026-11-15; not implemented, nothing approved. |
| [TexMetro Reference Values](proposals/texmetro.md) | What remains of bringing TexMetro's metrics into `Measurement`: Stage 0, checking our numbers against JSON written by TexMetro itself (it cannot run on a Mac), six questions for its authors and one about publishing the gargoyle atlases. The script and its `--compare` are ready. Not implemented; stages 1 to 5 shipped 2026-10-23 to 26 (see `docs/texture_metrics.md`) and are in history. |
| [Scene I/O](proposals/scene_io.md) | What is left of reading and writing files that hold several layers, split out of USD Support 2026-12-11: where an imported layer comes from and in which frame, glTF scene export, E57 and 3MF as layers, cameras, and three USD checks (prim `purpose`, `usdchecker` in the tests, viewers). Not implemented. |
| [Load Options](proposals/load_options.md) | Options an importer declares with the filter parameter schema (its third client after filters and preferences), resolved from defaults and remembered choices, recorded in the `load_mesh` action and in Python, kept on the layer so *Reload* repeats them. Opening never asks: the layer loads with the defaults and *Reload with Options...* in its context menu reads the file again with others. STL's merge preference became the first option, `io_vcg`'s. Revives legacy MeshLab's `initPreOpenParameter` without its dialog on every load. Stage 1 implemented (2026-11-28); options in the project are not. |
| [Texture Resampling Coverage](proposals/texture_resampling_coverage.md) | What the resampling rule (every filter that changes texture coordinates carries the textures across) does not cover yet: eleven libigl, geogram, flat-plane and per-wedge-expression parametrizers that leave stale textures, the UV writers that need nothing, and three untested paths. Measured 2026-12-11; not implemented. |
| [LAS Extensions](proposals/las_extensions.md) | What LAS/LAZ Support left, split out 2026-12-11: LAS 1.4 extra bytes (normals among them) and the coordinate system's round trip, both waiting on per-layer format metadata; edge of flight line and scanner channel; COPC level of detail (optional); a real airborne tile in the test data. Not implemented. |
| [DXF and DWG Support](proposals/dxf_dwg_support.md) | Reading DXF and DWG and writing DXF through libdxfrw (GPL-2.0-or-later, despite the vcpkg port's `GPL-2.0-only`) in a new `io_dxf`: the entity mapping, blocks flattened, DXF layers kept as a per-face label, faces written as `3DFACE`. Measured on the pinned port: DXF mesh entities sound, polyface writing broken, a real AutoCAD 2013 DWG failed to read; DWG gated on an upstream-master bump. Proposed 2026-12-10. |
| [Shape Correspondence by Functional Maps](proposals/shape_correspondence.md) | Dense correspondence between two layers that are neither aligned nor the same shape, through the ReMatching pipeline: remesh both to a few thousand vertices (implemented 2026-12-11 as *Remesh by Intrinsic Delaunay Sampling (ReMatching)*, vendored MIT core), ZoomOut on libigl's Laplacian eigenvectors, extension to the original vertices by closest-point projection; then attributes pulled through it pointwise or spectrally. Open: the initial map, a stored or stateless map, the eigensolver. Proposed 2026-12-11. |
| [Attribute Preservation](proposals/attribute_preservation.md) | What a filter that changes connectivity does to the attributes it did not compute: computed (`outputModifies`), kept or carried (the default), or dropped (`outputDrops`, applied by the framework), never junk. Measured on the 54 in-place `FV` filters, then implemented 2026-12-12: vcglib interpolation and copying of named attributes, `AttributeTransfer` for rebuilt surfaces, the smoke tier's `keepsOrDropsAttributes`. |
| [Asset Downloads](proposals/asset_downloads.md) | Stage 3 of Environment Lighting, split out 2026-12-11: a catalogue of assets MeshLab knows but does not ship and one module that downloads them into the per-user asset folder on the user's click, checksum-verified; Debevec's light probes first (no redistribution), neural-network weights next. Also the furnace and rotation render probes stages 1 and 2 left uncommitted. Not implemented. |
| [Non-Rigid Registration](proposals/nonrigid_registration.md) | Palma et al. 2018's patch-wise non-rigid registration, bending one mesh onto a reference without changing its connectivity, ported to vcglib behind one filter. Not implemented; the plan awaits approval. The vcglib prerequisite (`AlignPair::align` over any face index, a stateless `PointMatchingScale`) landed 2026-12-08. |
| [Coarse Alignment Methods](proposals/coarse_alignment_methods.md) | OpenGR's congruent-set matching (Super4PCS, 4PCS, 3PCS) as the first-pose step of the multi-scan aligners, today FPFH-only: a registry of coarse methods next to `AlignmentLayers`, listed through an `@coarseAligners` enum source, recommended over a direct Open3D-to-OpenGR call. Proposed 2026-12-06. |

## History

| Document | Records |
| --- | --- |
| [Bas-Relief from a 3D View](history/bas_relief.md) | The four implemented filters, fitted camera and depth sampling, shared clipping, and multigrid integration. Completed 2026-12-04. |
| [Filter Classification](history/filter_classification.md) | The 2026-07-29 pass-1 migration of 272 filters. |
| [Filter Names](history/filter_names.md) | The pass-1 renaming rounds, verb by verb, with the rulings made along the way. |
| [Category Migration](history/category_migration.md) | The 32 old `menuPath` values mapped onto the category ontology, and the search change that made dropping category prefixes safe. |
| [Plugin Reorganization](history/plugin_reorganization.md) | The 2026-08 plan to fold the filter plugins into user-facing families, with its mapping table and rulings; not carried out. |
| [Pass 2 Identifier Map](history/pass2_identifier_map.md) | The `id` / `pythonName` mapping applied 2026-09-03. |
| [Repository Rename](history/repository_rename.md) | The QMeshLab → meshlab2 rename, six surfaces in five phases, applied 2026-09-13. |
| [Layer Naming](history/layer_naming.md) | The 87 layer-creating filters, measured before and after, applied 2026-09-19. |
| [Geogram Port](history/geogram_port.md) | The `filter_geogram` plugin: four phases, eight rulings and four measured corrections, completed 2026-09-20; the one deferred item, the OpenSCAD compiler, was dropped 2026-11-26. |
| [OpenSCAD CSG](history/openscad_csg.md) | One filter that would have exposed geogram's OpenSCAD-subset compiler to build a mesh from a script. Split out of the geogram port, then dropped 2026-11-26 as not useful enough; never implemented. |
| [Clipping Plane](history/clipping_plane.md) | Replacing the near-plane cutting trick with a real plane in the shaders: the OpenGL 3.2 floor and the measurements behind it, applied 2026-09-24. |
| [Selection Scope Audit](history/selection_scope_audit.md) | The 50 filters that honour a selection, measured, and their migration to one framework `selectedOnly` with a single contract; eleven defects fixed, applied 2026-09-28. |
| [Transform Result Audit](history/transform_result_audit.md) | The 20 filters that write a layer matrix, and the migration of nine Freeze Matrix toggles and five alignments to one framework *Assign matrix* / *Bake positions* choice; the ignored `compose` and the camera filters' double move fixed, applied 2026-09-29. |
| [Citations to References](history/citations_to_references.md) | The 31 descriptions that typed their papers out, moved to the manifests' `references` with Crossref evidence; three citations corrected, applied 2026-10-30. |
| [Project Persistence](history/project_persistence.md) | How the user's work reaches the disk: a stored state for layers, textures and planes kept outside undo and shown as one mark in the layer panel; texture filters that write no file; Save Texture and Rename Texture; project save by stored state under unique names; the document folder. The 39-row mapping table and eleven decisions, applied 2026-10-31 in five stages. |
| [Two-Layer Filters](history/two_layer_filters.md) | The rule that a filter reading two layers and changing one changes the current layer: the 25 filters measured, the 15 migrated (five had written the other layer), *Transfer Texture from Another Layer* split out, five aligner and transfer renames, and `selectionScopeMesh` removed. Applied 2026-11-01 in three stages. |
| [Face Scalar from Rasters](history/face_scalar_from_rasters.md) | Turning *Compute Face Scalar from Raster Coverage* into a measure of how well a photo set covers each face: count, best resolution in pixels per unit, best angle; the majority-of-three-interior-points visibility rule; the 8-row mapping table, and the measured sensitivity of the absolute depth tolerance. Applied 2026-11-01. |
| [Raster Alignment](history/raster_alignment.md) | Stage 3 of the lens model: old MeshLab's three alignment plugins (10,846 lines, a 9-row table) replaced by about 1,700 lines with their comments, carried out in four stages: point correspondences with `vcg::ShotResection`, the drag-to-pair tool in the raster view, mutual information on a CPU rendering, and Dellepiane and Scopigno's global refinement, ported from the paper where it and the old code disagree. The measurements behind each stage, the false maximum of the normal map on a real scan, and the nine decisions. Applied 2026-11-03. |
| [Texture Consolidation](history/texture_consolidation.md) | Liu, Wang, Kim and Kazhdan's registration-and-stitching texture builder as a second *Transfer Color from Visible Rasters to Texture*, run as three helper programs from a recursive submodule on four forks. The measured upstream, the camera conversion and its test, two out-of-bounds reads and an uninitialized read that had corrupted every texture, the scheduling fixes that made the pipeline repeatable, the stitcher's compile cost cut from 151 s to 57 s, and the move of the Linux build to Ubuntu 24.04. Completed 2026-11-07; what is still open, the upstream pull requests among it, is in `plugins/filter_texture_consolidation/UPSTREAM.md`. |
| [Documentation Reorganization](history/documentation_reorganization.md) | The 139-section mapping table that gave each reference document one audience: UI behaviour to User Interface, third-party policy to its own document, finished migrations here, unbuilt designs to proposals, duplicates merged. Moves and trims applied 2026-11-15. |
| [Folding the pymeshlab2 Wheel](history/pymeshlab_merge.md) | Retiring the separate `pymeshlab2` repository and building the wheel here: the 23-file mapping table, the in-app facade renamed from `pymeshlab` to `pymeshlab2`, vcpkg's `python3` port hijacking `find_package(Python)`, and the wheels joining `release.yml`. Completed 2026-11-22 with the `2026.11` release; the old repository is archived. |
| [Filter Search](history/filter_search.md) | The proposal behind word-start matching, one-way search aliases and five-level ranking, implemented 2026-10-30: the old search measured, the first alias table and the 24 reference queries. How it works now is in User Interface. |
| [Orthographic Camera](history/orthographic_camera.md) | The orthographic projection for the view and every camera consumer, in five stages (2026-10): the visible-height invariant, the 45-row mapping table, and the vcglib `GetMatrix` and `GetFrustum` fixes with their measurements. How it works now is in Rendering. |
| [Camera Lens Model](history/camera_lens_model.md) | Lens distortion behind a hard boundary, implemented 2026-11-02: vcglib's old radial model and old MeshLab audited and removed (a 14-row table), the Brown-Conrady lens on rasters (an 11-row table), and native COLMAP import. How it works now is in Data Model. |
| [Local Flattening](history/local_flattening.md) | Pietroni et al.'s local flattening operator, steps 1 to 5, implemented 2026-11-15 to 17: why its equation 1 needs a conformal energy, the decisions, the `PoissonSolver` clean-up and the measurements on cylinders and scans. The rules are in vcglib's `local_flattening.h` and the filter's description. |
| [Edge Support, Stages 1-3](history/edge_support.md) | The proposal as it stood when stages 1-3 shipped (2026-09-16): per-edge colour and scalar, the edge expression and colorize filters, selected edges in the overlay, stamped isocontour levels. |
| [Edge Support, Stage 4 and Edge Selection](history/edge_support_completion.md) | The rest of the proposal, closed 2026-12-01: the polyline colorize, transfer and custom-attribute filters (2026-11-26), arc length along a chain, the edge option of the set-operation filters, the rubber band's edge mode limited to polylines, *Remove Selected Edges* and *Touching* (2026-11-27 to 28), and the questions left open. |
| [Open3D Scan Processing, Phases 0-2](history/open3d_scan_processing.md) | The proposal behind `filter_open3d` (2026-10-14 to 10-30): the VTK build route rejected, the 116-file vendored subset and its three cuts, and the measurements behind the registration filters' choices (FGR's orientation limit, sequential chaining, restart, `absperc` lengths). |
| [TexMetro, Stages 1-5](history/texmetro.md) | The case for CPU metrics and a deterministic texel rasterizer in vcglib over vendoring TexMetro or a QRhi raster, the measurements behind it, the 68-key mapping, the quirks of TexMetro's code, and stages 1 to 5 as shipped 2026-10-23 to 26. |
| [Texture Signal Processing Filters](history/texture_signal_processing.md) | The plan behind `filter_texture_signal_processing`'s nine filters (seam repair and dilation, smoothing and sharpening, inpainting, detail transfer, per-face curvature, line-integral convolution, reaction-diffusion), in process on a fork of TSP: the stage-0 memory and crash findings, the upstream pull requests, and *Detail Size* and *Pattern Size* as lengths. Implemented 2026-11-12 to 14; source-aware stitching not pursued. |
| [CGAL Point Set Processing](history/cgal_point_set_processing.md) | Seventeen point-cloud filters from CGAL's Point Set Processing package and OpenGR in three stages (jet and bilateral smoothing, jet and Voronoi-covariance normals, feature edges, WLOP; hierarchy and grid simplification, edge-aware refinement, clusters, outliers, Poisson elimination, scanline orientation of LIDAR normals; plane detection and structuring; the *Congruent Point Sets* aligners), and the `@pointSpacing` bound token, measured at 0.14 s per million points. Implemented 2026-12-03 to 06; the plan's departures recorded. |
| [Named Scalars](history/scalar_fields.md) | Any number of named scalars per vertex, face and edge, one of each kind current and held in `Q()`, so readers and the renderer did not change: the `scalarOutputs` manifest field, mapping tables for the 49 declared writers, 13 readers and 21 undeclared users, undo, PLY, LAS, E57, USD, Python and expressions by name, in four stages implemented 2026-12-02 and 03; the four decisions. How it works now is in Data Model. |
| [USD Support](history/usd_support.md) | Reading and writing USD through LightUSD (a pinned submodule; OpenUSD's vcpkg port is shared-only): stage 0 measured LightUSD 1.0's `next` core, stage 1 the flattened import and one-layer export (2026-11-27), stage 2 the scene interface with *Import Layers* and *Export Visible Layers*, stage 3 the material model shared with glTF, every input kept and written back (2026-11-28). How it works now is in Data Model; what is left, in Scene I/O. |
| [Texture Resampling](history/texture_resampling.md) | Parametrization separated from resampling: one texture numbering, one resampler in vcglib (`TextureResampling`) and its MeshLab adapter carrying every map of every material with tangent-space normals re-expressed, ten filters moved onto it behind *Resample textures*, *Transfer Texture from Another Layer* by *Same faces*, and the leftovers removed. Implemented 2026-11-28 and 29; how it works now is in Data Model. |
| [Environment Lighting](history/environment_lighting.md) | Image-based lighting from equirectangular `.hdr` maps: the per-user asset folder (`AppDataLocation`), the registry, five shipped CC0 maps, environment backgrounds with exposure and tone mapping (stage 1), and the PBR material replaced by metallic-roughness GGX lit by SH irradiance and a pre-filtered cube map, with multiple-scattering compensation (stage 2). Implemented 2026-11-30; how it works now is in Rendering, the downloads in Asset Downloads. |
| [LAS/LAZ Support](history/las_support.md) | The document origin kept in double precision, subtracted before the float conversion (measured: an E57 grid 1 mm apart at UTM coordinates collapsed to 4 × 1 positions), for E57 on 2026-11-28; `io_las` reading LAS 1.0–1.4 and LAZ through LASzip and writing 1.2 or 1.4, with a point budget, Keep GPS time and one load option per field, 2026-11-29. How it works now is in Data Model; what is left, in LAS Extensions. |
| [Closing Shipped Proposals](history/proposal_closure_2026_12.md) | The 7-row mapping table of 2026-12-11 that moved one proposal whole to history, split five (shipped part here, live remainder to a new proposal) and kept one: the evidence and tests behind each verdict, where plan and code differed, and the reference text written before each move. |
