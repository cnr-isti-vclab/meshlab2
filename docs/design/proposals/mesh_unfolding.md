# Mesh Unfolding for Papercraft

Status: proposed 2026-12-17 and revised the same day after a review against the existing code. Literature surveyed and the EvoDevelop source and bundled executable audited. Stage 0 (the author's solver built headless and measured) and Stage 1 (*Parametrize by Rigid Unfolding*, in `filter_unfolding`) done 2026-12-17, Stages 2a to 2c the same day, 3a (*Parametrize by Approximate Unfolding (Surface Flows)*) on 2026-12-18 and 2e (compaction) on 2026-12-19, see their records; 2d on 2026-12-22; 3b and 3c pending. Target: meshes up to about 2,000 faces.

MeshLab should unfold a triangular mesh into paper patterns whose 2D triangles have the same edge lengths as their 3D counterparts. Start with one filter that searches for a single connected net and can split it into several pieces at the user's option. Later filters can approximate the 3D surface when a simpler pattern matters more than exact reproduction of the input.

## Goal and scope

The first filter takes one orientable, edge- and vertex-manifold triangle mesh. It unfolds faces rigidly along existing edges. **Single net** searches for one connected, overlap-free piece within a time budget. **Allow multiple pieces** attempts the same search per connected component and, when needed, adds cuts to the best layout found. Single-net mode requires one connected input component. Degenerate triangles, non-manifold input and inconsistent orientation that cannot be repaired by reorienting faces are reported before the search.

An isometric unfolding preserves the triangle metric. A usable net also has no positive-area overlap between faces and can be cut out as a planar piece. A nonzero angle defect at an interior vertex forces a cut through that vertex for rigid unfolding. With approximation enabled in a later filter, measure the change in 3D geometry separately from distortion between the resulting 3D mesh and its 2D pattern.

### What MeshLab already has

- **The every-edge-cut extreme.** *Parametrize by Trivial Per-Triangle Layout* with the *Isometric* method lays every face flat with its true edge lengths and packs them with one common scale, through vcglib's `Triangle2Packer`. It is a rigid unfolding in which every edge is cut. It is the baseline the search has to beat on piece count, and the layout a multi-piece run degrades to in the worst case.
- **Injectivity measures**, from the TexMetro port (`docs/texture_metrics.md`). Local injectivity is exact: `nfolds` in *Measure UV Mapping* and *Select Folded UV Faces* compare each face's UV orientation with its island's. Global injectivity is measured on texels: `overwrittenTexels` and `lostTexels` in *Measure Texel Coverage*, and *Select Overlapping UV Faces* for the faces behind them. A texel is covered when its centre lies inside a triangle, and a centre exactly on a shared edge goes to one triangle only. So edge contact is not counted, and containment is. These measures become the independent acceptance check (see Stages).
- **Seam extraction.** *Create Polyline from UV Seams* already finds the edges whose two sides have different UV corners.

## Algorithm candidates

The first group comes from §3 of [Unfolding Polyhedra via Tabu Search](https://doi.org/10.1007/s00371-024-03395-2), plus the paper's own solver and its initializer.

| Algorithm | Role in MeshLab | Source and integration |
| --- | --- | --- |
| Zawallich, [Tabu Search](https://doi.org/10.1007/s00371-024-03395-2), 2025 | First single-net backend. Reattach subtrees of the face dual spanning tree to remove collisions. Re-root and restart within the search budget. | [C++ source](https://github.com/LZaw/Unfolding) with a headless build, Eigen and libigl. The README grants broad use of its own code and asks for a citation in scientific work. Submodules carry separate terms. |
| Schlickenrieder, Steepest Edge Unfolding, 1997 | Seed and restart the tabu search with different cut directions. Haenselmann and Effelsberg's [face-ordering heuristics](https://doi.org/10.1007/s00530-012-0273-1) supply alternative seeds for comparison. | §4.2 of the Tabu Search paper describes the initializer used there. Reuse the implementation where practical. |
| Straub and Prautzsch, [Optimized Cut-Out Sheets](https://doi.org/10.5445/IR/1000025577), 2011 | Multi-piece fallback. Split the unfold tree at additional edges until each piece is overlap-free. Their sheet-packing and glue-tab stages also inform export. | Implement from the report using the same rigid unfolding and overlap code as Tabu Search. |
| Xi et al., [Learning to Segment and Unfold from Failures](https://doi.org/10.1016/j.cag.2016.05.022), 2016 | Later multi-piece backend if seam placement and assembly quality justify joint segmentation and unfolding. | The paper uses overlaps in attempted unfoldings to guide segmentation. A reusable author implementation was not located. |
| Takahashi et al., [Optimized Topological Surgery](https://doi.org/10.1111/j.1467-8659.2011.02053.x), 2011 | Benchmark genetic stitching and study its matching seam labels. It found a net on a through-hole example where Tabu Search failed. | [C++ sample](https://yun-vis.net/assets/projects/unfolding/index-e.html) uses OpenGL, OpenCV, CGAL, Boost Graph and GSL. Redistribution terms for the sample remain unverified. |
| Korpitsch et al., [Simulated Annealing and Glue Tabs](https://doi.org/10.24132/JWSCG.2020.28.6), 2020 | Benchmark the solver if needed. The selective glue tabs and assembly cues are the immediate fabrication candidates. | Zawallich used the supplemental C++ solver and reported better single-net results for Tabu Search in his comparison. Reuse terms for the supplemental code remain unverified. |

AutoCuts and Boundary First Flattening are comparison points for seam placement and UV quality. Origamizer addresses fold-only construction, and the continuous-folding papers address the 3D motion of assembly. These are separate from the first filter's planar layout problem.

### Surface approximation

| Algorithm | Proposed use |
| --- | --- |
| Mitani and Suzuki, [Strip-Based Approximate Unfolding](https://doi.org/10.1145/1015706.1015711), 2004 | First candidate for bendable strips. Approximate the input with triangle strips having no interior vertices, unfold each strip rigidly and check for overlap. |
| Stein et al., [Developability of Triangle Meshes](https://doi.org/10.1145/3197517.3201303), 2018 | Evaluate the [C++ prototype](https://github.com/odedstein/DevelopabilityOfTriangleMeshes) as a geometry filter. The paper's fabrication example uses additional cuts to resolve layout overlaps. |
| Shatz et al., [Paper Craft Models from Meshes](https://doi.org/10.1007/s00371-006-0067-6), 2006, and Ion et al., [Developable Wrapping](https://doi.org/10.1145/3414685.3417835), 2020 | Longer-term candidates for broader panels. Shatz et al. use conical and cylindrical pieces. Ion et al. fit developable patches and let the user trade panel count against shape fidelity. |
| Zhao et al., [Evolutionary Piecewise Developable Approximations](https://doi.org/10.1145/3592140), 2023 | Segmentation benchmark and conditional port candidate. The evolutionary search chooses seams using conformal distortion as a proxy for 3D approximation error, alongside patch count, boundary length and penalties for small or narrow patches. The paper describes subsequent 3D deformation. The released EvoDevelop implementation stops at segmentation. The [authors' project page](https://ustc-gcl-f.github.io/projects/EvolutionaryDevelop/EvoDevelop.html) provides code and data. |
| Zawallich and Pajarola, [Surface Flows](https://doi.org/10.1111/cgf.15031), 2024 | First geometry-changing extension for a single net. Deform the mesh, find a net and reverse the deformation while retaining an overlap-free layout. The code shares the Tabu Search repository. Begin with the paper's genus-zero triangular manifold input. |
| Zawallich and Pajarola, [Progressive Mesh Approximation](https://arxiv.org/abs/2405.07922), 2024 preprint | Candidate when topology and resolution may change. It couples edge collapses with the unfolding search. Use MeshLab's existing quadric simplification as a baseline before evaluating the coupled method. |
| Baharami et al., [Fabricable Discretized Ruled Surfaces](https://doi.org/10.1145/3734519), 2025 | Reference for a small number of bendable panels with long rulings. Deformation and final remeshing yield discrete developable panels with isometric flattenings. Evaluate after the strip prototype if panel fabrication remains a priority. |

### EvoDevelop release audit (2026-12-17)

- **Outputs.** `main.cpp` uniformly rescales the input and calls `Evolution::Run`. The latter applies the winning seam set, computes per-face patch labels, and writes `output_seg.txt` and `output_mesh.obj`. The OBJ contains the normalized input geometry. The supplied Windows executable and PDB match by GUID and age, and disassembly confirms the same export path. This was static verification. No Windows run or rebuild was performed.
- **License and build.** The archive and first-party sources provide no redistribution grant, and the project page gives a copyright notice and warranty disclaimer. Obtain explicit permission before vendoring EvoDevelop. Its Visual Studio 2019 x64 build uses MSVC v142, the Windows 10 SDK and OpenMP. It bundles Eigen 3.4.0 headers and OpenMesh 9.0.0 headers with Windows Core and Tools libraries. The corresponding header notices are MPL-2.0 and BSD-3-Clause.
- **Port boundary.** If permission is obtained, replace the Windows command-line and file interface with an in-memory adapter to the OpenMesh backend. Return per-face patch IDs and explicit seam edges. A cut can have the same patch ID on both sides, so labels alone can lose seam information. Implement the 3D deformation and 2D flattening as a separate stage that consumes the partition and seam graph.

## MeshLab integration

The proposed filter name is **Parametrize by Rigid Unfolding**. `Parametrize` is the lexicon's verb for creating UVs, and `Unwrap` and `Flatten` are rejected synonyms in [vocabulary.md](../vocabulary.md). "Papercraft" describes the purpose, which belongs in the help and the tags, not in the name. Use MeshLab's existing joint 3D and parametrization workflow for inspection. For a textured result, follow the project's [texture resampling proposal](texture_resampling_coverage.md) and check the current rule before wiring the output.

### Representation

The result is the input mesh with per-wedge UVs, so a cut gives a vertex several planar positions. No other attribute is needed. A cut edge is an edge whose two sides have different UV corners, as *Create Polyline from UV Seams* already finds. The two copies of a cut are paired by the 3D edge they come from. The fold direction of an uncut edge comes from the signed dihedral angle of the 3D mesh, computed at export. All of this is derived data, so it survives undo and saving without a new data-model attribute. Source face correspondence is the identity, because the faces are not changed.

The UVs follow the MeshLab convention and are normalized to the unit square. A paper pattern also needs the layout at true size. The SVG export (Stage 2) reads the UVs together with the common scale, which the filter reports in `outputValues`. It also builds the planar layer from the two. None of the existing packers works at a fixed scale: `RectPacker`, `RasterizedOutline2Packer` and `Triangle2Packer` all choose the scale that fills a container of a given size in pixels. Placing pieces at scale 1 on a page of a given size is new packing code for Stage 2, and it belongs in vcglib.

### Where the code goes

Everything except the document plumbing is general mesh code with no dependency on Qt, the GPU or the document: rigidly placing a face spanning tree, Steepest Edge seeding, the tabu moves, the 2D overlap test and the Straub–Prautzsch path cut. Per the project rule it belongs in vcglib, with the filter as a thin adapter for the parameter schema, progress, undo, `outputValues` and Python. Read vcglib's existing adjacency and geometric predicates before adding shared primitives: `intersection2.h` already has the segment–segment and point-in-triangle tests that a triangle–triangle overlap test is built from.

The author's solver is the Stage 0 baseline either way. If an in-process implementation cannot match its success rate on the benchmark, vendor it as an `upstream/` tree beside the vcglib one, as a second backend. Vendoring would pin its revision and record the subset, license notice, dependencies and patches in its provenance file. Keep upstream's viewer out of the integration and use the project's dependencies where compatible.

### Overlap during the search, and after it

Treat a layout as a forest of rigidly placed faces. In multi-piece mode, cutting an edge on the path between the two nodes of an overlapping pair disconnects that pair. Continue until no positive-area overlap remains within any tree, then place the pieces so they are disjoint in the planar output.

The search and the acceptance check need different tests:

- **During the search**, the solver needs to know *which pairs* of faces overlap, because a cut goes on the path between them. It re-checks after every move, thousands of times per run. That requires a pairwise 2D triangle overlap test behind a spatial grid, updated incrementally as subtrees move. It must catch containment as well as crossing edges, and it must not count contact along an edge or at a vertex. The two copies of a cut edge can lie exactly against each other, which is legal.
- **After the search**, use the existing TexMetro measures as an independent check, which shares no code with the search: `nfolds == 0` (*Measure UV Mapping*) and `overwrittenTexels == 0` (*Measure Texel Coverage*). Rasterize at a resolution tied to the cutting tolerance at the printed scale, for example 0.1 mm. An overlap below one texel is then below what scissors or a plotter can resolve. Confirm that the shared-edge rule also holds for the coincident copies of a cut edge, which share a position but not a topological edge. Between packed pieces, `texelClashes` is governed by the packing gap.

## Stage 0 record (2026-12-17)

**Target size.** Meshes up to about 2,000 faces. Paper models do not need more, and the search does not reach a net within a minute beyond that.

**Build.** [LZaw/Unfolding](https://github.com/LZaw/Unfolding) at `1e0fd1f` (2024-05-17), built headless (`WITH_FRONTEND=OFF`, Release) on macOS arm64 with Apple clang:
- libigl at its pinned submodule commit `79dc4f6` (2022-01-09), header-only. The vcpkg libigl 2.6.0 does not fit: `decimate` changed signature, and the port does not install `raytri.c`.
- vcpkg's Eigen 3.4 in place of the pinned Eigen.
- Homebrew `libomp` for OpenMP.
- Spectra is needed only by the GUI.

The repository has no LICENSE file. Its README grants use of its own code "as you like", asks for a citation of the fitting paper in scientific work, and leaves the submodules to their own licenses.

**Patches.** None to the algorithm. Two to `main-cli.cpp`:
- **A bug fix.** The README's `TU` method is mapped to solver 4, which prints *Method not supported yet*. The tabu solver is case 3, so as published the command line never runs the tabu search.
- **A measurement dump.** The 2D layout is written as per-wedge UVs, so that MeshLab can check the net.

**What the code is.** About 2,200 lines cover the tabu search: the tabu solver, the collision detector, the unfold tree, and the Steepest Edge unfolder. libigl is used only to read and write meshes, and for `decimate` in the approximation flows.

**Limits found:**
- **Open meshes are not accepted.** A mesh with holes crashes on load with an uncaught `std::out_of_range`.
- **No repeatable seed.** The solver calls `srand(time(nullptr))`, so two runs started in the same second repeat each other, and runs cannot be reproduced.
- **The time budget is not strict.** One 60 s run took 92 s.
- **The collision test is not exact.** `Polygon2D::intersects` reports two faces as colliding only when an edge of one crosses an edge of the other, after each edge is shortened by 1/1024 at both ends. It has no containment test, and it misses overlap near a vertex.

**Baseline.** Tabu search (`TU`), 3 runs per mesh, 60 s budget. The meshes were generated with MeshLab. The bunny and gargoyle were simplified with quadric edge collapse, and the bunny's holes were closed. Thingi10k is not available locally.

| Mesh | Faces | Initial collisions | Solved | Time |
| --- | --- | --- | --- | --- |
| Platonic solids, spheres | 4–5,120 | 0 | 3/3 | < 0.1 s: Steepest Edge alone is overlap-free |
| Bunny (closed) | 510 | 729–1,096 | 3/3 | 0.4–0.9 s |
| Torus | 576 | 578–755 | 3/3 | 0.2–0.4 s |
| Gargoyle | 1,000 | 2,400–2,792 | 3/3 | 5–8 s |
| Bunny (closed) | 1,018 | 1,186–1,733 | 3/3 | 1.7–6.8 s |
| Bunny (closed) | 2,032 | 2,892–4,576 | 3/3 | 37–59 s |
| Gargoyle | 5,000 | 14,820–18,039 | 0/3 | budget exceeded |
| Bunny (closed) | 5,058 | 7,243–8,843 | 0/3 | budget exceeded |

**Independent check of the solved nets.** One run per mesh was checked with the TexMetro measures, the UVs normalized to the net's extent and measured at 4096²:
- All 12 nets are one chart.
- `nfolds` is 0.
- 2D edge lengths match 3D to a relative 3·10⁻⁴.
- `overwrittenTexels` is 0, except on the two larger bunnies: 2 texels at 1,018 faces and 43 at 2,032.

An exact pairwise clip of all face pairs confirms real positive-area overlaps in those two nets, all partial and none contained: 4 pairs at 1,018 faces, and 14 pairs at 2,032, the largest 22.8 texel², about 1% of the face. The torus, the 1,000-face gargoyle and the spheres are exactly clean. So the solver's *Successfully solved* does not guarantee an overlap-free net on concave models, which is the blind spot of its collision test.

**Consequences for Stage 1:**
- The search can be taken as it is.
- The collision test must be replaced by an exact one with containment, as proposed above.
- Open meshes and a seed need adding.
- Checking every net with `overwrittenTexels`, as the acceptance column requires, would have caught every defect found here.

## Stage 1 record (2026-12-17)

**Filter.** *Parametrize by Rigid Unfolding* (`parametrize_by_rigid_unfolding`, Parametrization/UV Creation) in the new plugin `filter_unfolding`. Parameters: *Allow Multiple Pieces*, *Time Budget* (60 s, wall clock), *Random Seed*, *Atlas Size* and *Gutter* for placing pieces, *Resample Textures*. Output values: `pieces`, `single_net`, `overlapping_pairs_after_search`, `extra_cuts`, `iterations`, `search_seconds`, `uv_scale`.

**What went where.** The plan put the search itself in vcglib, with the author's solver as a fallback backend. Stage 0 showed the search can be taken as it is, and the repository has had no commit since May 2024, so it is vendored instead, as `plugins/filter_unfolding/upstream/` (63 files of `1e0fd1f`; subset, licence and patches in its `UPSTREAM.md`). What is new and general went to vcglib:
- `TriangleTriangleOverlap2D` (`vcg/space/intersection2.h`): whether two triangles' interiors overlap, by separating axes with a tolerance; contact along an edge or at a vertex is not an overlap, containment is.
- `Triangle2Net` (`vcg/space/triangle2_net.h`): the overlapping pairs of a set of triangles by a sweep over their bounding boxes, and the multi-piece fallback, which cuts the hinge halfway along the tree path between each overlapping pair until no piece overlaps itself.

**Patches to the solver**, each closing a Stage 0 limit:
- The collision test calls `TriangleTriangleOverlap2D`.
- Open meshes: a boundary edge is no longer looked up as a hinge.
- A stop check, asked between steps and on every rung of a step, carries the wall-clock budget, the progress bar and cancellation.
- Faces that the steepest-edge cuts separate from the root, common on open meshes, are attached only to a face already in the tree, with the transformation the right way round. Upstream could close a rootless cycle, on which the search looped forever, and laid those faces out with the wrong shape.
- libigl is not needed; output goes to standard error.

The seed is `std::srand` under a global lock, because the solver keeps its state in static members. A seed repeats a run on one platform (tested), not across C libraries.

**The adapter**, in order:
1. Refuse faces with no area, non-manifold input and inconsistent orientation.
2. Split the mesh into connected components and unfold each one.
3. Read every face's placed triangle and its hinge.
4. Recheck overlaps with `Triangle2Net::OverlappingPairs`. If any are left, split the net, or with one piece required, refuse with *No net found within the search budget*.
5. Mirror back any piece laid out mirrored.
6. Pack the pieces' convex hulls with `uvpacker` (oriented rectangles, gutter in texels) at one common scale.
7. Write per-wedge UVs, resample textures, and mark the geometry changed.

**Tests.** `FilterTests::rigidUnfoldingLaysOutCongruentPieces` checks the layouts for:
- a cube;
- an open half sphere;
- a 256-face torus without search (17 pieces, from 250 overlapping pairs), refused when one piece is required, and searched (one net after 141 steps, 0.02 s, then repeated exactly with the same seed);
- two cubes (refused when one piece is required, otherwise 2 pieces).

Every layout is checked with measures that share no code with the filter:
- every edge at one common scale, to 10⁻⁴;
- no mirrored face, everything inside the unit square;
- *Select Overlapping UV Faces* at 4096² finds nothing;
- *Measure UV Mapping* counts exactly `pieces` islands, with `nfolds` 0.

The descriptor and smoke tests pass; the filter runs on the bare rung in about 40 ms.

**End to end**, through `--script` on the Stage 0 meshes (seed 1, 60 s, one piece required first; multiple pieces allowed when that fails), measured afterwards at 4096²:

| Mesh | Faces | Result | Search | Stage 0 (same budget) |
| --- | --- | --- | --- | --- |
| Tetrahedron, dodecahedron, sphere | 4–1,280 | 1 net | none needed | 1 net |
| Torus | 576 | 1 net | 379 steps, 0.2 s | 0.2–0.4 s |
| Gargoyle | 1,000 | 1 net | 875 steps, 2.6 s | 5–8 s |
| Bunny (closed) | 1,018 | 1 net | 1,227 steps, 2.9 s | 1.7–6.8 s, 4 overlapping pairs left |
| Bunny (closed) | 2,032 | 1 net | 4,504 steps, 38 s | 37–59 s, 14 overlapping pairs left |
| Bunny (open) | 1,000 | 1 net | 720 steps, 1.5 s | crashed |
| Bunny (open) | 2,000 | 1 net | 4,680 steps, 50 s | crashed |
| Gargoyle | 5,000 | refused after 60.1 s with 3,032 pairs left; with pieces allowed, 301 pieces | 60.0 s | budget overrun to 92 s |

Every layout produced has one island per piece (*Measure UV Mapping*), `nfolds` 0, `overwrittenTexels` 0 and no face found by *Select Overlapping UV Faces*. The 301 pieces of the 5,000-face gargoyle show the limit of the halfway cut: it separates each pair but does not minimize the count, a candidate for later work.

## Stage 2 design (2026-12-17)

Turning a UV layout into a paper pattern does not depend on how the layout was made, so Stage 2 is split from the unfolding:

- **Geometry, in vcglib** (`vcg/complex/algorithms/parametrization/uv_pattern.h`), for any mesh with per-wedge UVs:
  - every side of every face is classified as a mesh border (cut, no partner), a seam (cut, with the partner side across the same 3D edge) or a fold (inside a chart, with its signed dihedral angle);
  - seam pairs get matched labels;
  - each chart gets its UV-per-3D-length scale and its stretch, so a true-size export can tell an isometric chart from a distorted one;
  - glue tabs: a trapezoid outside one side of each seam pair, tried full size, then shorter, then on the partner side, and dropped (and reported) when it overlaps its own chart or another tab on every try.
- **Page packing at a fixed scale, in vcglib** (`RectPacker`, `PolyPacker`): the charts with their tabs, at true size, on as few pages of a given size as the existing multi-container packer (`PackIntMulti`) needs.
- **SVG writing, in MeshLab**: *Export UV Flat Pattern to SVG*, with the drawing conventions (line styles, label font, page margins).
- The printed side is the outside of the surface (faces counter-clockwise in UV). A convex edge, with a positive dihedral angle, is folded away from the viewer: a mountain fold; a concave one is a valley fold.

**2a record (2026-12-17).** In vcglib:
- `tri::UVPattern` (`vcg/complex/algorithms/parametrization/uv_pattern.h`): `Analyse` and `PlaceTabs`, reusing `UpdateTopology::IsTexCoordSeam`, `UV_Utils::PerWedgeCharts` and `face::DihedralAngleRad`.
- `RectPacker::PackOnPages` and `PolyPacker::PackOnPagesAsObjectOrientedRect`: about 40 lines over `PackIntMulti`, which already packed at a fixed scale into a given number of containers. The page count goes up from the area bound until everything fits.

Checked standalone (clang, `-Wall -Wextra`, no new warnings):
- On a unit cube unfolded by hand into a cross: 1 chart, 7 seam pairs with matched labels and equal lengths, 11 folds of which the 5 hinges are convex at 90 degrees, scale 1 and no stretch.
- On the same net with its top removed: 4 border sides.
- Tabs at 0.3 and 1.5 times the edge: 7 placed, none overlapping the chart or each other.
- Twenty 60 mm squares on A4 with 5 mm spacing: 2 pages, every square inside its page and the spacing apart. A piece longer than the page returns 0 pages.

The fallbacks (half height, partner side, no tab) were not reached by the cross net, which has no concave notch deep enough; they are left for the 2b test on real unfolded nets.

**2b record (2026-12-17; the filter was *Export UV Layout to SVG* until 2026-12-23).** *Export UV Flat Pattern to SVG* (`export_uv_flat_pattern_to_svg`, `Parametrization`, in `filter_texture`; the drawing is `uvlayoutsvg.{h,cpp}`). It reads the layer through `UvLayerUtils::buildUvLayer`, so per-vertex UVs work too, and merges duplicate vertices so that their seams find their partners. Nothing in the document changes. The details:
- Lines: cuts solid black, mountain folds red dash-dot, valley folds blue dashed, as three paths with the ids `cut`, `mountain` and `valley`. Folds under 1 degree are not drawn. A clockwise chart swaps mountain and valley, since its printed side is the inside.
- True size: the document unit (millimetres when it is not set) and 1:N. Each chart is drawn at its own mean scale, and the log warns above 1% stretch. Pages are A4 by default with 10 mm margins. A piece that fits only turned by a quarter is turned. A piece that does not fit at all is refused with its length.
- Texture space: the UV square fills the page, one page per texture, with no tabs.
- Tab bases fold as the surface does at the seam (corrected 2026-12-23; they were all mountain folds, wrong at a concave or flat seam). A coplanar seam gets a dotted gray line, path `glue`: that tab stays flat. Labels sit inside the piece, at most half their side's length tall.
- Packing needed one fix in vcglib: `RectPacker::PackOnPages` now turns a rectangle by a quarter when only that way it fits.

Checked by `FilterTests::exportUvFlatPatternIsFoldable`, which reads the SVG back:
- The unfolded cube at 20 mm:
  - every line is a side or a diagonal at its length within 0.01 mm;
  - the hinges are all mountain folds, with no valley;
  - 14 cut sides, and 7 seam numbers, each appearing twice;
  - every line is inside the margins.
- With 6 mm tabs, placed tabs plus `missing_tabs` add up to 7.
- At 1:0.4 the 206 mm net is turned to fit A4; in metres it is refused.
- A 17-piece torus on 100 mm pages spreads over 3 files (`_1`, `_2`, `_3`), has valley folds, and its 142 numbers pair up.
- 13 of its seam pairs get no tab, so the no-tab fallback that the cube net cannot reach is now exercised.

**Folded numerically (2026-12-23).** A prism over an L (70 x 50 mm, with a slanted top, so that it differs from its mirror image and has one concave edge) was unfolded 8 times: shortest cuts, and steepest edge with seeds 1 to 7. A script outside MeshLab read back only the SVG, and folded each panel to the side its line style says, taking just the size of the angles from the model. All 8 sheets fold into the model within 0.002 mm, and not into its mirror image; the 11 numbers of each sheet pair the right edges; every tab base has the style of its seam. The check found that tab bases were all drawn as mountain folds, wrong at the concave and the flat seams (the net can cut across a flat panel).

Not checked: a sheet printed and folded by hand, for the paper scale and how the tabs glue.

**2c record (2026-12-17).** *Parametrize by Rigid Unfolding* gained a *Cuts* parameter (`cuts`: `search`, the default, or `selected_edges`) and now declares `FES`. The mesh-side code is in vcglib, `tri::RigidUnfolding` (`vcg/complex/algorithms/parametrization/rigid_unfolding.h`):
- `UnfoldAlongSelectedFaceEdges` lays the faces out breadth first across the edges that are neither selected nor on a border. A hinge left out of the breadth-first tree whose two sides land apart is a cut as well, a *closing cut*. These cuts run from each curved vertex away from the root. Their number is not minimized in general, although on a cube with nothing selected the 7 cuts are a spanning tree of the vertices, the fewest a single net can have. Overlaps inside a piece are kept and reported, not split, so the result is the net the edges describe.
- `WeldAndSelectCuts` runs after either mode. It replaces the face-edge selection with the layout's cuts (both sides of each, borders not selected), and makes the corners that meet across a fold exactly equal, so that `IsTexCoordSeam`, and with it `UVPattern` and the SVG export, sees a fold there.
- `Triangle2Net::LabelPieces` is now public and returns the piece count.

One tolerance decides fold or cut: 1e-5 of the mean edge length. The vendored solver's layout drifts by a few 1e-7 of an edge along a chain of faces (up to 3.6e-7 on the 16 x 8 torus), so the 1e-7 overlap tolerance turned real folds into cuts. Real cuts there open by 0.16 or more. On the same torus unfolded along no cut, four hinges around the near-flat top and bottom rings open by less than 1e-5 of an edge, and are now welded as folds (108 closing cuts instead of 112).

New outputs: `closing_cuts` and `cut_edges`. Along a selection, `overlapping_pairs_after_search` counts the overlaps that stay, and `single_net` now means one overlap-free piece per connected component in both modes.

Checked by `FilterTests::rigidUnfoldingCutsRoundTripThroughEdgeSelection`:
- After either mode, the selection is exactly the UV seams, and every face is congruent at `uv_scale`.
- The torus's 17-piece first net, fed back as a selection, comes back with the same pieces, the same cut count, the same selection, no closing cut and no overlap.
- Along no cut at all, the torus is one piece with 108 closing cuts, all of them its selection, and 291 overlapping pairs, which are reported.
- A cube with every edge selected gives 12 pieces, 18 cut edges and no closing cut.

Not checked: picking edges by hand, which is 2d.

**Shortest cut tree first (2026-12-18).** A capped cylinder never came out as a rectangle with two discs. The first net is already overlap-free, so the search never ran, and the vendored Steepest Edge rule makes one cut at every vertex but the highest, along a random direction. That includes the flat centers of the caps, which need none. So the default rule now first tries `RigidUnfolding::SelectShortestCutTree`, then lays it out with `UnfoldAlongSelectedFaceEdges`:
- The tree is the minimum spanning tree of the vertices by edge length. The mesh border counts as one vertex already in the tree, and the branches that end at a flat vertex are trimmed, which approximates the shortest tree that reaches every curved vertex.
- The net is kept when it gives one overlap-free piece per connected component, and then no search runs. Otherwise the selection is put back and the Steepest Edge net and tabu search run as before. The new output `first_net` says which one was used.
- A vertex counts as flat within 1e-4 radians. Float coordinates put a flat vertex's angle sum about 1e-6 off, and a vertex wrongly taken as flat still gets a closing cut.

Standalone measurements:

| Mesh | Cuts | Pieces | Overlapping pairs | Net kept? |
| --- | --- | --- | --- | --- |
| Capped 36-sided cylinder | 71 | 1 | 0 | yes: 35 cuts along each rim and one down the side |
| Cube | 7 | 1 | 0 | yes |
| Torus 16 x 8 | 114 (3 closing) | 1 | 31 | no |
| Sphere (642 vertices) | 641 | 1 | 57 | no |

Rounder shapes therefore still go through the search. The shortest cuts have no random choice, so every run gives the same net. The old rule stays available, at the user's request, so *Cuts* has three values: `shortest_cuts` (the default), `steepest_edge` (the random first net and the search, as before; each seed gives a different net) and `selected_edges`. `search` is gone.

*Cut Randomness* (`cutRandomness`, 0 to 1, default 0) blends the shortest tree with a random one. Each spanning-tree edge is drawn by the seed among about the shortest *k* fraction of the edges left: 0 is the minimum spanning tree, 1 a random tree. Over 20 seeds per value of *k*:

| Mesh | k = 0 | k = 0.01 | k = 0.05 | k = 0.2 | k = 1 |
| --- | --- | --- | --- | --- | --- |
| Capped 36-sided cylinder: overlap-free nets | 20/20 | 20/20 | 20/20 | 20/20 | 0/20 |
| Capped 36-sided cylinder: mean cuts | 71 | 71 | 71.4 | 73 | 73, with 32 overlapping pairs |
| Cube: overlap-free nets | 20/20 | 20/20 | 20/20 | 20/20 | 20/20 |
| Torus 16 x 8: mean overlapping pairs | 31 | 32 | 70 | 53 | 200 |
| Sphere (642 vertices): mean overlapping pairs | 57 | 50 | 42 | 59 | 97 |

Torus and sphere: 0/20 overlap-free at every *k*. Small values therefore vary a net that already works; they do not rescue one that does not, which still falls back to the search. Checked by the capped-cylinder case of `FilterTests::rigidUnfoldingLaysOutCongruentPieces`: one piece with no search, 70 rim cuts and 1 side cut, no cut at a cap center, and every face congruent with no overlap.


## Stage 3a record (2026-12-18)

**Filter.** *Parametrize by Approximate Unfolding (Surface Flows)* (`parametrize_by_approximate_unfolding`, Parametrization/UV Creation and Geometry/Deformation), in `filter_unfolding` beside *Parametrize by Rigid Unfolding*. Parameters: *Flow* (the paper's seven: CCF0, CCF1, CCF2, cMCF, IIF, ENAF, AEF; CCF2 the default, the paper's recommendation), *Allow Shape Change*, *Time Budget* (120 s), *Random Seed*, *Atlas Size*, *Gutter*, *Resample Textures*. Output values: `pieces`, `shape_changed`, `flow_steps`, `steps_left`, `mean_deviation`, `max_deviation`, `cut_edges`, `search_seconds`, `uv_scale`.

**Port.** The flows, their solver (`CollisionSolverHolisticGeometric`) and `Model3D` came from the same commit as Stage 1: 26 files whose includes close over what was already vendored. One patch: the flow loop asks the stop check, and the solver hands it to every tabu search it runs, so the wall-clock budget and cancellation reach every phase (`UPSTREAM.md`, change 7). The plugin was restructured so that both filters share the checks, the layout, the packing, the cut selection and the UV writing; each filter is its own search and its own messages.

**Measured before porting**, with the author's binary (original collision test), to decide what to port:
- At 5,000 faces, outside the paper's range, no flow came back to the input in 300 s: the approximations were 5 to 8% of the diagonal from the input on average and 19 to 25% at most, unusable as paper models. At 2,032 faces, cMCF and IIF reached the input in 126 and 117 s, against 38 s for the plain tabu search.
- The paper (read 2026-12-18) evaluates 100 to 2,000 faces, finds every flow slower than tabu, recommends CCF2 for speed and reliability and AEF for the closest approximations (about 5% Hausdorff against the diagonal), and shows the method's point on meshes that have no net. All seven flows were therefore ported.

**The case that matters: no net.** A tetrahedron with a hat of 9 triangles on each face (36 faces), after the paper's spiked tetrahedron: a sunken inner triangle at 0.3 of the face, a ring of 6 triangles to the face's edges, and a 3-sided spike on it. Its spike bases have more than 360 degrees around them. A first attempt with plain spikes on a subdivided tetrahedron had a net, found at once. Through MeshLab, seed 1, 20 s:

| Hats (inner scale, depth, spike height) | Rigid Unfolding, one piece | CCF2 | cMCF, AEF |
| --- | --- | --- | --- |
| 0.3, 0.05, 3 edges | no net | one net of a changed shape, 4.15% of the diagonal on average, 9.70% at most; 5 flow steps, 1 back | no net even of the flowed shape |
| 0.5, 0.1, 6 edges | no net | no net even of the flowed shape (the author's binary, with its looser collision test, returned an approximation) | not run |

The same CCF2 result came back after 3 s and after 20 s, so on this model the way back stops at one step whatever the budget. The returned shape has an edge 2.8e-4 of the mean edge length: the flow nearly collapsed some triangles, the numerical weakness the paper names for conformal flows. The net is exact for it (the double-precision layout matches the shape to 4e-12), but such an edge is below what float UVs resolve to 1e-4, and below what scissors cut.

**Where a net exists**, the flows reach the input exactly, more slowly than *Parametrize by Rigid Unfolding* (2.6 and 2.9 s on these two meshes):

| Mesh | CCF2 | AEF | cMCF | IIF |
| --- | --- | --- | --- | --- |
| Gargoyle, 1,000 faces | 29.2 s | 14.2 s | | 21.4 s |
| Bunny (closed), 1,018 faces | 18.9 s | 4.1 s | 7.8 s | |

Every layout above was checked independently: one UV island, `nfolds` 0, and nothing found by *Select Overlapping UV Faces* at 4096².

**Placement of a changed shape.** The flows normalize every step to unit volume about the vertex mean. Scaling the result back by volume failed on the hats, whose flowed shape passes close to zero volume (it gave a deviation of 12 diagonals), so the shape is placed on the input by the least-squares similarity (Umeyama: rotation, uniform scale, translation), and the net is scaled with it.

**Tests.** `FilterTests::approximateUnfoldingChangesTheShapeOnlyWithoutANet`: a torus, an open tube and two cubes are refused; a cube's clean first net is kept with no flow and no change of shape; on the 0.3 hats, the rigid filter finds no single net in 3 s, and Surface Flows returns one piece of a changed shape with `steps_left` above 0 and the reported mean deviation equal to the measured one; with *Allow Shape Change* off it fails and leaves the vertices untouched. The layout check, shared with the rigid tests, now allows float precision in UV space (1e-6) besides the 1e-4 relative tolerance, for edges as short as the one above. Descriptor and smoke tests pass for both filters.

Not checked: the GUI, and a printed and folded approximation.

| Stage | Deliverable | Acceptance |
| --- | --- | --- |
| 0. Headless spike | Pin and build the author solver and test its adapter on representative meshes. Review the dependency and license footprint. | Record the revision, build configuration, success rate and runtime by face-count band. Reproduce the baseline on the same inputs and budget as the MeshLab adapter. |
| 1. Rigid unfolding | The vcglib overlap test and unfolding search, the single-net search and the multi-piece fallback, written as per-wedge UVs by the filter. | Each input face appears once. Corresponding edge lengths agree with one common scale to a scale-aware tolerance, as in the isometric per-triangle test. `nfolds` and `overwrittenTexels` are zero at the stated resolution, and the packed pieces are disjoint. Single-net success has exactly one connected piece. A single-net timeout reports **No net found within the search budget**. With multiple pieces allowed, it returns the best multi-piece layout found instead. The piece count is reported against the per-triangle baseline, in which every face is its own piece. |
| 2a. Pattern geometry (vcglib) | For any mesh with per-wedge UVs: charts, paired seam edges with matched labels, fold edges with signed dihedral angles, glue tabs with clearance, and true-size packing on pages. See the Stage 2 design. | Pairing and labels checked on a cube and an open mesh; tabs never overlap their chart or each other; a tab that fits neither side is reported; packed pages at the requested size with no two charts overlapping. |
| 2b. Export UV Flat Pattern to SVG | A general filter for any UV layout, not only unfolded ones: texture space or true size (mesh unit and 1:N ratio), one SVG per page in millimetres. | Dimensions after export match the 3D edge lengths at the stated scale; seam labels pair up; tabs and pieces stay on their page. Fold a sample to verify the mountain and valley convention. |
| 2c. Cuts as edge selection | *Parametrize by Rigid Unfolding* writes its cuts to the face-edge selection, and gains a mode that unfolds along the selected edges with no search. | The written selection reproduces the layout's seams. Unfolding along a given cut set adds and reports only the cuts the angle defect needs, and reports overlaps. |
| 2d. Interactive edge selection on triangle meshes | Pick the cuts in the viewer. Done 2026-12-22: the selection tool's edge mode, its editing keys and the filters behind them work on the edges of a surface, in the 3D and UV views. A click toggles one edge; *Path* selects the shortest path from click to click. | Every face sharing an edge agrees on its selection. Clicking single elements and shortest paths is done; what is left open is in [Picking Edges for Cuts](edge_picking.md). |
| 2e. Compact nets (done 2026-12-19) | Least wasted paper: after the search finds an overlap-free net, keep searching to raise its coverage (net area over the area of its oriented bounding rectangle), for both filters, and report the coverage. | Coverage before and after on the benchmark meshes, at the same budget; the net stays overlap-free and isometric. |
| 3a. Single-net approximation (done 2026-12-18) | Surface Flows, as a second backend. Its code is in the Tabu Search repository and builds on the same unfolding core, so it is a port of the same size as Stage 1 once that core exists. | Measure 3D deviation from the input, edge-length error relative to the returned 3D mesh, overlap and runtime. |
| 3b. Panel segmentation | EvoDevelop's partitions. Blocked only on redistribution permission from the authors. The code exists and its port boundary is described above. | Verify source face correspondence and seam preservation. Measure patch count, total cut length and runtime. |
| 3c. Panel deformation and flattening | No reference implementation exists: the released EvoDevelop code stops at segmentation. This is the one stage written from the paper alone, so its acceptance cannot include agreement with an upstream output. Fit a piecewise developable 3D surface using the selected patch boundaries, then generate planar charts. Compare the full pipeline with strip-based approximation. | Measure 3D deviation from the input. Verify 2D edge lengths against the deformed 3D mesh, agreement of paired seams and zero positive-area overlap within each panel. Report piece count, total cut length and runtime. |

Use a tetrahedron and triangulated cube for dimensional and fold checks, an open developable strip for boundaries, disconnected pieces for multi-piece mode, and a concave model and a through-hole model for the search and fallback. Include an input with an invalid topology and a pair of planar triangles in containment. Benchmark release builds on a small, fixed Thingi10k subset at several face counts. Report the single-net success rate separately from multi-piece completion, and measure cut length and piece count for the fallback.

## Stage 2e record (2026-12-19)

**What it is.** Both filters rearrange the finished net to waste less paper before writing it: `RigidUnfolding::CompactNet` in vcglib, run by `writeNet` after the overlap split (so split pieces are compacted too) and skipped along a selection. A move is an edge exchange in a piece's spanning tree of faces: one hinge is cut, a cut edge that joins the two halves again becomes the hinge, and the half without the root turns rigidly about it. The objective is the summed area of the pieces' smallest bounding rectangles (rotating each hull side, `ConvexHull2::MinAreaRectangle`, new in vcglib with the monotone-chain hull moved there from `uvpacker`); the search is a simulated annealing over a fixed number of moves drawn by the seed (*Compaction Moves*, default 2,000), so it repeats exactly, unlike the time-budgeted tabu search. It reads only the mesh's connectivity, so it works on the flowed shape that Surface Flows returns. Outputs: `paper_coverage` and `initial_paper_coverage` (face area over the summed rectangles), `cut_length`, `compaction_seconds`. The name avoids `coverage` alone, which the vocabulary uses for texel coverage.

**Cut length.** The first version optimized the rectangles alone, and on the capped cylinder it split both discs into wedges hung along the rectangle's sides: coverage from 58% to 80%, at almost three times the cut length (15.2 to 42.8), a net nobody wants to cut out. Moves that make the total cut longer are therefore refused unless *Compaction Cut Growth* allows it (default 1, never longer): only cuts of equal or shorter length are traded, and the cylinder's discs slide along the rims instead (58% to 68%, same 71 cuts, same length). On the other meshes the limit cost little, and the cut length usually went down slightly.

**Tolerance.** Compaction finds exact fits on regular meshes, faces of one piece touching along a cut. A layout drifts by a few 1e-7 of an edge (the fold tolerance comment), so the same cuts laid out again along the selection read such a contact as an overlap: the torus round-trip test failed. Overlaps of a finished layout (the count and split in `writeNet`, the shortest-cut check) are now counted at the fold tolerance (1e-5 of an edge), the noise floor already used for folds, while the compaction keeps the solver's 1e-7, so what it accepts stays clear. `CompactNet` judges a move only by the pairs between faces that turned and faces that did not, so an overlap the net already had blocks no other move.

**A bug the search found.** `MinAreaRectangle` first assumed the hull on the left of each side. Hinge corners equal up to rounding put near-duplicate points on the hull, whose side has an arbitrary direction, and the measure undercounted up to 13 times; the annealing found and exploited it (coverage of 1,358% reported on a 320-face sphere whose UVs covered 42%). Both sides are measured now, and the benchmark recomputes the coverage from the written UVs by rotating them.

**Measured** (`build-claude`, Release, Apple M3 Max, rigid filter, seed 1; coverage before and after, compaction time):

| Mesh | 2,000 moves | 10,000 moves | 2,000 moves, cuts up to 100 times longer |
| --- | --- | --- | --- |
| Capped cylinder, 36 sides | 57.8 to 67.9%, 0.00 s | 67.9% | 80.0%, cut length 15.2 to 42.8 |
| Icosahedron, 20 faces | 45.5 to 60.6% | 60.6% | 60.6% |
| Dodecahedron, 36 faces | 47.4 to 57.1% | 57.1% | 62.8%, cut length 13.6 to 15.8 |
| Sphere, 320 faces | 42.0 to 52.6%, 0.00 s | 56.6%, 0.02 s | 59.8% |
| Torus, 576 faces | 29.4 to 43.8%, 0.15 s | 49.6%, 0.64 s | 40.4% |
| Bunny (closed), 510 faces | 37.1 to 44.9%, 0.14 s | 46.9%, 0.76 s | 47.6% |
| Gargoyle, 1,000 faces | 23.8 to 28.9%, 0.41 s | 34.3%, 2.1 s | 29.6% |
| Bunny (closed), 1,018 faces | 33.2 to 38.4%, 2.1 s | 41.7%, 9.3 s | 37.4% |
| Sphere, 1,280 faces | 37.5 to 47.9%, 2.4 s | 55.0%, 11.6 s | 53.8% |

A move costs about n log n in the faces of its piece (the hull and the overlap sweep): about 0.1 ms at 500 faces, 0.2 to 1.2 ms at 1,000 to 1,300. More moves keep helping on the larger meshes. With pieces (the 2,032-face bunny, tabu stopped at 30 s, about 50 pieces) 2,000 moves raised the per-piece coverage from 35% to 39%. Surface Flows: the 1,000-face gargoyle with AEF went from 26.3% to 31.8% in 2.1 s; the hats' flowed net covers 0.1% of its rectangle (long thin spikes) and compaction does not change it. Every layout above: one chart per piece, `nfolds` 0, nothing found by *Select Overlapping UV Faces* at 4096²; the coverage recomputed from the UVs matches the reported one to 0.1 points for single pieces. Twenty seeds of the steepest-edge torus net round-trip through the selection with no overlap.

**Tests.** `FilterTests::unfoldingCompactionWastesLessPaper` on the capped cylinder: 0 moves leaves the coverage as found; 2,000 moves raise it by more than 5 points with the same cuts and cut length, the reported coverage equal to the one measured from the UVs, the same seed giving the same UVs; a cut growth of 100 gives more than 1.5 times the cut length. The Surface Flows test checks that the compaction does not lower the coverage. The existing unfolding tests pass unchanged, with compaction on by default.

**Open.** The temperature (0.01, a 1% worse rectangle kept with probability 1/e at the start) is not tuned. The packer still orients each piece by a 32-step search (`PolyPacker::getPolyOOBB`), not by `MinAreaRectangle`, so the packed rectangle can be slightly larger than the one optimized; switching it would change every packed atlas and is left for a separate decision. Pieces are compacted one by one: nesting pieces into each other's concavities is the packer's business.

Not checked: the GUI, and a printed sheet.

## Open decisions

1. ~~Confirm which upstream components to vendor after the headless build and license review.~~ Settled in Stage 1: the tabu search and its unfold core, vendored (see the Stage 1 record and `plugins/filter_unfolding/UPSTREAM.md`).
2. ~~Choose the default search budget and seed policy from the benchmarks.~~ Stage 1 uses 60 s and the project's `randomSeed` convention (0 draws a seed, reported in the log); revisit the budget once the Thingi10k subset is benchmarked.
3. ~~Settle the durable representation of cut, fold and seam data.~~ Decided 2026-12-17: the export derives cuts, folds and seams from per-wedge UVs and the 3D mesh, so it works on any layout. Cuts as an editable set are the face-edge selection, the input and output of unfolding (2c), and picking them by hand is 2d, done.
4. ~~Decide how the SVG export converts the common scale to physical units.~~ Decided 2026-12-17: the mesh unit (mm, cm, m, inch) and a scale ratio 1:N, in the export's options.
