# Porting Hoppe's Mesh Processing Library

Status: decided 2026-12-12; stages 1 and 2 implemented 2026-12-12/13 (`plugins/filter_hoppe`).

Six papers by Hugues Hoppe have their reference implementation in his
[Mesh Processing Library](https://github.com/hhoppe/Mesh-processing-library) (MIT, C++23,
actively maintained). This proposal brings them into MeshLab as filters that call the code in
process, not as helper programs.

| Paper | Program | Library-shaped today? |
|---|---|---|
| [Surface reconstruction from unorganized points](https://hhoppe.com/proj/recon/) (1992) | `Recon.cpp`, 24 KB | no: globals, stdin/stdout, `main` |
| [Mesh optimization](https://hhoppe.com/proj/meshopt/) (1993) | `Meshfit.cpp`, 68 KB | no |
| [Piecewise smooth surface reconstruction](https://hhoppe.com/proj/psrecon/) (1994) | `Subdivfit.cpp`, 65 KB, with `libHh/SubMesh` | no |
| [Progressive meshes](https://hhoppe.com/proj/pm/) (1996) | `MeshToPm` (11 files, 127 KB) and `libHh/PMesh` | **yes**: `WorkMesh`, `PmRecorder`, `make_pmesh`, `PMeshIter` |
| [Transparent vertex caching](https://hhoppe.com/proj/tvc/) (1999) | `MeshReorder.cpp`, 53 KB, with `libHh/VertexCache` | no |
| [Spherical parametrization and remeshing](https://hhoppe.com/proj/sphereparam/) (2003) | `SphereMapper` (a class, 49 KB) and `SphereSample.cpp` (70 KB) | the mapper is; the remesher is not |

Measured 2026-12-12 from the repository's tree through the GitHub API; nothing compiled yet.

## Decisions (2026-12-12)

1. **Vendored and patched**, under `plugins/filter_hoppe/upstream/`, pinned to one commit and
   recorded in `UPSTREAM.md` ([Third-Party Code](../third_party.md)). Not offered upstream:
   the patches are a matter of how a host application wants the code to behave (an
   assertion that throws rather than aborts, a program turned into a function), not defects
   the library would take.
2. **Progressive meshes through `MeshToPm`**, the quadric-error builder that is already a
   library, rather than `MeshSimplify` (194 KB), the SIGGRAPH 96 energy-based simplification.
   `MeshSimplify` can come later as a second backend.
3. **Sharp edges for `Subdivfit`** come from a dihedral-angle threshold or the edge selection,
   since MeshLab stores no crease flag.

## How the code is brought in

- **`libHh` subset.** The geometry part of `libHh` needs no external library: only
  `Image_libs.cpp` uses libpng and libjpeg, and LAPACK is optional in `Lls.cpp`. The image,
  video and window code is left out; which files the six programs pull in is settled by
  linking.
- **C++23 for this target alone**, as `filter_bpa` asks for C++20; MeshLab stays C++17.
- **Patches**, each recorded in `UPSTREAM.md`:
  1. `assertx` throws `std::runtime_error` instead of aborting (`assertx_aux2` and the
     `noexcept` functions that call it, in `Hh.h` and `Hh.cpp`). Without it any input the
     code rejects closes MeshLab. The filter reports the message.
  2. Each single-file program becomes `run(options, inputs) -> outputs`: its file-level
     globals move into a struct, and `main`, argument parsing and stream I/O go. Its
     algorithmic code is left as it is, so that a refresh diffs cleanly.
  3. `SphereMapper::Options::visualize`, which spawns a viewer process, is never set.
- **One converter**, `GMesh` <-> `VCGMesh`: positions, faces, vertex normals, corner UVs and
  normals (which `GMesh` keeps as per-element strings), material ids. Point inputs need none:
  the reconstruction code takes an `Array<Point>`.
- **One plugin**, `filter_hoppe`, of thin adapters; filters named `Verb Object (Hoppe)`.

## Stages

1. **Infrastructure, reconstruction and vertex caching.** Done 2026-12-12:
   *Reconstruct Surface by Tangent Planes (Hoppe)* and *Reorder Faces for Vertex Cache
   (Hoppe)*. As built: the C++23 target with the patches listed in
   `plugins/filter_hoppe/UPSTREAM.md` (three were needed beyond the plan: `hh_init()`
   changed the process's stdio, signal and Windows stream state; diagnostics went to
   MeshLab's stdout; and Apple's libc++ lacks floating-point `std::from_chars` before macOS
   26, so libHh parses floats with `strtod_l` in the C locale there). `hoppebridge.cpp` is
   the only file that includes libHh, and its interface is plain `std::vector`, so the
   converter is flat arrays rather than `GMesh` <-> `VCGMesh`. Faces are reordered by
   appending them again in the new order and compacting, since vcglib's in-place reorders
   move elements only downward; each face keeps its own corner order, and the reported
   misses are simulated on the final order. Measured on the shuffled 1280-face icosphere:
   2.945 -> 0.602 average misses per triangle (16-entry FIFO). Not done: reordering the
   vertices by first use. `Reorder` joined the verb lexicon narrowly.
2. **Mesh optimization** (`Meshfit`). Done 2026-12-13: *Remesh Surface by Mesh Optimization
   (Hoppe)*. It changes the current layer, fitting the vertices of the layer named by *Points*
   (by default its own, which makes it a simplification; another layer's points are brought
   into its frame through both layer matrices). The program's four schedules are an enum,
   c_rep a parameter, and `Random::G` is seeded from *Random Seed*, so a run repeats. The
   mesh is replaced, so per-element data does not carry over. Measured on the icosphere:
   its tangent-plane reconstruction (294 vertices) optimized against its 642 points gives 185
   vertices at rms distance 0.0024 (unit sphere), closed and genus 0; the icosphere
   simplified to its own vertices (c_rep 1e-4) keeps 98.
3. **Progressive meshes** (`MeshToPm`, `PMesh`): build one and keep it with the layer, in its
   per-plugin data; extract a level of detail by face count (`PMeshIter`); read and write
   `.pm` files. Geomorphs and view-dependent refinement are rendering features, left out.
4. **Spherical parametrization** (`SphereMapper` on the progressive mesh of stage 3), then
   remeshing (`SphereSample`): sphere coordinates as a named per-vertex attribute, the
   regular remesh as a new layer with its geometry and normal images as textures.
5. **Piecewise smooth reconstruction** (`Subdivfit`): the fitted control mesh and its
   subdivision surface, sharp edges as decided above.

## Open

- Whether this Mac's Apple clang, MSVC and the Linux CI compiler (almalinux:9) accept the
  C++23 features `libHh` uses.
- Multiple implementations are intended: the reconstruction joins MeshLab's other
  reconstructors, and quadric simplification exists in vcglib; the overlap is context.
