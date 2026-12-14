# DXF and DWG Support

**Status: proposal, 2026-12-10. Nothing implemented.** It covers reading DXF and DWG and writing
DXF through libdxfrw, in a new `plugins/io_dxf`. The old vcglib DXF exporter
(`vcglib/wrap/io_trimesh/export_dxf.h`, which legacy MeshLab's `io_base` used) is not reused: it
was buggy in practice, and meshlab2 never wired it in.

See also: [Load Options](load_options.md), [LAS/LAZ Support](../history/las_support.md) (the last io plugin
built on a vcpkg library), [Adding a Filter](../adding_a_filter.md).

## Library

[LibreCAD/libdxfrw](https://github.com/LibreCAD/libdxfrw), the DXF/DWG layer of LibreCAD.

- **Licence: GPL-2.0-or-later**, compatible with MeshLab's GPL-3. Every source header says
  "either version 2 of the License, or (at your option) any later version". The vcpkg port's
  metadata says `GPL-2.0-only`, which is wrong. `COPYING` is the GPLv2 text, as is usual for
  "or later" projects. The plugin's `UPSTREAM.md` records this, so that nobody reads the port
  metadata and drops the library.
- **Packaging:** a vcpkg port in our tree (`vcpkg/ports/libdxfrw`). It is a static library with no
  dependencies beyond `iconv`, and the optional `dwg2dxf` tool feature stays off.
- **Revision:** the port pins `92d7466` (2025-09-25). Upstream master has been reworked since: a
  MESH entity, ACIS-bearing entities kept as raw bytes, and an experimental DWG writer (from
  2026-05). Its own README calls DWG reading "experimental".

## Measured on the pinned port (2026-12-10)

Installed into a scratch root, not the manifest, and probed with a small program that implements
`DRW_Interface` and counts what arrives.

| Question | Finding | Evidence |
|---|---|---|
| Entities a mesh reader can use | `3DFACE`, `POLYLINE` (polyface with flag 64, polygon mesh with flag 16, 3D polyline), `LWPOLYLINE`, `LINE`, `POINT`, `SOLID`/`TRACE`, `INSERT`+`BLOCK` | `DRW::ETYPE` in `drw_entities.h` |
| AutoCAD MESH (`AcDbSubDMesh`) | **absent** (master has it) | no `MESH` in the enum, no `addMesh` callback |
| 3DSOLID, BODY, REGION (ACIS) | **commented out** ("encrypted proprietary data"); not even counted | `drw_entities.h:33,39` |
| Polyface reading | DXF codes 71–74 read into `DRW_Vertex::vindex1..4` (DXF), `PFACE FACE` objects read with the same fields (DWG) | `drw_entities.cpp:1656`, `:1710` |
| 3DFACE writing | correct, including the invisible-edge flags | `dxfRW::write3dface` |
| Polyface writing | **broken**: the 71/72 counts are written only for flags 16 and 32, not 64; a vertex record writes the *polyline's* flags in code 70 instead of its own; the subclass marker is `AcDb2dPolyline`, not `AcDbPolyFaceMesh`. Indices are 16-bit (DXF's own limit: 32767 vertices per polyface) | `dxfRW::writePolyline`, `libdxfrw.cpp:814–897` |
| DWG on a real file | an 8.6 MB AutoCAD 2013 (AC1027) architectural plan: **read failed** with `BAD_READ_BLOCKS` after 90 s, with 64 lines, 58 solids, 87 points and 39 blocks delivered before the failure | the probe, on a local file (not committable) |
| DWG versions dispatched | R13 to 2000 (one reader), 2004, 2007, 2010, 2013, and 2018 (AC1032, a header-only reader derived from the 2013 one) | `dwgR::createReaderForVersion`, `intern/dwgreader*.h` |

What this means: **DXF through the pinned port is sound for meshes. DWG is not yet**, on the one
real file we have, and both its speed and its failure need checking against upstream master
before DWG ships.

## Reading: what becomes what

One file gives one layer (see *Layers* below for why).

| DXF/DWG | MeshLab | Notes |
|---|---|---|
| `3DFACE` | triangle, or quad as two triangles (fourth corner equal to the third means a triangle) | the main mesh carrier in CAD exports; it is a triangle soup, so vertices are merged (below) |
| `POLYLINE` polyface (70 & 64) | faces over shared vertices | negative indices mark invisible edges: the absolute value is the vertex, and the sign goes to faux-edge flags |
| `POLYLINE` polygon mesh (70 & 16) | M×N quad grid, closed in M or N by flags 1 and 32 | triangulated as quads are |
| `POLYLINE` 3D, `LWPOLYLINE`, `LINE` | edges (MeshLab edge meshes) | bulges (arcs) are sampled at a fixed angle, or taken as chords: open question |
| `POINT` | vertices | |
| `SOLID`, `TRACE` | quads in their plane | 2D filled shapes; usually drawing furniture, off by default |
| `INSERT` of a `BLOCK` | the block's entities, transformed, nested blocks included | insert scale, rotation, extrusion and array (rows/columns) applied |
| `ARC`, `CIRCLE`, `ELLIPSE`, `SPLINE`, `HATCH`, text, dimensions | skipped and counted | drawing annotation, not geometry for a mesh tool |
| 3DSOLID, BODY, REGION, MESH | not delivered by the pinned port | the importer says so when it can tell (MESH after a bump) |
| Entity color: ACI index, true color, BYLAYER, BYBLOCK | face (or edge, vertex) color | resolved through the layer table and the inserting block |
| Paper-space entities | skipped | model space only |
| Object Coordinate System (OCS): extrusion direction ≠ +Z | applied | the arbitrary-axis algorithm (libdxfrw's `calculateAxis`) |
| `$INSUNITS` | reported in the load messages; no scaling | units are information here, as with every other format we read |

**Vertices** from `3DFACE` (and from block copies) are merged by position, with vcglib's
`RemoveDuplicateVertex`. This is the load option `mergeDuplicateVertices` that STL already declares
(`plugins/io_vcg`), with the same id, default on and the same message.

**Layers.** A DXF layer is a named group, often the only structure the file has. Splitting a file
into one MeshLab layer per DXF layer is stage 3 of [Load Options](load_options.md) ("options that
change how many layers a file gives"), not started. Until then the DXF layer is kept per face as a
label attribute, under whatever representation the integer-label discussion settles. A *Split by
Label* filter can then do the split after loading, which also serves other formats.

## Writing

DXF (R2000, `AC1015`, ASCII) with:

- **faces as `3DFACE`** by default: one entity per triangle, no index limit, readable by everything.
  It is a triangle soup, which every CAD program accepts.
- **edges as `LINE`, vertices as `POINT`** for edge meshes and point clouds.
- **colors as true color** (code 420) where the mesh has them.
- **polyface (shared vertices)** as a save option only after a fix to `writePolyline`: an overlay
  port patch, sent upstream as a pull request (which needs your OK), or taken by bumping to a master
  that has fixed it. It is split into several polyfaces above 32767 vertices.

DWG is not written: the pinned port cannot, and upstream's writer is experimental.

## Stages

| Stage | What | Gate |
|---|---|---|
| 1 | `io_dxf`: DXF reading (table above) and DXF writing with `3DFACE`/`LINE`/`POINT`, layer kept as a per-face label | test files (below); the label representation decided |
| 2 | DWG reading through the same adapter | an upstream-master overlay measured on real DWGs: it reads the AutoCAD 2013 plan that the pinned port fails on, in a time comparable to the DXF of the same drawing |
| 3 | Polyface writing; MESH reading, if stage 2 bumped to master | the `writePolyline` fix; MESH present in the bumped revision |

Stage 1 needs no bump and no patch. The first item of stage 2 also tells whether one overlay port
(master, with the fixes we need) can replace the in-tree port for everything.

## Tests

- **Committed fixtures**, generated by our own writer and hand-written where the writer cannot
  produce the case: a polyface with invisible edges, a polygon mesh closed in one direction, nested
  INSERTs with scale and rotation, an OCS-extruded entity, BYLAYER/BYBLOCK colors. They are small
  ASCII DXF files that need no licence beyond ours.
- **A round trip**: write a mesh as DXF, read it back, and compare vertex positions, faces and colors.
- **Real-world files** through the test dataset infrastructure (`tests/datasets/datasets.json`, `MESHLAB2_REQUIRE_DATASET`) (manifest
  with checksums and licences, skipped when absent): DXF and DWG exports from AutoCAD, SketchUp and
  Rhino, ideally of one drawing in both formats, which is also stage 2's gate. Sources with a clear
  licence are still to be found. The local AutoCAD 2013 plan stays local.
- The smoke and descriptor tiers cover the load and save options, as they do for every format.

## Open questions

1. **Arc bulges in polylines and LWPOLYLINEs**: sample them at a fixed angle, or keep the chord?
   The chord is what a mesh tool expects for faces; edges drawn as arcs would lose their shape.
2. **SOLID/TRACE**: off by default, or on? They are 2D fills, mostly hatching-like decoration in
   plans, but sometimes the only surface in a 2D drawing.
3. **Points and edges beside faces**: one mesh holding faces, loose edges and loose points, as the OBJ
   reader already allows, or faces only by default with a load option for the rest?
4. **Upstream**: the `writePolyline` fix is small and generic. Open a LibreCAD/libdxfrw pull
   request for it (your account), or keep it as a vcpkg overlay patch?
