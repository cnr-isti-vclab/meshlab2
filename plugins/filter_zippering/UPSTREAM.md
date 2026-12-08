# ZipPack

The C sources in `upstream/` are the `source/*.[ch]` files of
[sh0/zipper](https://github.com/sh0/zipper/tree/bace8edfd914a140e9061e0a089031b5f8b1f2d5)
at commit `bace8edfd914a140e9061e0a089031b5f8b1f2d5`, based on
[Stanford ZipPack 1.14](https://graphics.stanford.edu/software/zippack/).
The BSD 3-Clause license is in `upstream/LICENSE` and is distributed with the helper.

The helper entry point reproduces the default clipping and cleanup sequence in Stanford's
`tcl_eat_merge.c`. The port's original CLI calls the older vertex-transfer sequence.
For consensus, the helper calls `new_consensus_surface` with the original loaded triangle
meshes. This is the original normal search and confidence-weighted intersection average
with the branch for pretriangulated inputs.

Local source changes. In `upstream/ply_wrapper.c`, initialize optional PLY fields for
every vertex and, when there is no confidence property, initialize uniform confidence
then use ZipPack's existing boundary taper, and close each input stream once loaded. In `upstream/triangulate.c`, break equal edge
lengths by endpoint indices. In `edges.c` and `triangulate.c`, use vertex and final-edge
indices for traversal order so repeated merges produce the same topology across
allocator layouts. In `consensus.c`, bound the optional display tag to its bit width
without limiting the scans used for geometry. The MSVC build supplies the missing POSIX
random generator and names through `zipper_compat.h` and `zipper_helper.c`. The C
algorithm runs in an isolated helper so its global state, allocation lifetime and fatal
error paths are confined to the operation. The application exchanges world-space PLYs
and reports progress through the shared helper process runner.

To refresh, copy the new revision's C sources and license, reapply the polygon input and ordering
patches, and compare the clipping and consensus outputs against the original Stanford scans.
