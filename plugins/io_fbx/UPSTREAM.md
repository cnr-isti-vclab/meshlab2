# Vendored: ufbx/ufbx

Source: <https://github.com/ufbx/ufbx>, tag `v0.23.1` (commit `26a482a`), fetched 2026-12-01.
Licence: MIT or public domain (Unlicense), the user's choice, `upstream/LICENSE`.

Vendored files: `ufbx.c`, `ufbx.h`, `LICENSE`, verbatim. The tests, examples, extra headers
and bindings are not vendored.

**The tree is unpatched.** Everything MeshLab needs is done on the outside, in
`fbxplugin.cpp`.

## Why this one

ufbx reads binary and ASCII FBX of every common version, has no dependencies, is fuzzed and
tested against a large corpus of files from many exporters, and maps every FBX shading model
(Phong, Lambert, Stingray PBS, 3ds Max Physical, Arnold...) onto one set of PBR maps, which is
the material MeshLab keeps. It cannot write FBX: no open-source library does well, and
Autodesk's SDK is proprietary, so MeshLab imports FBX only.

## Refreshing

Download `ufbx.c`, `ufbx.h` and `LICENSE` from the new tag over these three files, update
the tag and commit above, rebuild, and run `DocumentTests::fbx*` in `MeshLab2Tests`. The
API the plugin uses (`ufbx_load_file`, `ufbx_triangulate_face`, the mesh, node and material
PBR fields) has been stable across 0.x releases.
