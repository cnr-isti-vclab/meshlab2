# Vendored: LZaw/Unfolding

Source: <https://github.com/LZaw/Unfolding>, commit `1e0fd1f` (2024-05-17), fetched 2026-12-17.
The repository has two commits, both from May 2024, and no license file. Its README, kept as
`upstream/README.md`, grants use of the code "as you like" and asks for a citation of the
fitting paper in scientific work; the submodules it names (Eigen, libigl, Spectra) are licensed
separately, and none of them is vendored here.

The plan this serves, with the Stage 0 measurements that motivated the patches below:
[Mesh Unfolding for Papercraft](../../docs/design/proposals/mesh_unfolding.md).

## Vendored files

`upstream/src/`, laid out as in the repository: the closure of `#include`s from the tabu
solver, the Steepest Edge unfolder, the 2D layout (`Model/Model2D`) and the mesh reader
(`Datastructures/Mesh/MeshIO.cpp`), with the sources that define what those headers declare
(`UnfoldTreeListIO.cpp`, the tree's file I/O, is needed by the link alone): 63 files, the 31
sources listed in `CMakeLists.txt`. Added 2026-12-18 for *Parametrize by Approximate Unfolding*,
from the same commit: the Surface Flows (`Transformer/`, all seven flows), their solver
(`Collisions/Solver/Holistic/`) and `Model/Model3D`, which that solver takes: 26 more files,
13 more sources. Their includes close over files already vendored.
`Unfolder` builds every unfolder it can select, and `Model2D` saves through the SVG writer, so
those come along although MeshLab uses only Steepest Edge and does not write SVG.

Not vendored: `Model/UnfoldModel` (the program's model), the other 2D solvers (random,
predicting), `View/` (the GUI), `main-cli.cpp`, `main-Frontend.cpp`, the shaders and the build
files. Upstream's command line maps `CCF2` to its fourth geometric method, the Willmore flow, and
`IIF` to the seventh, the mass-spring (inflation) flow; the plugin names its flows after the
paper's abbreviations, with that mapping.

## Local changes

The first five, the seventh and the eighth are marked `MeshLab:` in the code, and the first two are off
unless the plugin's compile definitions (`CMakeLists.txt`) turn them on. The sixth is a plain
substitution.

1. **No libigl** (`Datastructures/Mesh/MeshIO.cpp`, `Datastructures/Mesh/OriginalMesh.cpp`,
   under `UNFOLDING_NO_LIBIGL`). libigl was used only to read and write mesh files other than
   OFF and to decimate a mesh; MeshLab hands the mesh over in memory and never does either.
   Without it, files other than OFF are refused and `OriginalMesh::simplify` throws.
   `MeshIO.cpp` includes `<iostream>` itself, which it used to get through libigl.
   (The pinned libigl, `79dc4f6`, would also not build against the vcpkg one: `decimate`
   changed signature.)
2. **Exact collision test** (`Datastructures/Polygon/Polygon2D.cpp`, under
   `UNFOLDING_EXACT_OVERLAP`). `Polygon2D::intersects` reported two faces as colliding only
   when an edge of one crossed an edge of the other, after shortening every edge by 1/1024 at
   both ends: a face inside another, or an overlap near a shared vertex, went unseen, and in
   Stage 0 nets reported as solved had faces overlapping by 1% of their area. For two
   triangles it now calls `vcg::TriangleTriangleOverlap2D`, which tests whether the interiors
   overlap and allows contact along an edge or at a vertex, with a tolerance of 1e-7 of the
   larger triangle. Other polygons keep the original test.
3. **A stop check** (`Collisions/Solver/CollisionSolverBase.{hpp,cpp}`,
   `Collisions/Solver/2D/CollisionSolver2DBase.cpp`, `Collisions/Solver/2D/TabuSolver.cpp`).
   `setStopCheck()` installs a function that `solve()` calls on every iteration with the
   iterations done and the collisions left, and that stops the search by returning true. The
   tabu step asks it too, on every face it climbs through: one step walks from a face to the
   root of the tree and tries every move on the way, so a budget checked only between steps can
   be overrun by a long step (Stage 0 saw a 60 s run take 92 s on 5,000 faces). MeshLab uses it for the wall-clock budget, the
   progress bar and cancellation; upstream's budget is CPU time in whole seconds, checked
   against `std::clock`, and its `interruptSolve()` can only be called from another thread.
4. **Open meshes** (`Datastructures/Mesh/DualGraph.cpp`). The dual graph looked up the face
   across every edge with `unordered_map::at`, which threw on a boundary edge: every open mesh
   failed (Stage 0 saw it as a crash of the command line). A boundary edge is now skipped, as
   an edge that is not a hinge; nothing downstream assumes three neighbors per face. The genus
   computed in `UnfoldMesh::calculateGenus` is wrong for an open mesh and may print
   "Genus < 0" on standard error; the tabu search does not use it.
5. **Faces left out of the first tree** (`Unfolding/SteepestEdgeUnfolder.cpp`, `setUpTree`).
   The steepest-edge cuts can separate faces from the root; on an open mesh, where a path of
   cuts may run from boundary to boundary, most faces often are (346 to 483 of 488 on a sphere
   with six holes). Upstream then attached each to a random neighbor, and had two bugs there,
   both fixed:
   - The neighbor need not be in the tree yet, so two such faces could take each other as
     parent and close a cycle with no root; every walk to the root then looped forever. A face
     now waits until a neighbor is in the tree (the unused `filteredParentList` suggests this
     was the intent).
   - The transformation to the parent was inverted a second time, so these faces were laid out
     with the wrong shape (edges 1% off on the six-hole sphere).

   On closed meshes Stage 0 never reached this path, and neither bug shows there.
6. **Output on standard error.** The `std::cout` writes are `std::cerr` (thirteen in the first
   set of files, fifteen in the Surface Flows files): standard output belongs to MeshLab
   (`--script` writes results there).
7. **The stop check in Surface Flows** (`Collisions/Solver/Holistic/Geometric/CollisionSolverHolisticGeometric.cpp`).
   The flow loop asks the stop check of change 3 before every step, and the solver hands it to
   the tabu search it runs on the flowed shape and after every step back. Upstream's budget there
   is the same CPU time in whole seconds; with the check, the wall-clock budget and cancellation
   reach every phase. Stopping on the way back keeps upstream's behavior: the last shape that
   unfolded is returned.
8. **`Mesh` in a namespace** (`Datastructures/Mesh/Mesh.hpp`). Upstream's `Mesh` is a global
   class, and so is TextureDefragmentation's: the two are unrelated, and both are polymorphic.
   In MeshLab's statically linked program they shared one name, so one `vtable for Mesh` and
   one typeinfo were kept for both, and the linker silently chose between their member
   functions; MSVC refused the link (LNK2005 on `Mesh::Mesh()`, 2026-12-21). The class is now
   `unfolding::Mesh`, with `using unfolding::Mesh;` after it, so no other file changes.

Not a patch, but part of how the code is used: the solver keeps its mesh, its projection basis
and its tree in static members (`Polygon2D`, `UnfoldTree`) and draws its random choices from
`std::rand`, so the plugin runs one search at a time under a mutex and seeds `std::rand` under
it. A run repeats with the same seed on one platform; `std::rand` differs between C libraries.

Upstream bug not affecting MeshLab: `main-cli.cpp` maps the README's `TU` method to solver 4,
which reports "Method not supported yet"; the tabu solver is case 3.

## Refreshing

1. Download the new commit, and compute the `#include` closure again from the files named
   above: new sources may be needed by the link.
2. Copy the vendored files over these, then reapply the eight changes: all but the sixth sit next
   to a `MeshLab:` comment in the old copy, the sixth is `std::cout` replaced by `std::cerr` (`git diff` of this directory shows them).
3. Rebuild, and run `FilterTests::rigidUnfolding*`, `FilterTests::approximateUnfolding*`, the
   third-party test and the descriptor tests.
