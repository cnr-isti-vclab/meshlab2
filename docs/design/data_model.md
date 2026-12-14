# Data Model

See also: [Architecture](architecture.md) · [Rendering](rendering.md) · [Memory Accounting](memory_accounting.md)

## Core Idea

MeshLab is **single-document, multi-view**: one `Document` owns canonical meshes and document-level state; widgets consume that state via Qt signals; the shared GPU cache lives in `Document`, while per-view rendering state stays in each `RenderWidget`.

## `Document` Ownership

`Document::MeshEntry` is the canonical mesh record. Each entry stores:

- identity/revision keys: `meshId`, `geometryRevision`, `materialRevision`, `selectionRevision`, `colorRevision`, `scalarRevision`
- render placement: `transform`
- source metadata: `name`, `sourcePath`, `ioMask`
- texture metadata: `textureFileNames`, `textureFilePaths`, `textureAssets`
- material metadata: `materialSet`
- `polygonFaceCount`: the logical face count of a faux-edge polygon mesh, -1 for a triangle mesh
- `pluginData`: immutable, shared intermediates a plugin keeps on the layer (`setLayerData`; see [Adding a Filter](adding_a_filter.md))
- mesh state: `visible`, `VCGMesh mesh`

`Document` also owns: remembered current mesh/raster indices, explicit active layer kind, document log (entries carry a `LogSource`, application or VCG, and a `LogLevel`: error, warning, info, debug), I/O and filter plugin managers, shared GPU cache, `DocumentUndoManager`, operation cancel flag, and memory accounting APIs (`cpuMeshMemoryStats`, `cpuImageMemoryStats`, `undoMemoryStats`; GPU figures come from `gpuCache().gpuMemoryStats()`). Optional Python bindings borrow or own a `Document` through `MeshSetCore`; the embedded console borrows the live `MainWindow` document and does not take ownership.

## Mesh Data Type

`VCGMesh` is a `vcg::tri::TriMesh` specialization. `VCGVertex` has fixed coordinate, normal, color, quality, and flag components plus optional OCF texture-coordinate and curvature-direction data. `VCGFace` has fixed vertex references, normal, color, quality, and flags plus optional OCF wedge texture coordinates, principal curvature directions, and algorithm-only adjacency/mark data. Principal curvature directions live on vertices or faces (`PD1`, `PD2`, `K1`, `K2`, both storable and kept by undo), with the maximal curvature first on either, as the libigl filter writes them and the curvature decorator draws them: *Compute Principal Curvature Directions per Face (TextureSignalProcessing)* writes faces, the other curvature filters vertices, and the two *Transfer Curvature Directions* filters convert between them through vcglib's cross-field interpolation, which can return the two directions in either order, so they put the pair back. The layer panel lists vertex directions as `CD` and face directions as `FCD`; no file format stores either. `VCGEdge` has fixed endpoint references, RGBA color, scalar, flags, and the edge half of vertex-edge adjacency; the vertex half is an optional OCF component, enabled only while a filter declares the `VE` preparation code. Because edge color storage is always allocated, `MeshEntry::ioMask & IOM_EDGECOLOR` is the semantic indication that meaningful per-edge colors are available.

A face's texture is the index of its first wedge, `WT(0).N()`, and a negative one -- vcglib's -1 -- means the face has **no texture**: its UVs mean nothing. Every face added to a mesh with OCF wedge texture coordinates starts that way, so the cap Trim Surface by Plane closes a cut with is untextured. Readers leave such a face out rather than reading texture 0 at its UVs: it is drawn untextured and is absent from the UV view and UV-space selection (`vcgFaceTextureGroup`, `vcgFaceCornerUV`); the UV measures count it as surface the mapping does not cover (`UvLayerUtils::buildUvLayer`); the atlas and packing filters carry it over unchanged. So anything that **writes** UVs must also set the index -- 0 for a single texture, as every parametrization filter does -- or the faces it maps read as untextured. Per-vertex texture coordinates carry no per-face texture, and their index is not reliably set, so it is never read as "no texture".

A **polygon mesh** is stored as triangles whose internal diagonals are faux edges (`IsF`), with `IOM_BITPOLYGONAL` in the mask and `polygonFaceCount` the number of polygons (`Clean::CountBitLargePolygons`, which also counts a polygon stored as a fan around a hidden vertex). Its face selection is kept to **whole polygons**, so it always names faces of the polygon mesh and is counted in polygons (`CountBitLargePolygons(mesh, true)`), by the layer panel and in the line a selection filter logs. Most selections are computed per triangle, so after every filter run the framework settles each polygon left partly selected (`keepPolygonsWhole` in `meshfilterpluginmanager.cpp`, through vcglib's `UpdateSelection::FacePolygonExpand`): a filter that replaces the selection -- one declaring `incrementalSelection` -- takes it whole, before the incremental OR-back; any other takes whole a polygon it added a triangle to and drops one it took a triangle from, so dilating, eroding and subtracting work per polygon. *Select by Screen Rectangle* and *Polygon* replace, add or subtract by their own `mode`, which the framework cannot see, so they take what the region hit to whole polygons themselves before combining it, as they grow it to components. That rule is decided per triangle, by center or by touch: a quad is hit when the center of either of its triangles is in the region.

### Texture numbering

A face's texture index names a material slot ([Materials and
USD](#materials-and-usd)), and a layer's images are numbered by one rule: slot *i*'s base color is
image *i*, and the images past the slots are the materials' other maps (normal, occlusion,
roughness, metallic, emissive). `enforceTextureNumbering` puts every import in that order,
reordering the images and the references to them when an importer listed them otherwise. So
`Document::meshImageCount` -- the images: what a texture picker, the UV view or *Save Texture*
offers -- and `Document::meshMaterialSlotCount` -- the slots: what a face's index names, and what
a filter that walks faces counts -- differ as soon as a material has more than a base color; a
layer with no materials has one slot per image. A filter that keeps the coordinates and makes new
base color images calls `replaceBaseColorTextures` (each slot keeps its other maps, factors and
name); one after which the old materials cannot follow calls `resetTextureAssociations`, and logs
the maps it dropped. The filters that project or bake into one texture -- *Transfer Color from
Visible Rasters to Texture* and its Texture Consolidation variant -- refuse a layer with more
than one (`moreThanOneTextureError`).

### Parametrization and resampling

A filter that gives a layer new texture coordinates carries
its textures across (`src/core/textureresampling.h`, the MeshLab side of vcglib's
`TextureResampling`): `beginParametrizationChange` records where every face was, and
`finishParametrizationChange`, once the faces hold their new coordinates, resamples every map of
every material onto them or, when the filter's *Resample textures* option (`resampleTextures`,
on by default) is off, removes the textures, since they no longer fit, and says so in the log.
There is one new slot per texture index the faces use, with the name and factors of the old
material most of its faces came from and every kind of map any of them had; a map one of them
lacked is filled with its neutral value, and a metallic-roughness image the old slot shared
stays shared. A texel that moved by a quarter turn and a whole number of texels is copied
exactly, any other is sampled bilinearly, and a tangent-space normal map is re-expressed in the
new tangent frame. Texels no face covers take the value of the chart next to them, four texels
deep, and push-pull fills the rest. The xatlas, per-triangle, patch, defragmentation and packing
filters resample this way; *Transfer Texture from Another Layer* does the same between two
layers with the same faces (correspondence *Same faces*), carrying every map, where its other
correspondences carry the base color only. The libigl and geogram parametrizations do not yet
([Texture Resampling Coverage](proposals/texture_resampling_coverage.md)).

## Named Scalars

A layer holds any number of named float scalars per element kind -- vertex, face, polyline
edge -- and one of each kind is **current**: VCGLib's `Q()`, present when `ioMask` says so
(`IOM_VERTQUALITY`, `IOM_FACEQUALITY`, `IOM_EDGEQUALITY`), with its name in
`MeshEntry::currentScalarNames`. An empty name reads as `quality`, the name of a scalar a file
brought or a filter left on a layer it created. The others are VCGLib named float attributes of
their element, and a name is stored once: the current scalar is never also an attribute.
A name is an identifier and not an expression variable (`MeshScalars::isValidName`), because
the expression filters read every scalar by its name: the current one under its name as well
as `q`, `fq` or `eq`, the stored ones with the other attributes. `MeshScalars::isExpressionVariable`
lists the variables and the parser's two constants; the descriptor tests hold it to the plugins'
`DefineVar` calls. Everything that reads the scalar -- filters, the renderer, the histogram -- reads the current
one, as before; files and Python reach the others by name (below). `MeshScalars` (`src/core/meshscalars.h`) is the one place that lists,
swaps (`makeCurrent`), renames and removes them; an attribute counts as a scalar by the type
VCGLib recorded at its creation, since VCGLib's own lookup matches an int or a color by size.
Integer attributes are not scalars yet (decision 2 of
[Named Scalars](history/scalar_fields.md#8-decisions-2026-12-02), now the proposal
[Integer Labels](proposals/integer_labels.md)), and the layer panel lists them as `I[...]`.

Naming is the framework's. A filter declares what its `VQ`, `FQ` and `EQ` are called in
`scalarOutputs` ([Adding a Filter](adding_a_filter.md)); `MeshFilterPluginManager::runFilter`
does the rest on the current layer. Before the run it sets the current scalar aside
(`MeshScalars::Aside`, an unnamed attribute, so it follows compaction and reordering) when the
run would replace it under another name, or declares it `@scratch`. After a run that changed
the layer, the new scalar takes its name, a stored scalar with that name is replaced (one
quantity, one name), the one it replaced is stored under its own name -- unless the run stored
a newer scalar of that name itself -- and a scratch scalar is put back; the step marks the
scalar change, so undo captures it. A failed run, or one that changed nothing, frees the copy.
The name can follow an enum or bool parameter, so *Compute Curvature (TrueForm)* leaves
`mean_curvature` by default and `gaussian_curvature` when asked for that. `@current` -- edits
in place, the scalar filters themselves, and an option that writes nothing to that element --
leaves the names as the run left them. Keeping the replaced scalar rather than dropping it costs four bytes per element
per scalar -- 400 MB on a 100-million-point LAS file -- where dropping it would lose work
silently; *Remove Scalar* and the panel make the cost visible. A quantity has one name
whichever backend computes it, so to compare two backends the user renames the first result
before running the second; there is no *Store As* parameter. A name can also come from a string parameter
(`@parameter:name`, the expression filters) or from the run (`@result`,
`MeshFilterRunResult::scalarNames`: the transfers, which take the source layer's name). A layer
a filter creates is named by the filter, since there is no scalar to keep there:
`MeshScalars::nameCurrent` for its own quantity, `carryNames` for values that are its sources'.
*Set Current Scalar*,
*Rename Scalar* and *Remove Scalar* (`filter_colorproc`) change the set, as filters so that each
change is an undo step and a line in a script; removing the current scalar leaves the element
without one.

What the framework does not name: a scalar a filter reads only under an option cannot be
declared, since `requireVertexQuality` would refuse a mesh without one when the option is off
(*Sample Surface by Voronoi Relaxation* under `quality_weighted`, which refuses a layer
without one in its own code; the quadric simplification under `QualityWeight`, which does not
check and reads whatever `Q()` holds);
`sample_volume`'s Poisson-filtered seed layer, whose scalar is VCGLib's working sum, stays
unnamed; and the sampling filters' `NearestFaceIndex` and `NearestVertexIndex` attributes are
float, so they list as scalars though they are indices
([Integer Labels](proposals/integer_labels.md)).

In undo the scalar attribute layer holds the current values and every named scalar
(`MeshAttributeLayer::namedScalars`), each relative to the geometry copy like the rest of the
layer -- a scalar whose values equal the copy's of that name stores its name alone -- and the
current names ride in `MeshSnapshot` by value. A swap, a rename or a removal therefore costs a
layer, not a copy of the mesh.

In files, the current scalar goes where each format keeps its one scalar, and its name travels
in `MeshIOLoadContext::currentScalarNames` (and `MeshIOSceneLayer`'s) on the way in, in
`MeshIOSaveOptions::currentScalarNames` (and `MeshIOSceneLayerView`'s), filled by the Document,
on the way out; the stored ones are the mesh's float attributes either way.
`prepareImportedMesh` takes a file's name only if it is a valid name no attribute of the
element has, and otherwise logs it and keeps `quality`. One rule in every format: the save mask
(`VQ`, `FQ`, `EQ`) decides whether the *current* scalar is written; the stored ones always are.

- **PLY** (`io_vcg`) keeps the current scalar in the standard `quality` property, which every
  PLY reader knows, and names it in a header comment, `comment current_vertex_scalar
  curvature` (likewise `face` and `edge`), when it is not `quality`. A stored vertex or face
  scalar is a float property of its own name; a name VCGLib reads into a standard field
  (`quality`, `radius`, `red`, `nx` ... -- `ImporterPLY`'s `VertDesc` and `FaceDesc`) is written
  as `scalar_<name>`, and so is one that would read back as escaped. Reading, every numeric
  property of `vertex` and `face` that VCGLib leaves alone becomes a stored scalar, whatever its
  type, read as float; a name that is not valid is made one (`MeshScalars::nameFrom`: `_` for
  each character an identifier cannot hold, before a leading digit, after an expression
  variable), giving way to those that are. VCGLib reads at most 64 of them per element (`MAX_USER_DATA`)
  and the load says which it left out. Stored *edge* scalars are not written: `PlyInfo` has no
  edge properties, so a polyline layer saved in a project keeps only its current one.
- **LAS** reads intensity as the current scalar `intensity`, and `scan_angle` and `gps_time`,
  when its load options keep them, as stored ones. Saving finds each field's scalar by name, current or stored
  (`MeshScalars::vertexField`); intensity, without a scalar of that name, is the current one
  unless that is `scan_angle` or `gps_time`. **E57** and **PTX** read intensity as `intensity`
  too, and E57 writes the scalar of that name, else the current one.

- **USD** writes every vertex scalar as `primvars:<name>`, the current one first, and
  `scalar_<name>` for `displayColor`, `displayOpacity`, `st` and the names that start that
  way. It reads none back.
- **Python**: `Mesh.vertex_scalar_array(name="")`, `face_scalar_array`, `edge_scalar_array`
  (the current scalar for an empty name), `scalar_names(element)`, current first, and
  `current_scalar_name(element)`.

### LAS and LAZ

**LAS and LAZ** (`plugins/io_las`, through LASzip) read LAS 1.0 to 1.4, compressed or not,
every point not marked withheld. Each per-point field is read under a load option of its own,
all on by default but *Keep GPS time*, and every option is declared for every file whatever its
point format, so a script passing one set of options to a batch of tiles is not refused:

| Field | Becomes | Option |
| --- | --- | --- |
| intensity | the current scalar `intensity` | *Keep intensity* |
| RGB | the vertex color | *Keep color* |
| classification | int attribute `classification` | *Keep classification* |
| return number, number of returns | int attributes `return_number`, `number_of_returns` | *Keep returns* |
| scan angle | stored scalar `scan_angle`, degrees | *Keep scan angle* |
| user data | int attribute `user_data` | *Keep user data* |
| point source ID | int attribute `point_source_id` | *Keep point source ID* |
| near-infrared (formats 8, 10) | int attribute `near_infrared` | *Keep near-infrared* |
| synthetic, key-point, overlap bits | int attribute `flags` (1, 2, 8) | *Keep flags* |
| scan direction flag | int attribute `scan_direction`, 0 or 1 | *Keep scan direction* |
| GPS time | stored scalar `gps_time`, seconds after the file's first point | *Keep GPS time* (off) |

A field that is zero on every point read is not kept. The scan direction flips at the end of
every scanline, so with the points in file order it marks the scanlines, which *Orient Point
Cloud Normals by Scanlines (CGAL)* reads; a filter that reorders the vertices first breaks it.
A *Point budget* (default 30 million, 0 for none) reads a larger file at an even stride, which
keeps the scan pattern, and the log says how many points were skipped. The coordinate system is
read for its length unit only (GeoTIFF `ProjLinearUnitsGeoKey` or the WKT's last `UNIT`).
Saving writes LAS 1.2 (point formats 0 to 3) unless a value needs 1.4 (formats 6 to 8: a
classification above 31, more than 7 returns, a scan angle beyond ±90°, near-infrared, more
than 4 billion points); true coordinates (the document origin added back, in double) at 0.001
file units; intensity from the scalar of that name, else the current one, clamped to 0..65535;
color at 16 bits; and every attribute above back to its field. GPS time is written relative to
the earliest point, since its offset has nowhere to live on the layer.

## Raster Data Type

`Document::RasterEntry` is the canonical raster-layer record. Each entry stores:

- identity/revision keys: `rasterId`, `imageRevision`, `cameraRevision`
- source metadata: `name`, `sourcePath`
- layer state: `visible`, `currentPlaneIndex`
- camera state: `CameraShot shot`, a pinhole camera, and `CameraLens lens`
- image data: `std::vector<RasterPlane> planes`

**Lens boundary.** The camera every consumer sees -- filters, depth buffers, the raster view --
is the pinhole `shot`, always. The `lens` (`vcg::LensDistortion<double>`, OpenCV's Brown-Conrady
model, `vcglib/vcg/math/lens_distortion.h`; the identity for a pinhole photo) relates the photo as
shot, which is what a plane file holds, to the image the pinhole camera describes, which is what
a plane holds in memory. It is applied where a plane is decoded, `Document::ensureRasterPlaneImage
(raster, plane)`, and by *Import Image to Current Raster*: `CameraShot::undistortImage` resamples
the photo at the same size and with the same intrinsics, leaving transparent what the photo does
not cover and what lies past a fold of the lens model (`IsInvertibleAt`). A plane whose file was
written from memory (`saveRasterPlaneImage`, a project save) is in the camera's frame already and
says so (`RasterPlane::sourceUndistorted`, `undistorted="1"` in the `.mlp`), so it is not
undistorted twice. `setRasterLens` is an undo step that advances both revisions and drops the
planes decoded from photos, which then decode through the new lens; an edit made in memory to
such a plane is dropped with it, as it was in the old lens's frame. The layer panel's
thumbnails read the files directly and show the photos as shot.

Why the boundary is there: a lens applied by every consumer instead was rejected, since the GPU
raster view cannot put a lens in a matrix and would need the undistorted image anyway; and
vcglib's own one-parameter radial model in `vcg::Camera` was removed outright (it was used by
no file, and its inverse was wrong), so `vcg::Camera` is a pure pinhole or orthographic camera.
The Brown-Conrady model (radial `k1..k6`, tangential `p1, p2`, OpenCV's order) covers COLMAP's
`SIMPLE_RADIAL`, `RADIAL`, `OPENCV` and `FULL_OPENCV` and the Brown exports of RealityScan and
Metashape (Metashape's aspect term `b1` goes into the intrinsics; its skew `b2` cannot be
represented and is refused). There is no model enum yet: an equidistant fisheye
(`OPENCV_FISHEYE`) is deferred until a dataset needs one, and the `.mlp`'s `LensModel` refuses a
model it does not know rather than reading the photo as pinhole. A known defect found on the
way (2026-11-02), not caused by the lens: vcglib's PLY `camera` element does not read back the
same from binary and ASCII files, so the same shot written both ways projects a point to
different pixels. How the lens was planned and carried out, with the vcglib and old-MeshLab
audits, is [recorded in history](history/camera_lens_model.md).

`RasterPlane` records a semantic role (`RGBA`, `MaskUInt8`, `MaskFloat`, `DepthFloat`, or extra float/RGBA planes), display/source metadata, pixel size, and optional `QImage` payload. The current implementation loads ordinary raster images as RGBA planes and keeps the plane abstraction ready for mask/depth/extra image channels.

The planes of a raster share its camera, and everything that reads a raster's image -- the raster view, the color projection and texturing filters -- reads its current plane at the camera's `ViewportPx`, pixel for pixel. *Import Image to Current Raster* (`filter_layer`) replaces the current plane with an image file or adds one as a new current plane, keeping the camera. An image of another resolution with the same aspect ratio can replace a raster's only plane, and the camera then takes that resolution (`vcg::Camera::RescaleViewportPx`: `ViewportPx` and `CenterPx` scale with the pixels, `PixelSizeMm` inversely, `FocalMm` stays; the lens, being normalized, does not change); any other plane must have the camera's resolution.

`CameraShot` (`src/core/camerashot.*`) wraps a VCG shot for raster and snapshot workflows. It stores viewport, pixel size, focal length, camera type, and extrinsics -- no lens distortion, which is the raster's `lens` -- and exposes projection/unprojection, depth, view-matrix, and projection-matrix helpers. `readVcgCameraXml` / `writeVcgCameraXml` are the one reader and writer of the `VCGCamera` element, for the `.mlp` and for *Import/Export Cameras* (`filter_layer`), with the lens in `LensModel="brown" LensParams="k1 k2 p1 p2 k3 k4 k5 k6"`, written only when it is not the identity; `LensDistortion`, old MeshLab's radial model, is written as `"0 0"` and a non-zero one read is dropped with a warning.

## Layer Provenance

A mesh layer carries three separate pieces of information about where it came from and whether it is saved.

| | Field | What it is |
|---|---|---|
| Name | `MeshEntry::name` | The label: what the panel, the grid-view captions and a project's `label` attribute show, and what the user edits. On load it is the file's name, extension included, or the project's `label`. Renaming changes only this. `addMesh()` makes it unique (" 2", " 3", ...); `duplicateMesh()` names the copy "<name> copy", and loading and renaming do not check. |
| File | `MeshEntry::sourcePath` | The full path of the layer's file, or empty: the file it was loaded from, or last saved to -- saving names the layer's file, as in any document application, and a label that was still the old file's name follows. Reload reads it; a project writes it (relative to the project folder) as the `MLMesh` `filename`. Undo does not take a save back: restoring a state puts back the file the document last read or wrote for that layer, not the one the state was captured with. |
| Stored | `Document::meshStoredState`, `meshTextureStoredState` | Whether a file holds what the document holds: `NotStored` (no file), `Changed` (a file did when last read or written, and one of the layer's revisions has moved since), `Stored`. Recorded at load, reload and save, in `m_storedMeshes` (by `meshId`: file and the five revisions) and `m_storedImages` (by `QImage::cacheKey`: the file holding exactly that texture image, or the mesh file for one packed in a glb or 3mf). Neither is part of the undo state, so undoing past a save shows the layer changed and undoing back shows it stored again. That needs revisions that are never reused, so every revision draws from the document's geometry counter. |

The Layers panel labels each mesh layer, and each texture and raster plane under it,
by its stored state: **Saved** when a file holds it, **Modified** when it has changed
since the file was read or written, and **Not saved** when no file holds it. Mesh rows
show the label in a separate trailing area in the tree and in the **Status** table column.
Texture and raster-plane metadata begin with the same label. The current-row highlight
uses the palette's selected-text color, so status does not depend on distinguishing an
empty dot from a filled one. A raster plane counts as held while its image is the one
last read from or written to its file (`RasterPlane::sourceImageKey`, compared with
`QImage::cacheKey`, which an edit changes). The tooltip says which file, or that it is
inside its mesh file (a texture packed in a glb). Layers added through `Document::addMesh()`
and `duplicateMesh()` have no file and are **Not saved** until saved. A selection change
rebuilds the panel only when it changes the stored state, so painting a selection stays cheap.

A texture can be saved on its own (`Document::saveMeshTexture`, *Save Texture...* on a texture row, Python `save_current_mesh_texture`), and a raster plane likewise (`saveRasterPlaneImage`, *Save Plane Image...*), in any format the installed image plugins write, picked by the suffix. The texture or plane then lives in that file; when it is not the file the layer's mesh refers to, the layer is changed (its material revision moves) until the mesh is saved too.

The mesh table's Status column can be sorted independently of the layer name. This is
stored state, rather than provenance: a generated layer becomes Saved when written to a file.

## Signals and Reactivity

- mesh lifecycle: `meshAdded`, `meshRemoved`, `meshDataChanged`, `meshSelectionChanged`
- raster lifecycle/data: `rasterAdded`, `rasterRemoved`, `rasterDataChanged`
- selection/visibility: `currentMeshChanged`, `currentRasterChanged`, `currentLayerChanged`, `meshVisibilityChanged`, `rasterVisibilityChanged`
- progress: `loadProgress*`, `filterProgress*`
- logging: `logCleared`, `logMessageAdded`
- undo/redo: `undoRedoStateChanged`

## I/O Model

`Document::loadMesh()`: resolves import plugin, runs plugin load, resolves the format's load options and hands them to the importer ([Load Options](proposals/load_options.md): `MeshIOPlugin::loadParameters`, kept in `MeshEntry::loadOptions`; `io_vcg`'s STL reader merges duplicate vertices unless its `mergeDuplicateVertices` option is off), compacts imported mesh storage, updates the bbox, computes the normals the file lacks (`computeMissingNormals`: imported vertex normals are kept as given, smooth ones generated only when absent, and face normals always computed unless the file brings them together with vertex normals, so every mesh enters the document with valid face normals), initializes transform and material set, resolves texture paths/assets (`findTextureFile` in `meshioplugin.h`, shared with the importers that check their textures themselves -- glTF, USD, FBX: a name not found where the file says is guessed from the tails of its path, the file name in the mesh's folder, its parent and their subfolders ignoring case, then another image extension, and each guess is a log warning), logs stats, records the stored state and the document folder, appends entry, emits signals. `reloadMesh(index)` follows the same path while preserving mesh identity and the layer's name; it adopts no unit, but reads a georeferenced file relative to the document origin. `importLayers(filename)` reads a scene file (`MeshIOPlugin::holdsScenes`: USD, glTF, FBX, and PTX, whose scans `loadMesh` merges into one layer) as several layers, each with its matrix and label and no file of its own, and `exportVisibleLayers(filename)` writes the visible layers into one (`savesScenes`: USD only) ([Materials and USD](#materials-and-usd); the design in [USD Support §5](history/usd_support.md#5-stage-2-scenes)). All three share `prepareImportedMesh` and `logImportedMesh` for what follows the importer, and `CallbackScope` for the progress callback. The VCG PLY path recognizes edge endpoint indices plus `red`/`green`/`blue` and optional `alpha` properties (including `diffuse_*` aliases), sets `IOM_EDGECOLOR`, and defaults missing edge alpha to 255. A `quality` property on the edge element, `float` or `double`, is read as the edge scalar and sets `IOM_EDGEQUALITY`.

glTF and GLB geometry readers validate each accessor against its declared buffer view and
the backing buffer before reading. The last element must fit in the view, with no trailing
stride padding required. A primitive with an invalid explicit index accessor is skipped.
The scene walk rejects cycles on its active path and hierarchies deeper than 128 nodes.

The E57 importer checks spherical image metadata before generating pinhole rasters.
It limits the output side to 16,384 pixels and the total output per panorama to
128 Mi pixels or eight times the decoded source pixel count, whichever is smaller.
A panorama that exceeds the limits or cannot be allocated is skipped with a warning.
Its point cloud and other images can still be imported.

`Document::loadRasterImage()`: loads a `QImage`, creates a `RasterEntry` with an RGBA `RasterPlane`, appends the raster layer, makes it current, and emits raster/current-layer signals. Ordinary image loads do not synthesize a calibrated camera; callers such as snapshot capture can pass a `CameraShot` through `addRasterImage(...)`, and raster-mode mesh projection is enabled only when that shot is valid.

`Document::loadMeshLabProject()`: parses MeshLab project (`.mlp`) files directly -- or a COLMAP sparse model, opened by its `cameras.txt` or `cameras.bin` (`document_colmap.cpp`, text or binary), whose images become rasters with their pinhole cameras and lenses and whose points a colored point cloud layer, *COLMAP points*, with the reprojection of COLMAP's observations logged. The images are sorted by name (COLMAP's ids say nothing about the order of shooting) and looked for in `images/` or the folder itself, from the model's folder up two levels; a camera model the lens cannot represent (the fisheye ones, FOV) refuses the whole model, naming it; and a COLMAP model is not a project to save over, so *Save Project* starts a new `.mlp`. A scene exported z-up is turned with *Transform* on the layers and *Rotate Cameras* on the rasters, the same quarter turn on both; `Document::isProjectFile` says which files it takes -- loads referenced meshes through the normal mesh plugin path -- passing each one's project label and transform to `loadMesh()`, so a layer is announced already named and placed rather than at the origin under its file name -- creates raster entries from project raster planes, stores project `CameraShot` data, records a `load_project` script action, and groups the operation under one undo step. Missing mesh files are logged and skipped; missing raster plane images are logged but still kept as plane metadata with a viewport-size fallback when possible.

`Document::saveMesh(...)`: resolves export plugin, passes `MeshIOSaveOptions` (mask, binary, embed textures, copy associated textures, Draco options). Textures follow one rule in every format that stores them (PLY, OBJ, glTF): one whose image a file holds -- by `m_storedImages`, not by the asset's own path, which undo may have brought back stale -- is copied or referred to there (PLY and OBJ by a path relative to the mesh unless "copy associated textures" is on; glTF always copies, and no longer re-encodes a JPEG); one no file holds is written next to the mesh from its image under its name, suffixed when that is taken, whatever the options. The saver reports where each texture now is (`MeshIOTextureContext::savedTexturePaths`); the layer then takes the saved file as its own and the textures their files, and the stored state is recorded. PLY export exposes edge indices and edge color in the save mask and writes per-edge RGBA in both ASCII and binary modes when requested, and the edge scalar as `quality` (`IOM_EDGEQUALITY`), which a filter requires with `requireEdgeQuality`.

`Document::saveMeshLabProject(...)`: writes a `.mlp` project from the current document. A layer it writes goes through `saveMesh`, so it takes the written file as its own and is recorded as stored; the save also repoints the raster planes it writes or copies to their files, and makes the project file and its folder the document's.

Each mesh layer is sorted by its stored state (see [Layer Provenance](#layer-provenance)). Every write goes through `saveMesh`, so it writes the layer's textures that no file holds beside it, takes the written file as the layer's own and records it as stored: the next project save writes only what changed since.

| Layer | What the save does | Project `filename` |
|---|---|---|
| No file (**Not saved**) | Always written, as PLY, to `meshes/<name>.ply` in the project folder. The name keeps to `[A-Za-z0-9_.-]` and gets `_1`, `_2` ... when the name is taken on disk or by another layer in the same save, so two layers called "scan" become `scan.ply` and `scan_1.ply`. | `meshes/<name>.ply` |
| File in the project folder, changed (**Modified**), with "Re-save changed meshes" on (the default) | Written back over its own file. | its file |
| File outside the project folder | Refused unless "Copy files to project folder" is on; then saved into `meshes/` under a unique name in its own format (PLY when that cannot be written), with every texture copied beside it. A layer is saved rather than its file copied, because its texture references are relative to it. | the copy |
| File in the project folder otherwise | Not written; referenced where it is. | its file |

`saveMeshLabProjectKeepsLayersWithoutAFile` checks that a layer with no file is written even when unmodified, as a filter-created layer is.

Options (`MeshLabProjectSaveOptions`, offered by the Save Project dialog): `onlyVisibleMeshes` leaves hidden layers out of the project altogether; `saveModifiedMeshes` is the re-save above; `copyFiles` lets the save proceed when some referenced meshes or rasters live outside the project folder. Without it, such a project is refused with an error rather than saved with paths that would break when the folder moves. With it meshes are saved into `meshes/` as above and raster images copied into `images/`, each under a unique name, and the project -- and the document -- name the copies. A snapshot plane with no file is written to `images/` (`saveRasterPlaneImage`). Paths in the file are relative to the project folder.

**Folder** (`Document::directory()`): where new saves start, what the Layers panel shows paths against (`displayPath`: relative when inside the folder or one level up, absolute otherwise), and where a `filesave` parameter given as a bare name goes. It is the project's folder once a project is loaded or saved; before that, the folder of the first mesh loaded or saved; or what the user sets with the status-bar button, before the unit. `clearAllLayers()` clears it. It never resolves a mesh's own textures, which stay relative to that mesh's file as every format stores them. Not part of the undo state.

**Unit** (`Document::unit()`, `LengthUnit` in `lengthunit.h`): what the coordinates are measured in --
micrometers, millimeters, centimeters, meters, kilometers, inches or feet -- as far as it is known. Most
mesh formats do not say, so it is `Unknown` until the user sets it, or a project that holds one or
a file that states its unit does.
It is a label and changes no coordinate; it names the absolute half of an abs/perc parameter and the lengths the measure tool shows and saves.
The user sets it with the *Set Unit* filter (`set_unit`, category `Document`, in the layer plugin), which
the status bar's unit menu runs, so a change is in the action history and a generated script like any
other (`ms.set_unit(unit="mm")`; the parameter spells each unit as `LengthUnits::scriptId()` does, the
symbol in ASCII, `um` for µm, and `not_set`). Its default is the `@documentUnit` token, the unit the
document has, so the filter panel opens on it. *Scale to Known Length* sets it too, when the document has
none, to the unit of the length it is given; when the document has one, it converts the length into it
(`LengthUnits::metersPer`) and leaves the unit alone. It is
in the undo state (`UndoState::unit`) and setting it is an undo step ("Set Unit"; the same unit again is
no step), `File > New` (`clearAllLayers()`) forgets it, and `unitChanged()` tells the interface. In the
project it is `<LengthUnit name="mm"/>` after the visibility sets, written only when set and read by its
symbol, so an old version skips it and a symbol this version lacks reads as not set; a project without
one leaves the unit of the document it is loaded into as it is; it is applied before the project's layers
are loaded, so that their files have to agree with it. Old MeshLab reads only `MeshGroup` and `RasterGroup`
and skips the other elements, so a project with the unit opens there unchanged.

*Formats that know their unit* report it through the extended `MeshIOPlugin::load` (`MeshIOLoadContext::unit`,
left `Unknown` by the formats that say none: PLY, OBJ, STL, OFF): glTF/GLB and E57 are in meters by their
definitions, and 3MF carries a unit in the file -- millimeters when it names none, which is what the
specification says. `Document::loadMesh` hands it to `adoptFileUnit`: it becomes the document's unit only
when the loaded layer is the only one and no unit is set, so a document with layers of unknown unit is not
told a guess; a unit the user chose is kept, a disagreeing file is reported in the log as a warning, and
nothing is ever converted. The adoption is part of the load's undo step. On the way out `saveMesh` puts the
document's unit in `MeshIOSaveOptions::unit`, which the 3MF writer records (it can name every unit but
kilometers, which it leaves out, with a note in the log); glTF and E57 have nowhere to say it.

**Frames are kept** (decided 2026-11-28). MeshLab reads a file's coordinates in the file's own
frame, for every format: an importer does not turn, flip or re-center what it reads to suit
MeshLab's conventions, so that what is saved back is what was read. Changing the frame is the
user's choice, never automatic and never the default, and when it happens the log says so
plainly. The one such choice today is the `rotateYUpToZUp` load option of the formats that
declare an up axis (USD's `upAxis`, glTF's +Y by definition; `UpAxisOption` in
`src/plugins/meshioplugin.cpp`): off by default, it rotates by +90 degrees about X, and a Y-up
file leaves a log line either way. MeshLab's default view is itself Y-up (an identity trackball
shows +Y as up), so a Y-up file read as it is stands as its author meant. Precision is the one
reason coordinates change on their own, and then only by a translation that is kept and given
back: the document origin, below. A writer that must declare an up axis declares the view's,
+Y (USD's `upAxis`; glTF is Y-up by definition), so a Y-up file read as it is comes back as it
was; a Z-up one comes back declared Y-up until a layer records the frame it came from.

**Origin** (`Document::origin()`, a `std::optional<vcg::Point3d>`): the point, in true coordinates and
double precision, that every layer's coordinates are relative to, so that survey coordinates in the
millions stay precise in float vertices (at 5,000,000 a float keeps multiples of 0.5). Unset for
everyday meshes. Only a load sets it, and only a georeferenced format uses it
(`MeshIOPlugin::isGeoreferenced`: E57 and LAS): its importer subtracts the origin in double before converting to
float and its exporter adds it back (`MeshIOLoadContext::origin`, `MeshIOSaveOptions::origin`, which
`loadMesh`, `reloadMesh` and `saveMesh` fill in); every other format holds coordinates relative to it both
ways, and a save in one logs the origin to add. Given no origin, such an importer chooses one when the file
is far from zero (`isFarFromZero`: the float step at the box centre is coarser than 1e-5 of its
diagonal, `kFarFromZeroTolerance`; `GeoreferencedPlacement` is the one implementation), and `adoptFileOrigin` makes it the document's, with a log
warning, when the layer is the only one (no raster, not inside a project). A layer the document could not
hold precisely is refused before anything is added (`originRefusal`): one far from zero relative to the
origin, as a file in true coordinates is, or a far file whose origin the document cannot adopt. It is in the undo state
(`UndoState::origin`), so undoing the load that set it unsets it; `clearAllLayers()` forgets it and
`originChanged()` tells the interface (the status bar shows it). In the project it is
`<Origin x= y= z=/>` after `<LengthUnit>`, applied before the layers and only into an empty document.
The measure tool's printed and saved points include it; Python reads it with `ms.document_origin()`.
It is per document, not per layer: a per-layer origin would serve layers far apart (tiles 50 km
apart, two sites in one document) better, but it breaks the invariant every multi-layer algorithm,
the renderer and the trackball rely on, that a layer's world position is its matrix times its
vertex, and folding the difference of two origins into the float layer matrix only works when it is
small, which is when one origin suffices. Layers far from the document origin are refused instead,
which keeps the common case working: 100 tiles of 1 km over 10 km, around the first one's origin,
all load. The measurements behind it are in [LAS Support §2](history/las_support.md#2-the-real-problem-precision).

**Visibility sets** (`Document::visibilitySets()`): a name and the persistent `meshId`s of the layers that show together, kept in the document, in the `.mlp` and in the undo state (`UndoState::visibilitySets`, captured and restored with the layers, so their ids stay valid): adding, redefining, renaming and deleting one are undo steps, each with the usual guard so that one made inside an open step -- a project load -- belongs to it. Showing one is not a step, as the layer panel's eye is not. A filter can leave one (`MeshFilterRunResult::visibilitySets`, by layer index): the framework stores it with `addVisibilitySet` inside the filter's own undo step, from the indices as they stand when the filter returns, under `uniqueVisibilitySetName` (a taken name gets " 2", " 3" ..., as a layer's does), so each run leaves a set of its own. A filter can take a set as a parameter (`visibilityset`, whose value is the set's name; `indexOfVisibilitySet`, `visibilitySetMeshIndices`). `moveVisibilitySet` reorders them (an undo step; the Alt+number keys follow the order). `addToVisibilitySet` and `removeFromVisibilitySet` edit a set a layer at a time (each an undo step unless it changes nothing). `showVisibilitySet(i, addToVisible)` goes through `setMeshVisible`, so it acts on the current view, as the layer panel's eye does; `visibilitySetIsShown(i)` is whether the visible layers are exactly the set's; a layer that is gone is not in the set any more, and `clearAllLayers()` (File > New) drops the sets. In the file they follow `RasterGroup` as `<VisibilitySets><VisibilitySet name="..." meshes="0 2"/></VisibilitySets>`, each number the position of an `MLMesh` among those written, so that a layer left out of the file (`onlyVisibleMeshes`, an empty path) does not shift the others; a set left with no layer is not written, and a loaded one maps the positions to the ids the layers got. Old versions skip the element. Rasters have no sets.

The file records each mesh layer's `label` (the name), `filename` and transform (six decimals). Hidden mesh layers carry `visible="0"` on their `MLMesh` entry. An entry without that attribute opens visible. Saving records the document's mesh visibility, which follows the active view in the GUI. Opening applies it to the loaded meshes in every view. A raster layer records its `label`, camera (`VCGCamera`) and planes, each with its own file; a plane without a file (a snapshot) is written to `images/<name>.png`, or `images/<name>_<plane>.png` after the first. A loaded raster makes its last plane current, as MeshLab always has, so that a plane added to a raster is current again after a reload; which plane was current is not stored. Relative paths are resolved as text (`QDir::cleanPath`), the inverse of how they are written, so that a project in a symlinked folder (`/tmp`, `/var` on macOS) still finds the files outside it.

Also exposes: `openDialogFilter()`, `saveDialogFilter()`, `saveMaskCapability()`, `importSupportedExtensions()`, `exportSupportedExtensions()`, `importPluginInfos()`, `exportPluginInfos()`.

### Materials and USD

A layer's material set (`MeshIOMaterialSet`, `src/plugins/meshioplugin.h`) is a list of
**slots**, one per material: the metallic-roughness model glTF 2.0 and USD's
`UsdPreviewSurface` share. A slot (`MeshIOMaterialSlot`) holds six texture references -- base
color, normal, occlusion, roughness, metallic, emissive -- each a file or an in-memory asset
with the channel it is read from (`MeshIOTextureChannel`: RGB, or one of R, G, B, A, since glTF
packs roughness in green and metallic in blue of one image and USD names the output it
connects), and the factors: `normalScale`, `occlusionStrength`, `roughnessFactor` (all 1),
`baseColorFactor` (RGBA, its alpha the opacity), `metallicFactor` (0, a dielectric, unless a
file says otherwise; glTF's importer applies glTF's own default, 1), `emissiveFactor` (0),
`alphaMode` (opaque, mask, blend) and `alphaCutoff` (0.5). `forEachTextureRef` is the one walk
over a slot's references, so a reference added to the slot is seen everywhere. glTF and USD
read every input into the slot and write every input back, so neither loses material data on a
round trip; what the view draws of it is in [Rendering](rendering.md). A material whose base
color is a constant rather than a texture gives its faces a face color and no slot (texture
index -1), because a slot is a texture group to the renderer; its metallic, emissive and
alpha are not kept.

glTF writes roughness and metallic as one image, green and blue: the slot's own image when it
already names both channels that way (or there is no metallic map and the factor is 0), else
one packed from the two. USD connects each input to its own `UsdUVTexture`, the factor as the
texture's `scale`; a normal map is read raw and remapped from [0, 1] to [-1, 1], the normal
scale *s* as scale (2*s*, 2*s*, 2) and bias (-*s*, -*s*, -1); opacity is the base color factor's
alpha, read through the base texture's alpha unless the material is opaque, and a mask's cutoff
is `opacityThreshold`. USD has no occlusion strength, so a slot whose strength is not 1 writes
its map at full strength; `ior` and `displacement` are dropped with a log line.

**USD** (`plugins/io_usd`, through LightUSD's `next` core and Tydra Next, a pinned submodule
in `external/lightusd`; OpenUSD's vcpkg port is shared-only) reads `.usda`, `.usdc` and `.usdz`.
*Open* flattens the stage into one layer: every `Mesh` under the default prim (or the root),
references resolved and instances expanded, each at its world transform; `Points` prims become
vertices and `BasisCurves` polylines. Polygons are triangulated by Tydra, the diagonals becoming
faux edges (`IOM_BITPOLYGONAL`); `leftHanded` and a mirroring world transform reverse the
winding; invisible prims are skipped (prim `purpose` is not looked at: proxy and guide prims are
read like the others). faceVarying normals are averaged per vertex, since a face has no
per-corner normal; texture coordinates are always per wedge. A stage that does not author
`metersPerUnit` is in centimeters, by the specification, and the log says so; `upAxis` is kept
as the file has it, and the `rotateYUpToZUp` load option turns it (see "Frames are kept"
above). Textures inside a `.usdz` are decoded from the package into in-memory assets.
*Save* writes one layer: `upAxis` Y and the document's unit, a material bound on the mesh when
every face has the same slot, else through GeomSubsets whose family is a `partition`
(`nonOverlapping` when some faces have none), edges as linear `BasisCurves` (one curve per
chain of `Clean::EdgeMeshChains`, so shared vertices stay shared), every vertex scalar as a
primvar (above), and texture paths relative to the file unless they are copied; a `.usdz`
stores its entries uncompressed with `root.usdc` first. *Import Layers* makes a layer of each
`Mesh`, `Points` and `BasisCurves` prim, in the prim's own coordinates with its world transform
as the layer matrix and its `displayName` (or name) as the label, an invisible prim a hidden
layer, in one undo step recorded as `import_layers`; *Export Visible Layers* writes each
visible layer as a prim under `/World`, named from its label, the matrix as
`xformOp:transform` (not baked), materials under `/World/Looks`, a texture used by several
layers once. An export changes no layer and no layer's file.

3MF is the other format written as a scene (`io_3mf`): *Import Layers* makes a layer of each
build item, labelled by its object's name (or part number), the item's transform as the layer
matrix and its components baked in; *Export Visible Layers* writes each visible layer as a mesh
object and build item, the matrix as the item's transform (affine only) and a texture several
layers use once. 3MF colors the corners of a triangle: the writer gives every corner its vertex's
color, or the face's, and the reader turns corner colors back into face colors when each
triangle has one color, vertex colors when every vertex has one color wherever it is used, and
otherwise face colors averaged over the corners, saying so in the log. A triangle holds one
property, so a textured triangle is written with its texture and not its colors; composite
materials and multi-properties are not read, and the log names them. A save with no mask (a project
save, Python's `save_current_mesh`) writes what the layer holds:
`Document::saveMesh` fills the mask with `Document::defaultSaveMask`, the default the Save
dialog proposes.

## Filter Model

Metadata: `filterInfos()`. Descriptors can be loaded declaratively from filter JSON resources via `FilterDescriptorLoader`, including validated ordered `categories` (first entry primary, later entries cross-listings), structured `provenance`, CSL-style publication `references`, tags, requirements, input/parameter preparation codes (`FF`, `VF`, `VTex`/`VT`, `WTex`/`WT`, `BorderFF`, `BorderVF`, `CurvDir`, normals, bbox, marks), cleanup hooks, dynamic bounds/default tokens, texture input/output references, mesh parameters with their own requirements/preparation, point/vector parameters, camera/render-state parameters, incremental selection, `pythonName`, and output-modifies codes. `categories` is the authored field; a legacy single `menuPath` string is still accepted as a loader fallback for old/out-of-tree descriptors. Mesh parameters can point to non-current layers for operations such as isotropic remeshing against a separate reference surface. `MeshFilterDescriptor::effectivePythonName()` returns explicit `pythonName` when present and otherwise derives a snake-case name from the display name.

Execution: `runFilter(filterKey, parameters)` with callback-based progress and cancel (`requestOperationCancel`, `isOperationCancelRequested`). The framework normalizes/validates parameters, exposes `validateFilterInvocation(...)` for preflight checks, prepares requested volatile VCG data, validates typed `CameraState`/`RenderState` JSON payloads when descriptors request them, runs pre/post cleanup hooks, compacts modified meshes, uses the descriptor's output codes to report selection changes (revisions move when the filter calls the `markMesh*Changed` functions, or when framework cleanup edits a mesh), refreshes the cached logical polygon count after `FV`/`FP` changes, and can return visualization hints for quality-based rendering.

Script history: modifying filter runs record a `ScriptAction` on the undo node, including filter key, invocation parameters, active layer indices, and both full and compact Python calls. The full call includes every recorded parameter; the compact call omits parameters that matched descriptor defaults at invocation time. The filter panel and action-history export share the same Python-call formatter.

Render-state filters: `filter_layer` includes `render_from_render_state_json`, which consumes `MeshLab.CameraState` and `MeshLab.RenderState` payloads, asks `Document::renderSnapshotFromStateJson(...)` for an offscreen render, then can save the result as PNG and/or add it as a raster layer with the resulting `CameraShot`.

Filters can consume document-level mesh, raster, camera, texture, and render-state data when their descriptors request those parameter/input domains. Mutations stay descriptor-driven: vertex color, wedge texture, material, geometry, selection, transform, and new-layer outputs are surfaced through the normal output-modifies codes and document revision paths rather than through filter-specific data-model branches.

Python integration: `_meshlab.MeshSet` wraps a `Document` and exposes mesh/raster/project helpers, visibility/current-layer methods, `list_filters`, `apply_filter`, and `render_snapshot`; any filter is also a method, `ms.<python_name>(**params)`, which `__getattr__` turns into `apply_filter(python_name, params)` (a bound method of the same name wins). `apply_filter` resolves a fully qualified key, descriptor id, or Python name, converts supported Python kwargs to `MeshFilterParameterValues` (`bool`, integer, float, string, and 3-number point/vector sequences), and runs the same `Document::runFilter(...)` path used by the GUI. In the embedded console, `PythonHost` exposes the public `pymeshlab2` facade, injects the live document as `ms`, and injects the live view helper as `mlgui`.

## Undo/Redo Model

History is a tree, not a flat stack:

- `m_undoNodes` — flat arena of `UndoNode` objects; node id is the vector index, so compacting the arena — `makeUndoRoot`, `purgeUndoBranch`, `linearizeUndoHistory`, and the pruning that enforces the undo limit — renumbers the nodes it keeps
- node `0` — root state before the first recorded action
- `m_undoCurrentNode` — node id representing the current live state
- each `UndoNode` — incoming action label, parent id, child ids, preferred redo child, the optional `actionRecord` (an `UndoActionRecord`) of the action that produced the state with the informational calls before and after it (`prefixActionRecords`, `trailingActionRecords`), and an `UndoState` snapshot
- `UndoNode::serial` — the node's identity: unique, never reused, taken when the node is made (`nextUndoNodeSerial()`), and kept through compaction, which moves nodes whole. `undoTreeInfo()` reports it beside the id; anything held per state across calls is keyed by it rather than by id

Committing an action appends a child to the current node, preserving alternate timelines instead of truncating siblings. `redo()` follows `preferredChild` when present, otherwise the first child. `jumpToUndoNode(nodeId, restoreCamera)` restores one state, the target's, not every state on the way. The preferred children along the walk point back the way it came, as single undos and redos would leave them, and the camera is restored only when requested. `undoTreeInfo()` exposes nodes, depths, current-node state, and current-path flags; the Action History panel lays them out itself, as described in [User Interface](user_interface.md#the-action-history-view). The panel keeps its images (the row thumbnail and the hover snapshot) and its expanded rows by node `serial`, so they follow their states through a renumbering; `MainWindow` maps the panel's node ids to serials at each refresh.

Undo-tree maintenance APIs keep the graph controllable after branching: `makeUndoRoot(nodeId)` promotes a chosen node to the new root and discards unreachable history, `purgeUndoBranch(nodeId)` deletes a descendant branch, and `linearizeUndoHistory()` keeps only the root-to-current path. Byte-aware pruning discards side branches first, then counts the current path from the tip back and roots once at the oldest node whose states fit the target. When an operation drops the current state, the document first moves to the node it keeps -- the new root, or the node whose branch is purged -- so the live document is always the state the tree calls current. The operations notify the UI through the normal undo/redo state signal.

Every node stores an `UndoState` containing `MeshSnapshot` and `RasterSnapshot` arrays plus current mesh/raster/layer ids, next id counters, and one `ViewState`. A `MeshSnapshot` copies all cheap metadata fields by value (`transform`, names/paths/assets/materials/visibility/mask/revisions) and holds geometry behind a `shared_ptr<const VCGMesh>`. The selection, the per-element colors and the scalars are **attribute layers** (`MeshAttributeLayer`) beside it: **selection** (packed bits for vertices, faces, polyline edges and the per-face edge flags), **colors** (one packed RGBA word per element) and **scalars** (one float per element, and the [named scalars](#named-scalars) that are not current), each with a revision of its own on the layer (`selectionRevision`, `colorRevision`, `scalarRevision`) and moved by its own marker. `captureUndoState()` interns everything, stored as `weak_ptr`: geometry in the geometry cache keyed by `(meshId, geometryRevision, materialRevision)`, together with the three attribute revisions the copy was taken at (`MeshSnapshot::geometryLayerRevisions`); a layer in the attribute cache, only where the state's revision of that kind differs from the copy's. A layer is relative to that copy: it stores an element class (vertices, faces or polyline edges) only where its values differ from the copy's, and a restore takes the classes it left out from the copy, so a vertex-only color step stores no face colors. The layer key therefore also carries the geometry revision: `(meshId, geometryRevision, kind, revision)`. States whose revisions are unchanged since the last capture share the allocations, so a change to the selection, the colors or the scalars costs the next state that one layer, not a copy of the mesh. A cache miss triggers a deep copy. On undo/redo, `restoreUndoState()` keeps a live layer whose geometry and material revisions match the state's and deep-copies the others out of the shared pointer, so the live document is always freely mutable. Then, for each attribute kind whose revision differs from what the layer now holds (the live layer's, or the copy's), it writes the state's values: its own layer, or, without one, the copy's. Rolling back a cancelled or failed step passes `keepUnchangedMeshes = false` and copies every layer, because such a step may have edited a mesh without moving its revisions. Revisions come from one document-level monotonic counter, so branch-local edits never reuse an older cache key after undo/redo navigation. A restore drops the cache entries no state holds any more; it keeps those of states ahead of it, so that a redo followed by a new step finds the copy instead of making another. `RasterSnapshot` stores raster metadata, `CameraShot`, lens, planes, current plane, visibility, and raster image/camera revision ids. `undoMemoryStats()` de-duplicates the geometry copies (`geometryBytes`) and the attribute layers (`attributeBytes`), counts only image backing stores retained by history rather than the live document, and reports resources unique to a pending operation. Current-path rows describe references and are not additive.

Everything rests on the markers: undo learns what changed from the revisions, never from the descriptor or the mesh contents. A change made without its marker is invisible to the next capture, which finds the previous state's copy and layers under unchanged revisions, so an undo, or the rollback of a refused filter, can put the old values back over it. The smoke sweep (`tests/test_filter_smoke.cpp`) holds every filter to this: after each successful run it undoes and compares a hash of every layer's elements, part by part (selection and deletion, positions, normals, colors, scalars, topology, texture coordinates), and names the part undo did not restore.

**Custom attributes** (vcglib's named per-element attributes, such as `KH`, `outlierScore` or `BentNormal`) are not attribute layers: they travel inside the geometry copy, which `materialRevision` keys, so a filter that leaves one on a layer calls `markMeshMaterialChanged` (and declares `VA` or `FA`). `deepCopyMesh` carries named per-vertex, per-face and per-edge attributes of type `float`, `Point3f` and `int`; unnamed attributes, per-mesh ones and any other type are left behind, so a filter removes the scratch attributes it or vcglib created (pointers, booleans, a geodesic visit's `geod`) before it returns. The smoke sweep (`tests/test_filter_smoke.cpp`) undoes and redoes every filter that changes the set of attribute names, and fails if either step does not bring that set back.

Each `UndoState` also stores a `ViewState` snapshot (`src/render/viewstate.h`) captured via `Document::setViewStateFunctions(...)`. Current wiring captures/restores the active `RenderWidget` camera/render-style state (`ViewTrackball::State`, `GlobalRenderSettings`, per-mesh `PerMeshRenderSettings`) with each node. Per-view visibility vectors, UV pan/zoom, and view mode are not part of `ViewState`; camera restore can be skipped when jumping to a node.

APIs: `beginUndoStep(label)`, `beginUndoStep(label, ScriptAction)`, `endUndoStep(commit, restoreOnCancel)`, `undo()`, `redo()`, `jumpToUndoNode(nodeId, restoreCamera)`, `updateUndoNodeCamera(nodeId)`, `makeUndoRoot(nodeId)`, `purgeUndoBranch(nodeId)`, `linearizeUndoHistory()`, `undoTreeInfo()`, `undoNodeAction(nodeId)` (the one action that produced the state), `undoNodeScriptActions(nodeId)` (also the informational calls recorded around it), `clearUndoHistory()`, `setUndoLimit(limit)`, `setUndoMemoryLimitBytes(bytes)`, `pruneUndoToMemoryBudget(bytes)`, `handleUndoMemoryPressure(critical)`. Integrated with mesh mutations (`add/remove/duplicate/reload/rename`, `setMeshTransform`, `markMeshGeometryChanged`, `markMeshMaterialChanged`, `markMeshSelectionChanged`, `markMeshColorChanged`, `markMeshScalarChanged`) and raster mutations (`add/remove/rename`, `setRasterShot`, `setRasterLens`, `setCurrentRasterPlaneIndex`, `markRasterImageChanged`).

## Revision and Transform Model

- `setMeshTransform(index, transform, contextMessage)` updates `MeshEntry::transform`, emits `meshDataChanged`, records undo.
- `markMeshGeometryChanged(...)` advances `geometryRevision` and rebuilds GPU geometry resources lazily. Main geometry replacement/edit paths allocate revisions from a monotonic document counter so undo branches cannot collide on the same `(meshId, geometryRevision)` cache key; raster image and camera revisions draw from the same counter, since a restore keeps a live raster whose revisions match.
- `markMeshMaterialChanged(...)` advances `materialRevision` and rebuilds GPU material resources lazily.
- `markMeshSelectionChanged(...)` advances `selectionRevision` and emits `meshSelectionChanged`. Selection flags still live inside `VCGMesh`, but the separate revision lets selection overlays rebuild without invalidating the much larger fill/wire/point buffers.
- `markMeshColorChanged(...)` and `markMeshScalarChanged(...)` advance `colorRevision` and `scalarRevision` and emit `meshDataChanged`. The GPU cache keys each fill, point and edge variant on the revision of what it colors with, so a color change rebuilds the color variants alone and a scalar change the scalar ones.
- `markRasterImageChanged(...)` advances `imageRevision`; per-view raster GPU image resources are rebuilt lazily.
- `setRasterShot(...)` advances `cameraRevision`; raster-projected rendering and raster camera glyphs pick up the new camera lazily.
- `setRasterLens(...)` advances both `cameraRevision` and `imageRevision`, and drops the planes decoded from photos so they decode again through the new lens.
- `setCurrentRasterPlaneIndex(...)` changes which plane is considered current for display/export without changing raster image data.
