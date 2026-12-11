# ReMatching integration

*Remesh by Intrinsic Delaunay Sampling (ReMatching)* runs the remeshing step of ReMatching
(Maggioli, Baieri, Rodolà and Melzi, *ReMatching: Low-Resolution Representations for Scalable
Shape Correspondence*, ECCV 2024, [arXiv:2305.09274](https://arxiv.org/abs/2305.09274)).

`upstream/` holds the native core of the ReMatching Blender plugin,
<https://github.com/filthynobleman/rematching-blender-plugin>, commit
`7d84d4decac9362bda1c73cbf066b0e531b617e7` (2026-12-11), MIT. Taken verbatim, with no change:
`native/src/remesh.cpp`, `native/src/remesh.hpp` and `LICENSE`. Its C API (`c_api.cpp`,
`rematching.h`), the Python fallback and the Blender add-on are not taken: the plugin calls
`rm::remesh` directly.

Why this core and not the reference implementation, <https://github.com/filthynobleman/rematching>
(also MIT): the reference needs Eigen, libigl, nlohmann-json and the author's `cut` library as
submodules; this core re-implements what it used from them with the C++17 standard library
alone, in one file. Its README states that it produces the same vertices and triangles as the
reference program, bit for bit against its own Python port, except for three deliberate changes:
loose vertices are ignored, the vertex-merge tolerance is `1e-4` of the bounding-box diagonal
instead of an absolute `1e-4`, and a triangle that comes out with both orientations keeps the
more frequent one. Its README also states that it was written with an AI assistant and not fully
reviewed by a person; it was read before vendoring, and `FilterTests::reMatchingRemeshKeepsTopology`
checks its behaviour here.

What the plugin adds around the core:

- **Attributes.** Every face is passed with its own index as its row, so each output triangle
  names its source face (per-face color and scalar follow); every output vertex comes with a
  recipe of at most three input vertices and weights (per-vertex color and scalar are blended
  by it). Texture coordinates and curvature directions are removed.
- **Progress and cancel.** The core's progress callback drives the progress bar, and throws when
  the user cancels; the core holds only standard containers and unwinds cleanly.
- **Seed.** The core's `seed` comes from the filter's `randomSeed` (0 draws a fresh one). It
  only picks the first sample. The reference program always uses seed 0.

Updating: copy the two files and the licence from a newer commit, record it here, rebuild, and
run `FilterTests::reMatchingRemeshKeepsTopology`.
