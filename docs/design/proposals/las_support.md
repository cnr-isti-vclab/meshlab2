# LAS/LAZ Support

This document proposes reading and writing ASPRS LAS point clouds and their compressed form,
LAZ, in MeshLab. It also proposes the piece any georeferenced format needs and MeshLab lacked:
a **document origin**, so that coordinates in the millions keep their precision. The document
origin (§2) and the LAS plugin (`plugins/io_las`, stages 2 and 3) are implemented; what stage 2
left out is listed in [§10](#10-not-done-yet).

See also: [Load Options](load_options.md) (how the user chooses what to read),
[Data Model](../data_model.md) (layers, units, provenance),
[Memory Accounting](../memory_accounting.md), [Third-Party Code](../third_party.md),
`plugins/io_e57` (the other point-cloud format, and the one that measured the problem).

## Status

| Stage | What | State |
|---|---|---|
| 1 | Document origin: offset subtracted in double precision on load, added back on save; E57 first | done for E57, 2026-11-28 |
| 2 | `io_las`: LAS and LAZ through LASzip, read and write, fields as in §4 and §5 | done, 2026-11-29, less §10 |
| 3 | Load options for LAS: point budget, Keep GPS time, one option per field ([Load Options](load_options.md)) | done, 2026-11-29 |
| 4 | COPC: load a chosen level of detail or region of a cloud-optimized file | not started; optional |

## 1. What LAS is

The ASPRS LAS format (1.0 to 1.4) holds **one point cloud** and no faces. A header gives the
bounds, point count, **scale and offset**: each coordinate is a 32-bit integer `X`, and the
position is `X * scale + offset` in double precision. Point records come in formats 0 to 10:

- every format has intensity, return number and count, classification, scan angle, user
  data and point source ID;
- GPS time from format 1 on, RGB (16 bits per channel) in 2, 3, 5, 7, 8 and 10, near-infrared
  in 8 and 10, and waveform packets in 4, 5, 9 and 10;
- from 1.4 on, extra per-point fields of any type ("extra bytes", declared in a VLR). PDAL and
  others write normals there as `NormalX`/`NormalY`/`NormalZ`.

The coordinate system is a variable-length record (WKT in 1.4, GeoTIFF keys before), whose
linear unit is usually the meter and sometimes the US survey foot. LAZ is the same content
compressed losslessly by LASzip. COPC (cloud-optimized point cloud) is a LAZ 1.4 file whose
points are ordered in an octree described by an extra VLR. Any LAZ reader reads it whole.

## 2. The real problem: precision

`VCGVertex` stores positions in float (`vcg::vertex::Coord3f`, `src/core/vcgmesh.h`), and the
layer matrix is a float `QMatrix4x4` (`Document::meshTransform`). A float has a 24-bit mantissa.
At a UTM northing of 5,000,000 m it can only store multiples of 0.5 m, and at an easting of
500,000 m multiples of 3 cm. Most LAS files are in such coordinates. Moving the offset into the
layer matrix does not help, because the matrix is float too.

**Measured on E57**, which MeshLab already reads, 2026-11-25. A 100 × 100 grid with 1 mm
spacing was written as doubles with libE57Format and read back through `load_new_mesh`:

| File | Distinct x | Distinct y | Largest error |
|---|---|---|---|
| grid at (10, 20, 1) | 100 | 100 | 0.0 mm |
| grid at (500000, 5000000, 100), in the coordinates | 4 | 1 | 15.5 mm in x, 99.0 mm in y |
| grid at the origin, the scan pose translating it to (500000, 5000000, 100) | 4 | 1 | 15.5 mm in x, 99.0 mm in y |

The 10,000 points come back as 4 columns and 1 row: the survey is gone. The importer converts
each point to float after applying the scan pose
(`vcg::Point3f::Construct(rotation.Rotate(p) + translation)`, `plugins/io_e57/e57importplugin.cpp`)
and subtracts no offset, so a scan placed by its pose loses precision exactly as one stored in
absolute coordinates does.

**The document origin** (stage 1, implemented 2026-11-28 for E57). `Document` has an origin,
a `vcg::Point3d` in double precision (`Document::origin()`); every layer's coordinates are
relative to it.

- **Only georeferenced formats use it.** A format whose coordinates are true, survey ones
  (`MeshIOPlugin::isGeoreferenced`: E57 now, LAS next) subtracts the origin on load and adds
  it back on save. Every other format holds coordinates relative to it, both ways, so a
  project whose layers are float PLY files reopens where it was. Saving a non-georeferenced
  format with an origin set writes local coordinates and logs the origin to add.
- **On load**, the importer subtracts the origin **in double precision, before converting to
  float**: once the values are float the precision is already lost. The origin goes in and
  out through `MeshIOLoadContext` (`src/plugins/meshioplugin.h`), which replaced the
  `LengthUnit *outUnit` of the last `load` overload and is where load options will go. The
  photos' cameras (`loadRasters`) are relative to the same origin.
- **Which origin.** If the document has one, every new layer uses it, so layers still align.
  If it has none and the file is far from zero, the file proposes one, and the document adopts
  it when the layer is its only one (no other layer or raster, not inside a project), with a
  warning in the log that positions are now relative to it.
- **Refused** (2026-11-29): a layer the document could not hold precisely is not loaded, and
  the error says why and to open it in a new document. That is a layer still far from zero
  relative to the document's origin, which is also how a PLY or OBJ in true coordinates shows
  itself (read as relative, it would land the origin away from where it belongs), and a far
  file whose origin the document cannot adopt because it already holds layers. The check
  (`Document::originRefusal`) runs before anything is added, so a refused load, reload or
  import of layers leaves the document as it was. Until then such layers loaded anyway with a
  log warning, which was easy to miss.
- **Far** (`isFarFromZero`) means the float step at the bounding box's centre is coarser than
  1e-5 of its diagonal (`kFarFromZeroTolerance`), beyond about 84 diagonals from zero. Chosen
  2026-11-29 for the refusal: the earlier millionth (16 diagonals) would have refused a crop
  of a survey spanning 1 m, saved 100 m from the origin, which float holds to 4 micrometers. The
  first rule written here, "the centre farther from zero than the diagonal is long", gave an
  origin to a 2 m scan 5 m from zero, which loses nothing to float. E57
  proposes the corner of its bounding box rounded down to whole units; it reads the points
  relative to the first one, rounded, so it needs no second pass over the file.
- **Shown**: the status bar shows the origin when one is set, and the measuring tool's printed
  and saved points include it. Lengths are unaffected.
- **Kept** in the project as `<Origin x="..." y="..." z="..."/>`, a sibling of `<LengthUnit>`,
  which legacy MeshLab skips. A project's origin is taken only into an empty document;
  otherwise the log says the layers will be misplaced. *File > New* clears it.
- **Undone with the load that set it**: it is part of the undo state, like the unit. It is
  never edited by a filter.
- **Python**: `ms.document_origin()`, `(x, y, z)` or `None`.

**Per document, not per layer.** A per-layer origin would serve one case better, layers far
apart (tiles 50 km apart, two sites in one document), but it breaks the invariant every
multi-layer algorithm, the renderer and the trackball rely on: a layer's world position is its
matrix times its vertex. Each would have to reconcile origins, and folding their difference
into the float layer matrix only works when it is small, which is when one origin suffices.
CloudCompare's per-entity "global shift" offers to reuse the previous shift for the same
reason. Layers far from the document origin are refused instead, which keeps the common case,
tiles of one survey around the first one's origin, working: 100 tiles of 1 km over 10 km all
load. A per-layer origin would be a proposal of its own, and nothing here prevents it; it would
not help a file in true coordinates in a float format, whose precision is lost on reading.

The regression test is the grid above (`e57FarFromZeroKeepsItsPrecision`): 10,000 distinct
points, each within 0.01 mm, in the coordinates and placed by the pose, its camera too, and
true coordinates written back on save. `theDocumentOriginTravelsWithTheProject` covers the
project.

## 3. The library: LASzip

| | LASzip 3.5 | PDAL | LAStools (LASlib) | libLAS |
|---|---|---|---|---|
| Licence | Apache-2.0 | BSD | mixed, some parts proprietary | BSD |
| Dependencies | none | GDAL, PROJ, GeoTIFF, libxml2... | none | Boost, GDAL optional |
| Reads/writes LAS and LAZ, 1.4 | yes, through its C API (`laszip_api.h`) | yes | yes | no 1.4; abandoned |
| Extra bytes | yes | yes | yes | no |
| vcpkg | `laszip` 3.5.0 | `pdal` | `lastools` | `liblas` |

**LASzip.** It is a small library that reads and writes both plain LAS and LAZ through one API,
which is all an importer needs. PDAL is a pipeline framework, and its dependency chain is
far heavier than one file format justifies. The coordinate-system VLR is
kept as text (WKT) for the round trip, so no PROJ is needed: MeshLab does not reproject.

## 4. Import

| LAS | MeshLab |
|---|---|
| `X * scale + offset`, in double | position minus the document origin (§2), then float |
| RGB, 16 bits per channel | vertex color, scaled to 8 bits. Some writers store 0–255 in the 16-bit fields, so the scale is decided by the file's maximum, as the E57 importer uses color limits |
| intensity | vertex scalar (quality), so the color-map tools work on it immediately |
| classification | named `int` attribute `classification`, selectable by expression (`classification == 2` selects ground) |
| return number, number of returns, user data, point source ID | named `int` attributes `return_number`, `number_of_returns`, `user_data`, `point_source_id` |
| scan angle | named `float` attribute `scan_angle`, in degrees: LAS 1.4 counts 0.006°, which an `int` would round |
| GPS time | dropped unless the load option *Keep GPS time* asks for it; then the `float` attribute `gps_time`, in seconds after the earliest point read, whose time goes to the log (a float holds an absolute GPS time only to about a minute) |
| near-infrared | named `int` attribute `near_infrared` |
| extra bytes | named attributes; three named as normals become vertex normals |
| scan direction flag | named `int` attribute `scan_direction`, 0 or 1: it flips at the end of every scanline, so with the points in file order it marks the scanlines, which *Orient Point Cloud Normals by Scanlines (CGAL)* reads |
| synthetic, key-point, withheld and overlap flags | withheld points dropped (the standard says to ignore them), with a log line; the others as the named `int` attribute `flags`, laid out as LAS 1.4 does (1 synthetic, 2 key-point, 8 overlap) |
| waveform packets | dropped, with a log line |
| coordinate system VLR | the length unit through `MeshIOLoadContext::unit`: GeoTIFF's `ProjLinearUnitsGeoKey`, or the last `UNIT` of the WKT (meter, foot, US survey foot as foot, with a log line); unknown otherwise. The WKT is not kept yet (§10) |

A field that is zero on every point read makes no attribute. **Each field has a load option**
that reads it or leaves it out: *Keep intensity* (`keepIntensity`), *Keep color*, *Keep
classification*, *Keep returns* (both return attributes), *Keep scan angle*, *Keep user data*,
*Keep point source ID*, *Keep near-infrared*, *Keep flags* and *Keep scan direction* (2026-12-04),
all on by default, and *Keep GPS time*, off. A named attribute costs 4 bytes a point, 400 MB on 100 million points, so leaving
out what a task does not need is worth a reload; the scalar and the color are in every vertex
anyway, and their options only leave them unset. Every option is declared for every file, whether or not its
point format has the field: a script passing one set of options to a batch of tiles in
different formats is then not refused (§2 of [Load Options](load_options.md) refuses unknown
names). Expression filters read named
per-vertex `int`, `float` and `Point3f` attributes
(`plugins/filter_expression/expressionfilterplugin.cpp`), and those three types survive undo,
*Duplicate Layer* and `addMesh` (`copyVertexAttribute`, `src/core/document_internal.cpp`).

**Size.** One airborne tile is often 10 to 100 million points, a mobile or terrestrial
survey more. A vertex takes about 40 bytes before named attributes, so 100 million points is
about 4 GB. The default load is therefore not "everything" but **at most a point budget**,
30 million points (the load option *Point budget*, `maxPoints`; 0 reads all), by an even
stride. The stride keeps the scan pattern and needs no second pass. Above the budget the log
says how many points were read; *Reload with Options...* on the layer loads them all
([Load Options](load_options.md)). A spatially even subset is a filter's job once the points are
in. The budget is fixed rather than following the memory preferences (question 4).

## 5. Export

| MeshLab | LAS |
|---|---|
| a point-cloud layer (a mesh layer writes its vertices only, with a log line) | one file; `.laz` compressed, `.las` not |
| position plus the document origin | `X` with scale 0.001 file units by default, offset the document origin, or the bounding box minimum when there is none |
| vertex color | RGB, 8 bits scaled to 16 |
| scalar | intensity, rounded and clamped to 0–65535 |
| named attributes with the names of §4 | their standard fields; `gps_time` as it is, relative |
| normals, other named attributes | not written yet (§10) |
| unit and WKT | not written yet (§10) |

**LAS 1.2 unless 1.4 is needed** (question 1): point format 0 to 3 (GPS time when the layer
has `gps_time`, RGB when color is written), and 1.4 with format 6, 7 or 8 (near-infrared) when
a value does not fit 1.2 — a classification above 31, more than 7 returns, a scan angle
beyond ±90°, near-infrared, more than 2³² points. The offset is the document origin, or the
points' lowest corner rounded down, and the scale 0.001 file units, coarser by tens if the
extent would overflow the 32-bit integers.

## 6. COPC (stage 4)

A COPC file stores its points in octree order, and its hierarchy VLR gives the point range of
each node. Reading a level of detail, or the nodes inside a box, is then a seek and a read per
node, through LASzip's seek. That turns the point budget of §4 from a stride into a spatially
even subset, and lets a region of a national survey be opened without reading the rest. It is
a few hundred lines of hierarchy parsing, worth doing once stage 2 is in use.

## 7. Validation

- `tests/test_document.cpp`, with fixtures written by LASzip in the test rather than
  committed: `lasFarFromZeroKeepsItsPrecision` writes the survey grid of §2 as LAS 1.2
  (format 3, a GeoTIFF unit) and as LAZ 1.4 (format 7, a WKT unit, classifications above 31),
  every hundredth point withheld, and checks the origin, 9,900 distinct points within 1e-6 m,
  classification, intensity, color and unit, then saves as LAZ and checks the file's integers,
  version and format and reads it back to the same floats. `lasLoadOptions` checks
  the stride, `gps_time`, that a save with it writes format 3, and that the per-field options
  leave out the scalar, the color and `classification`, and accept near-infrared on a format
  without it. The E57 grid
  (`e57FarFromZeroKeepsItsPrecision`) is the regression test of stage 1.
- Still wanted: one real airborne tile in the dataset manifest ([Test Data](../test_data.md)),
  and a file with RGB stored in 8 bits.
- Descriptor and smoke tiers are unaffected, as for any importer.

## 8. Cost

| Piece | Estimate |
|---|---|
| Document origin, project element, Python, E57 adoption | 150–250 lines |
| `io_las` read and write | 500–700 lines |
| Load options for LAS (with [Load Options](load_options.md) in place) | under 100 lines |
| COPC level of detail | 300 lines |

One new vcpkg dependency, LASzip, with no further dependencies.

## 9. Open questions

1. ~~**LAS 1.4 or 1.2 on export.**~~ Settled 2026-11-29: 1.2 unless a value needs 1.4 (§5).
2. ~~**Origin on non-georeferenced formats.**~~ Settled 2026-11-28: they write local
   coordinates and the log gives the origin. A save option to write true ones can come later.
3. ~~**GPS time.**~~ Settled 2026-11-29: dropped unless the load option asks for it (§4).
4. ~~**The point budget.**~~ Settled 2026-11-29: 30 million, a load option.

## 10. Not done yet

- **Extra bytes** (LAS 1.4): neither read nor written, so normals and other named attributes
  do not round-trip through LAS; `NormalX/Y/Z` read as vertex normals belongs here.
- **The coordinate system** is read for its unit only. Keeping the WKT or GeoTIFF keys as layer
  metadata and writing them back needs a place for per-layer format metadata, which the data
  model does not have yet.
- **GPS time** is written back relative to the earliest point, since the offset has nowhere to
  live on the layer either; the load's log has it.
- **Edge of flight line, scanner channel** are not read. (Scan direction is, since
  2026-12-04: *Keep scan direction*.)
- **Intensity vs. scalar**: any scalar is written as intensity, clamped; a scalar that did not
  come from intensity would rather be an extra field.
