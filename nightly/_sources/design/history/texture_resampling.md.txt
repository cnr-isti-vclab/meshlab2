# Texture Resampling

This document proposes separating **parametrization** -- giving a layer new texture coordinates --
from **resampling** -- bringing its images from the old coordinates to the new ones -- with one
resampler, shared by every filter that changes texture coordinates, that carries every map of
every material: base color, normal, occlusion, roughness, metallic, emissive. **Stages 1 to 3
are implemented** (2026-11-28 to 29; §8, §9). Completed; moved to history on 2026-12-11. How it
works now is in [Data Model](../data_model.md) ([Texture numbering](../data_model.md#texture-numbering),
[Parametrization and resampling](../data_model.md#parametrization-and-resampling)) and, for the normal-map convention, [Rendering](../rendering.md). What the rule of
§2 does not cover yet -- eleven parametrizers that leave stale textures, and three untested
paths -- is in [Texture Resampling Coverage](../proposals/texture_resampling_coverage.md).

Read with the dates in mind: the filters are named as they were then. *Triangle Mapping* is now
*Parametrize by Trivial Per-Triangle Layout*, *Color to Texture* is *Transfer Color from Vertex to
Texture*, *Project Rasters to Texture* is *Transfer Color from Visible Rasters to Texture*, and
*Consolidate Texture* its Texture Consolidation variant. The vcglib class planned as
`TextureResampler` (R1) shipped as `vcg::tri::TextureResampling`.

See also: [USD Support §6](usd_support.md#6-stage-3-the-material-model-data-only) (the material
model this keeps whole), [Data Model](../data_model.md), [Vocabulary](../vocabulary.md)
(`Parametrization` is UVs, `Texture` is pixels, `Transfer` moves data between layers).

## Status

| Stage | What | State |
|---|---|---|
| 1 | One meaning for a face's texture index; the resampler in vcglib with the tangent-frame conversion; the MeshLab adapter over material slots | done 2026-11-28 (§8); R2's move of the normal-map filter onto the shared frame goes with F9 |
| 2 | The filters moved onto it (§4, rows F1-F10) | done 2026-11-29 (§9) |
| 3 | Leftovers removed (§4, rows C1-C3) | done 2026-11-29 (§9) |

Decided 2026-11-28: a filter that changes texture coordinates resamples the layer's materials
itself, as one operation, behind a *Resample textures* option on by default; the same resampler
is offered between two layers through *Transfer Texture from Another Layer*; Texture
Defragmentation switches from its vendored renderer to the shared resampler.

## 1. The problem

Measured 2026-11-28 (file and line evidence in §4):

- **Materials are lost.** Every filter that makes textures resets the layer's materials to
  base-color-only slots (`TextureAssociationUtils::replaceTextureAssociations` and
  `appendTextureAssociations`): normal, occlusion, roughness, metallic and emissive maps and every
  factor are dropped silently, even by filters that keep the texture coordinates.
- **Textures go stale.** xatlas (without its placeholder texture), *Triangle Mapping* and patch
  parametrization (coordinates only) give the faces new coordinates and leave the old images on
  them: what shows is the old image read through the new coordinates.
- **A face's texture index means two things.** `Document::meshTextureAsset` reads it as a material
  slot, `meshTextureSourcePath` and `meshTextureDisplayName` as an image, and
  `meshTextureAssociationCount` counts the larger of images and slots: a layer with one material
  and a normal map counts as two textures, and defragmentation and transfer load the normal map as
  if it were a second base color.
- **Seven ad-hoc samplers** do pieces of the same work, with different filtering (nearest with
  wrap, bilinear with clamp), different edge handling (a one-texel band, texel centres only,
  extruded image borders), three copies of push-pull padding (one orphaned) and two of the
  "edge texel alpha" convention. Only defragmentation's renderer resamples one set of coordinates
  onto another over the same faces, and it carries one image per face.
- **Two single-texture filters break multi-texture layers.** *Project Rasters to Texture* and
  *Consolidate Texture* paint every face into one image, whatever texture it used, and leave faces
  pointing at slots that no longer exist.

## 2. The design

**Parametrization changes texture coordinates and texture indices, nothing else.** xatlas,
*Triangle Mapping*, *Pack Texture Images* (a new layout of the existing charts), defragmentation
(its coordinate half) and patch parametrization.

**One resampler.** Given the same faces with their old and their new wedge coordinates, it fills
each texel of each new image: vcglib's texture-space rasterization
(`SurfaceSampling::Texture`, `point_sampling.h:2198`) gives the face and barycentric coordinates of
the texel, the same barycentrics on the old coordinates give the exact old position -- no
closest-point search. Texels just outside a chart (the rasterizer's border band) get the chart's
edge values, and push-pull fills the rest, so mipmaps do not bleed. It runs over every map of every
material slot; the slots keep their names and factors.

**Texels that need no resampling are copied, not resampled** (decided 2026-11-28). For each face
the resampler computes the affine map from the new texel space to the old one, from the face's
three wedge coordinates and the two images' sizes. When that map is one of the eight rigid texel
symmetries -- a rotation by a multiple of 90 degrees, possibly mirrored -- followed by a translation
by a whole number of texels (each within a small tolerance), every new texel centre lands on an old
texel centre, and the texel is copied as it is: the image keeps every detail, bit for bit.
Otherwise the old image is sampled bilinearly, which loses some of its finest detail; that is the
price only of faces whose charts were actually deformed or rescaled. Texture Defragmentation
already moves charts by such symmetries wherever it can (`RotateChartForResampling`,
`IntegerShift`, `texturedefragfilterplugin.cpp:655-663`, `:740-743`) precisely so that they need
no resampling; *Pack Texture Images* only translates; so in practice most of their texels are
copied. A map whose size differs from its base color's by a whole factor (a 2048 normal map with a
1024 base color) stays exact, since its translation scales by that factor.

The same holds for a tangent-space normal map: under a quarter turn or a mirror its re-expressed
normal is a swap and negation of the two tangent components, done on the encoded bytes
(`c -> 255 - c`), so it is exact too; only a general map decodes, rotates and re-encodes.

**Tangent-space normal maps are re-expressed, not copied.** Their colors are directions in a frame
set by the texture coordinates (tangent along u, bitangent along v): a chart that the new
parametrization rotates or mirrors would otherwise point its normals the wrong way. The resampler
decodes each normal in the old face's frame and encodes it in the new one. Object-space normal
maps, and every other map, are resampled as values.

**Where it lives.** Resampling images from one set of wedge coordinates to another over the same
faces, and the per-face tangent frame from texture coordinates, are geometry with no Qt, document
or GPU in them: by the working agreements they go into vcglib
(`vcg/complex/algorithms/parametrization/texture_resampling.h`, next to the other parametrization
tools), templated on how a texel is read and written. MeshLab's side is a thin adapter: `QImage`
access, the material slots, the assets, undo. The change is documented and justified on vcglib's
own terms and landed in four parts (commit, push, gitlink, MeshLab side).

**Material bookkeeping.** Two helpers replace `replaceTextureAssociations`:
`replaceBaseColorTextures` (new image *i* becomes slot *i*'s base color, everything else kept) for
the filters that keep the coordinates, and `resetTextureAssociations`, which returns what it
dropped so that the filter says so in its log, for the cases where nothing can follow (*Remove
Textures*; a filter run with *Resample textures* off on a layer that has textures).

## 3. The filters, one by one

| Filter | Coordinates | Today | Proposed |
|---|---|---|---|
| xatlas | new, in place, faces kept | old textures stale; placeholder option resets materials | resample all maps (option on by default); the placeholder only for a layer with no texture, or with resampling off |
| *Triangle Mapping* | new, in place, faces kept | old textures stale | as xatlas |
| *Pack Texture Images* | new layout of the charts, new layer | base color images copied, other maps lost | the layout as now, every map resampled; a map larger or smaller than its base color follows by its own size |
| Defragmentation, *Merge Texture Islands*, *Pack UV Charts* | new, new layer | vendored CPU renderer, one image per face, other maps lost | shared resampler, every map; the cleaned copy (zero-area faces removed) keeps its old coordinates as the source |
| Patch parametrization (coordinates only / with texture) | new, in place | stale / base color painted from rasters, other maps lost | coordinates only: resample all maps; with texture: base color painted as now, the other maps resampled |
| *Color to Texture*, *Transfer Vertex Attributes to Texture* | kept | overwrite resets materials; append adds base-only slots | overwrite replaces base colors only; append gives each new slot the other maps of the slot its faces came from |
| *Project Rasters to Texture*, *Consolidate Texture* | kept | one image for all faces; faces of other slots dangle | refuse a layer whose faces use more than one texture, naming *Pack Texture Images*; replace the base color only |
| *Transfer Texture from Another Layer* | target's kept | base color only, closest point | every map of the source's materials; a *same faces* correspondence (by face, when the two layers have the same faces) besides closest point |
| *Convert Object-Space to Tangent-Space Normal Map* | kept | its own tangent frame code | the shared tangent frame |
| *Remove Textures*; the signal-processing colorizer | -- | correct | unchanged (the colorizer resets only a layer with no textures) |

## 4. Mapping table

| # | Current | Target | Evidence | Verdict |
|---|---|---|---|---|
| R0 | a face's texture index read as a slot by `meshTextureAsset`, as an image by `meshTextureSourcePath` and `meshTextureDisplayName`; `meshTextureAssociationCount` the larger of image and slot counts | one numbering, by a rule enforced on every import: slot *i*'s base color is image *i*, images past the slots are the materials' other maps. Callers that walk faces count slots (`meshMaterialSlotCount`); pickers, the UV view, the layer panel and saving count images (`meshImageCount`). Revised 2026-11-28 from "a slot everywhere", which would have hidden normal maps from the texture pickers | `src/core/document_textures.cpp:5-81`; defragmentation loads `0..count-1` (`texturedefragfilterplugin.cpp:362-409`), transfer likewise (`texturefilterplugin.cpp:1320-1334`); the OBJ importer on rapidobj lists every map of every material as a texture (`rapidobjimportplugin.cpp:380-409`) | **fix first** |
| R1 | no shared resampler | `vcg::tri::TextureResampler` in `vcg/complex/algorithms/parametrization/texture_resampling.h`, on `SurfaceSampling::Texture` | the rasterizer's contract: face, barycentrics, texel, edge distance (`point_sampling.h:1588-1724`, `:2198`) | **add** (vcglib) |
| R2 | tangent frame per texel inline in the normal-map conversion's sampler | per-face tangent frame from wedge coordinates in vcglib, beside R1; encode and decode in the adapter | `texturefilterplugin.cpp:224-249`, `:308-353` | **move** |
| R3 | -- | MeshLab adapter `resampleMaterials(entry, oldWedges, sizes)`: `QImage` texel access, all six maps per slot, slots and factors kept, push-pull | -- | **add** (`src/core`) |
| R4 | `replaceTextureAssociations` resets materials | `replaceBaseColorTextures` and `resetTextureAssociations` (returns what it dropped) | `textureassociationutils.cpp:359-395`; 13 call sites | **split** |
| F1 | xatlas: new coordinates, old textures stale | resample (option on by default); placeholder as in §3 | `xatlasfilterplugin.cpp:246-260`, `:281-285` | **change** |
| F2 | *Triangle Mapping*: same | same | `texturefilterplugin.cpp:723-935` | **change** |
| F3 | *Pack Texture Images*: pixel copy of base colors | layout kept, maps resampled | `texturefilterplugin.cpp:1624-1743`; `texture_packer.cpp:150-214` | **change** |
| F4 | defragmentation: `RenderTexture` (vendored CPU renderer), base only | shared resampler, all maps; merge's re-pack through F3 | `texturedefragfilterplugin.cpp:756`, `:785-810`, `:838`; `upstream/.../texture_rendering.cpp` | **switch** |
| F5 | patch parametrization: stale (coordinates only) / base painted, maps lost | resample (coordinates only); other maps resampled (with texture) | `imgpatchparamfilterplugin.cpp:917-919`, `:1236-1254` | **change** |
| F6 | *Color to Texture*, *Transfer Vertex Attributes to Texture*: materials reset | `replaceBaseColorTextures`; append copies the source slot's maps | `texturefilterplugin.cpp:1103-1160`, `:1337-1480` | **change** |
| F7 | *Project Rasters to Texture*, *Consolidate Texture*: one image, faces of other slots dangle | refuse more than one used texture; base color only | `colorprojectionfilterplugin.cpp:94-113`, `:416`; `textureconsolidationfilterplugin.cpp:250-252`, `:384` | **change** |
| F8 | *Transfer Texture from Another Layer*: base color, closest point | every map; *same faces* correspondence | `texturefilterplugin.cpp:1269-1480`, `rastering.h:188-474` | **extend** |
| F9 | tangent conversion's own frame | R2's | `texturefilterplugin.cpp:308-353` | **reuse** |
| F10 | *Remove Textures*, colorizer | unchanged, through `resetTextureAssociations` | `texturefilterplugin.cpp:1064`; `texturesignalprocessingfilterplugin.cpp:355-359` | **rename call** |
| C1 | `plugins/filter_texture/pushpull.h`, included by nothing | removed | the copy in `src/core/pushpull.h` is the one used | **remove** |
| C2 | defragmentation's vendored renderer and push-pull | `RenderTexture` no longer called; `texture_rendering.cpp` stays compiled for `FacesByTextureIndex`, which `TrimTexture` uses (found 2026-11-28), and the files keep their provenance, as `UPSTREAM.md` records | after F4 | **stop calling** |
| C3 | "edge texel alpha, then opaque or push-pull" written four times | one helper beside the push-pull | `texturefilterplugin.cpp:1132-1142`, `:1449-1459`; `rastering.h:162-179`; `colorprojectionfilterplugin.cpp:345-349` | **merge** |

Five additions or moves of shared code (R0-R4), ten filter rows (F1-F10), three cleanups
(C1-C3): eighteen rows.

## 5. Tests

- vcglib: a sample, not a test suite (vcglib's own rule): resampling onto the same coordinates
  reproduces the image.
- Resampler: identical coordinates, a chart translated by whole texels, rotated by 90 degrees or
  mirrored give texels **bit-identical** to the source's (the exact path); a chart scaled by 1.5
  goes through bilinear sampling; a tangent-space normal map whose decoded normals, in object
  space, are the same before and after, exactly under a quarter turn.
- Per filter: xatlas, *Triangle Mapping* and *Pack Texture Images* on a layer with a base color
  and a normal map keep both, the normal map's content following the base color's; *Color to
  Texture* keeps the normal map; *Project Rasters to Texture* refuses a two-texture layer;
  defragmentation's output against the source, by sampling both through their coordinates at
  the same surface points (no test checks resampled content today).
- R0: a layer with one material and a normal map counts one texture.

## 6. Cost

About 600-900 lines: the vcglib header (resampler and tangent frame, 200-300), the adapter and
the two bookkeeping helpers (150-200), the filters (each a few lines to a few tens; defragmentation
and *Pack Texture Images* the most), and the tests (200). Stage 3 removes code.

## 7. Open questions

1. ~~**Filtering.**~~ Settled 2026-11-28: texels whose face maps by a rigid texel symmetry and a
   whole-texel translation are copied exactly; the others are sampled bilinearly (§2).
2. **Defragmentation's output changes** at chart edges only: inside its charts the exact path
   copies what its renderer copied (or, where it sampled bilinearly at aligned centres, what that
   gave), but the shared resampler also fills the rasterizer's one-texel border band, which the
   vendored renderer leaves to push-pull. Acceptable as the price of one resampler? Accepted in
   practice: the defragmentation filter resamples through the shared resampler since 2026-11-29.
3. ~~**Sizes.**~~ Settled 2026-11-28: each map keeps its resolution relative to its base color.
4. ~~**The normal-map conversion's convention.**~~ Settled 2026-11-29: normal maps follow the
   formats MeshLab's material model mirrors -- glTF and USD's UsdPreviewSurface, green along
   increasing v (OpenGL), as the renderer reads them. The conversion, which wrote the opposite,
   now writes that; *Invert Y* gives DirectX-style maps.

## 8. Stage 1 as implemented (2026-11-28)

- **R0.** `Document::meshImageCount` (the former `meshTextureAssociationCount`) and
  `meshMaterialSlotCount`; the callers that turn a count into a face index -- appending textures
  (*Color to Texture*, *Transfer Vertex Attributes to Texture*, the signal-processing colorizer),
  defragmentation's and transfer's per-face texture loads -- count slots.
  `TextureAssociationUtils::enforceTextureNumbering`, run by `Document::prepareImportedMesh` on
  every load, reload and scene import, puts a misnumbered layer in order;
  `appendTextureAssociations` inserts new base colors after the slots' base colors, moving the
  other maps (and the references to them) up. The OBJ importer on rapidobj, which listed every
  map of every material and gave every face slot 0, makes one slot per material with a diffuse
  map and gives each face its own material's slot (-1 for a material without one).
- **R1.** `vcg::tri::TextureResampling` (`vcglib/vcg/complex/algorithms/parametrization/
  texture_resampling.h`): `Resample(mesh, old, newSize, oldSize, fill)` rasterizes each face's
  new texel triangle with `SurfaceSampling::SingleFaceRaster` and hands each texel its old
  position, flagging texel-grid symmetries with a whole-texel translation as exact;
  `TangentFrame(face, uv, n, t, b)`. Sample `apps/sample/trimesh_texture_resampling`: a quarter
  turn copies all 72 texels exactly.
- **R3.** `TextureResampling::captureParametrization` and `resampleMaterials`
  (`src/core/textureresampling.{h,cpp}`): one new slot per texture index the faces use, named and
  factored after the old material most of its faces came from; maps that read one image in every
  old material (glTF's metallic-roughness) share one new image, channels kept; exact texels
  copied, tangent-space normals turned on the bytes (`c -> 255 - c`) or, sampled, decoded in the
  old face frame and encoded in the new; a map an old material lacked is neutral there;
  push-pull fills the rest. The faces' flags and adjacency, used for the texture-space border
  band, are put back.
- **R4.** `replaceBaseColorTextures` and `resetTextureAssociations`, which returns what it
  dropped. Every former caller of `replaceTextureAssociations` calls the reset as before; stage 2
  moves each filter to the right one and logs what is dropped.

Measured: `textureNumberingPutsBaseColorsFirst`, `resamplingCopiesWhatMovedByTexelSymmetries`
(base color texel for texel and the normal map's turned components exact under a quarter turn;
a 1.5 scale sampled; factors and the shared metallic-roughness image kept).

## 9. Stages 2 and 3 as implemented (2026-11-29)

- **F1, F2, F5.** xatlas, *Triangle Mapping* and both patch parametrizations take *Resample
  textures* (on by default): `TextureResampling::beginParametrizationChange` keeps where every
  face was, `finishParametrizationChange` resamples (into an atlas of xatlas's resolution, of
  *Texture Dimension*, or of the painted texture's size) or, told not to, removes the textures
  and names what went in the log. xatlas's dummy texture is used only when there is nothing to
  resample; the patch parametrization's painted texture replaces the resampled base color, the
  other maps kept.
- **F3, F4.** `TexturePacker` is the layout alone (`layout(sizes, ...)`, from the images' sizes);
  its pixel copy is gone. *Pack Texture Images* lays the images out and resamples every map of
  every material into the containers -- exactly, since each image only moves by whole texels.
  Defragmentation keeps the cleaned copy's coordinates before copying the optimized ones back,
  re-lays the atlases out (layout only) when Merge Texture Islands asks for fewer, and resamples
  once, from the source's coordinates to the final ones; its images keep their names.
- **Padding.** The resampler grows each chart's edge texels outward four texels deep before
  push-pull, as a baked texture's padding does: push-pull alone averaged neighbouring charts into
  each other's gutters, which mipmaps would then bleed (found by *Pack Texture Images*' test,
  which now asserts that every atlas texel is one image's or the other's).
- **F6.** *Color to Texture* and *Transfer Vertex Attributes to Texture*: overwriting replaces
  the base colors only; appending gives each new slot the material its faces had, the baked image
  its base color.
- **F7.** *Project Rasters to Texture* and *Consolidate Texture* refuse a layer whose faces use
  more than one texture (`moreThanOneTextureError`, naming *Pack Texture Images*) and replace
  the base color only.
- **F8.** *Transfer Texture from Another Layer* gains the *Same faces* correspondence: the
  source's materials, every map, resampled face by face onto the current layer
  (`resampleMaterials` reads them from another layer). Closest point and along the normal still
  carry the base color only.
- **F9.** The normal-map conversion takes its tangent frame from `TangentFrame` (whose
  degeneracy test is now relative to the coordinates' size, so that a dense mesh's small
  triangles are not degenerate). It wrote green along decreasing v, the opposite of the renderer,
  glTF and USD; it now writes green along increasing v, as they do (open question 4), with
  *Invert Y* for the DirectX convention; `tangentNormalConversionKeepsItsConvention` pins both.
- **C1.** `plugins/filter_texture/pushpull.h`, included by nothing, removed.
- **C2.** Defragmentation no longer calls `RenderTexture`; `texture_rendering.cpp` stays in the
  build for `FacesByTextureIndex`, which `TrimTexture` calls.
- **C3.** `finishBakedTexture` (opaque edge texels, then push-pull) replaces the two copies in
  the texture filters; the projection filter's copy ran on an image nothing had written yet, and
  is gone.

Measured: `parametrizationFiltersCarryTheirTextures` (Triangle Mapping and xatlas: base color
at every face's centroid, normal map and factor kept; resampling off removes and logs),
`packTextureImagesCreatesGutteredAtlas` (a normal map at twice its base color's resolution packed
too; no blended texel), `bakingKeepsTheMaterialsOtherMaps`, `projectingRastersRefusesSeveralTextures`,
`transferBySameFacesCarriesEveryMap`, `tangentNormalConversionKeepsItsConvention`. Not measured:
patch parametrization's resampling (it needs registered rasters), defragmentation's resampled
content against its source.
