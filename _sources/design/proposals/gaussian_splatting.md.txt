# Gaussian Splatting

This document evaluates adding 3D Gaussian splat loading, rendering and editing
to MeshLab. **Nothing splat-specific is implemented**; only the core prerequisite has landed. It records what the
technique demands, which of MeshLab's mechanisms already carry weight for it,
which do not, and the design decisions already taken.

See also: [Rendering](../rendering.md) (the QRhi pipeline this would extend),
[Data Model](../data_model.md) (layers, revisions, undo), [Architecture](../architecture.md),
[Adding a Filter](../adding_a_filter.md).

## Status

As of 2026-09-10: nothing implemented, nothing scheduled. Three decisions have
been taken in advance and the rest of this document is written around them —
see [Decisions taken](#decisions-taken).

2026-09-21 and 09-27: the prerequisite, stage 0, landed for `float`, `Point3f` and
`int` attributes — see [the prerequisite](#prerequisite-named-attributes-in-the-undo-pipeline).

2026-11-04: Open3D 0.20 shipped a splat renderer and splat-aware transforms under the
MIT licence. They are not usable through MeshLab's Open3D plugin, but they are worth
lifting, and they change the renderer plan and decision 1 — see
[Open3D 0.20](#open3d-020-2026-09).

2026-12-09: the plan is revised for what landed since — [named scalars](../history/scalar_fields.md)
(2026-12-03) and [load options](load_options.md) (2026-11-28) — in decisions 4 to 6. The
splat fields become **one typed per-vertex attribute**, not 56 named scalars, so they
never reach the scalar list, the expression variables or Python's `scalar_names()`
(decision 4). Measured on the `build-claude` tree with a synthetic 1,000-splat degree-3
PLY (62 float properties), what the code does today without any splat work: the file
loads as a point cloud whose 56 splat fields all become stored scalars, it saves back
bit-identical (an empty `face` element is added), and selecting by
`opacity < 0 && scale_0 > scale_1` and deleting keeps every field on the 776 points left.
That is the representation rejected below: it works, and it floods every list of
scalars with `f_rest_0` … `f_rest_44`.

## What a splat is, and why it is awkward

A 3D Gaussian splat scene is a point cloud where every point carries an
ellipsoidal footprint and a view-dependent colour:

| Per splat | Floats | Notes |
|---|---|---|
| Centre | 3 | An ordinary vertex position. |
| Opacity | 1 | Stored logit-encoded in the standard PLY. |
| Scale | 3 | Log-encoded; the ellipsoid's semi-axes. |
| Rotation | 4 | Quaternion. With scale it forms the 3×3 covariance. |
| Spherical harmonics | 3 to 48 | Degree 0 is a flat colour (3). Degree 3 is 16 coefficients × 3 channels (48), and is what makes a scene look right. |

At degree 3 that is roughly **240 bytes per splat**, so a one-million-splat
scene is ~240 MB of attributes on top of the geometry, and real captures run to
several million.

Two properties make this different from anything MeshLab renders today:

- **Rendering is order-dependent.** Splats are transparent and blended, so they
  must be drawn back-to-front in view order. The ordering changes whenever the
  camera moves, over millions of primitives, every frame.
- **The attributes are geometric.** Scale and rotation define an ellipsoid in
  world space and the SH coefficients are expressed in a world-space basis, so
  any transform of the cloud has to transform them too. They are not decoration
  that can ride along unchanged.

## The substrate that already exists

| Asset | Where | Why it matters |
|---|---|---|
| QRhi renderer over `QRhiWidget` | `src/render/` (~20k lines) | Cross-backend already: Metal on macOS, D3D/Vulkan/GL elsewhere. Shaders are GLSL cross-compiled to `.qsb`. |
| Frame-plan / pass architecture | `renderwidget_frame_plan.cpp`, `renderwidget_scene_passes.cpp` | New pass kinds slot into `collectRenderFramePassRequests()` and `buildRenderFramePlan()` rather than into one monolith. |
| Point topology and per-point pipelines | `QRhiGraphicsPipeline::Points`, `overlay_points.*` | Point clouds already render; splats are a different pipeline, not a different data path. |
| Render-mode plumbing | `renderwidget_modes.cpp`, `renderingsettings.h`, `rendersettingsjson.cpp` | An exclusive splat mode is an addition to an existing enum plus settings (remember the field-count constant). |
| vcglib in tree | `vcglib/` submodule | Attribute machinery, kd-trees, point-cloud algorithms, PLY reader with custom-property support. |
| Filter descriptor system | `plugins/*/filters.json` | The splat filters need no new UI work, only descriptors. |
| Undo geometry interning | `document_undo_state.cpp`, `deepCopyMesh()` | Snapshots share immutable `VCGMesh` copies keyed on revision — but see the gap below. |
| A student's loader | [adettori/vcglib `gaussian`](https://github.com/adettori/vcglib/tree/gaussian) | Most of the import/export work is already written. |

## The vcglib `gaussian` branch

40 commits from Sept–Oct 2024. Comparing against upstream, **all the splat code
is in `apps/sample/trimesh_gaussian/` — sample code, not library headers**:

| File | Lines | What |
|---|---|---|
| `gaussian_splat.h` | 280 | The splat type: colour + opacity, quaternion, scale, three `SphericalHarmonics`. |
| `import_ply_GS.h` / `export_ply_GS.h` | 155 / 159 | The standard 3DGS PLY, via `PlyInfo::AddPerVertexFloatAttribute`. |
| `import_splat.h` / `export_splat.h` | 80 / 72 | The `.splat` format. |
| `import_ksplat.h` | 335 | `.ksplat`, including level-2 compression. |
| `trimesh_gaussian_convert` | 320 | A mesh→splat converter using PCA. Useful in its own right, and the cheapest way to see splat data before a renderer exists. |

Two frictions:

- **`DegreeSH` is a compile-time template parameter.** The splat type differs
  per degree, so code over it is instantiated for each of 0–3 and dispatched at
  runtime. Decision 4 accepts this: four types, one dispatcher, and the degree chosen
  at load (decision 6) picks which one a layer holds.
- **The branch's `vcg/` diffs are 2024-era divergence**, not splat work. The
  submodule is pinned much later. Lift the six headers; do not merge the branch.

## Prior art

| Viewer | Stack | Licence | Reusable? |
|---|---|---|---|
| [3DGS.cpp](https://github.com/shg8/3DGS.cpp) | C++ / Vulkan compute, macOS via MoltenVK | LGPL | Reference for the GPU sort. Standalone app with its own swapchain — not embeddable. |
| [vkgs](https://github.com/jaesung-cs/vkgs) | C++ / Vulkan | — | Same shape. |
| [antimatter15/splat](https://github.com/antimatter15/splat) | WebGL | MIT | The canonical minimal implementation. The covariance-projection maths and the sort strategy port directly. |
| [Open3D 0.20](https://github.com/isl-org/Open3D/tree/v0.20.0/cpp/open3d/visualization/rendering/gaussian_splat) | C++ / GLSL compute, on Vulkan and Metal | MIT | **Yes, shaders and maths** — see [Open3D 0.20](#open3d-020-2026-09). |

Nothing here drops into a QRhi renderer. The work is reimplementing roughly 600
lines of well-documented technique, not inventing anything. MeshLab is GPL-3.0,
so LGPL reference code is licence-compatible if any of it were ever lifted
verbatim, but it would not be.

## Open3D 0.20 (2026-09)

Open3D v0.20.0 (2026-09-16, the release `plugins/filter_open3d` vendors) added splat
reading (Gaussian PLY, `.splat`, SPZ) into tensor point clouds, splat-aware transforms,
and a compute renderer composited with its meshes. Everything below was read from the
v0.20.0 tree on 2026-11-04, and the shader results were measured with this project's
`qsb` (Qt 6.11.2).

**Not through the Open3D plugin.** The plugin vendors 116 files, the closure of the legacy
`geometry` and `pipelines/registration` code; all of the splat work is in the excluded
tensor API (`cpp/open3d/t/`) and `cpp/open3d/visualization/`. The renderer is bound to
Filament: Open3D creates the Vulkan device and shares it with Filament (Metal on macOS),
which does not fit a `QRhiWidget`. Widening the vendored subset to take the tensor core
(173 files) for this is not worth it. What follows is source to lift, with the MIT notice
kept.

| Open3D piece | Here | Reuse |
|---|---|---|
| Six GLSL compute shaders, about 1,400 lines, and `GaussianSplatDesign.md` (37 KB) in `cpp/open3d/visualization/rendering/gaussian_splat/` | Stage 2, the renderer | High, with the adaptation below |
| Ivanic–Ruedenberg rotation of real spherical harmonics, `BuildIrR1`/`BuildIrRl` at the top of `t/geometry/PointCloud.cpp` | The splat-aware rotation | About 85 lines of plain Eigen. General maths, so it goes into vcglib beside `vcg/math/spherical_harmonics.h` |
| `Rotate`/`Scale`/`Translate` semantics for splat clouds | Same | Rotate composes the quaternion (`q' = q_R q`) and rotates `f_rest`; a uniform scale multiplies the linear scales, and a negative one negates the odd SH bands; a general 4×4 `Transform` warns and leaves the splat attributes alone. That settles the shear and non-uniform scale question: refuse |
| Per-splat GPU layout | Buffer sizing | 36–84 B per splat, against the ~240 B assumed above: positions fp32, scales and colour+opacity fp16, quaternion snorm8, SH fp16, sigmoid applied once on the CPU |
| Depth-aware composite | Decision 1 | The composite reads the scene depth and skips splats behind meshes, so the exclusive mode is not needed even at first |
| SPZ reader (`t/io/file_format/FileSPZ.cpp`, over Niantic's library) | A format the vcglib branch lacks | The library is in vcpkg: port `spz` 2.1.0 in the pinned baseline, MIT, zlib its only dependency. Open3D builds 3.0.0; whether 2.1 reads the newest files is not checked |

**The renderer differs from the [Rendering](#rendering) plan** in one structural way, for
the better: it is tile-based and draws nothing. `gaussian_project.comp` projects and culls,
writing one 32-bit key per (splat, 16×16 tile) — tile index high, normalised linear depth
low, the split sized to the tile count; a four-pass radix sort (a histogram and a scatter
shader per 8-bit digit) orders them;
`gaussian_composite.comp` gives each tile a workgroup that blends front to back into an
RGBA16F storage image, stopping at T < 1/255. No instanced quads, and occlusion against
meshes is a depth-texture read in the same pass.

**Measured against QRhi**, compiling each shader unmodified with `qsb` at the targets
MeshLab already uses (GLSL 430, HLSL 5.0, MSL 1.2):

| Shader | Lines | Compiles | Why not |
|---|---|---|---|
| `gaussian_radix_sort_histograms.comp` | 66 | yes | |
| `gaussian_compute_dispatch_args.comp` | 142 | yes | but see indirect dispatch |
| `gaussian_depth_merge.comp` | 72 | yes | |
| `gaussian_project.comp` | 527 | no | subgroup operations (4 call sites) |
| `gaussian_composite.comp` | 429 | no | subgroup operations (2) |
| `gaussian_radix_sort_scatter.comp` | 163 | no | subgroup operations (3) |

- **Subgroups.** `qsb` emits SPIR-V 1.0 and subgroup operations need 1.3 ("subgroup op
  requires SPIR-V 1.3"); raising the HLSL and MSL targets does not change that. The calls
  batch atomic counters and compute prefix sums, and each has a shared-memory workgroup
  equivalent: slower, and portable to every QRhi backend including D3D11.
- **Indirect dispatch.** `QRhiCommandBuffer` has only `dispatch(x, y, z)`, so the counts
  that `gaussian_compute_dispatch_args.comp` writes on the GPU have to come back another
  way: a one-frame-late readback, or an upper-bound dispatch whose surplus workgroups exit.
- No push constants are used, which QRhi lacks anyway.

**Its own limits:** the shader evaluates SH to degree 2 only, rotating degree 3 without
rendering it; MSAA is off for splat views, the Gaussian low-pass and density compensation
serving instead; the release notes list hangs on some GPUs (Intel Arc A770m); and its own
to-do list says the subgroup radix scatter is untested at scale on Intel. Splats too large
on screen (more than 256 tiles by default) are culled, with a flag the CPU reads back.

**Unchanged:** the [prerequisite](#prerequisite-named-attributes-in-the-undo-pipeline)
still blocks everything, and decision 3 stands; Open3D's attributes (`f_dc`, `f_rest`,
`opacity`, `scale`, `rot`) map onto vcg per-vertex attributes one to one. The vcglib
`gaussian` branch is still the cheaper route for PLY and `.splat`.

## Decisions taken

1. **A separate render mode, initially exclusive.** When a splat layer is shown,
   ordinary mesh layers are not. This sidesteps the hardest visual problem —
   blending unsorted transparent splats against opaque geometry — and can be
   relaxed later. *To revisit:* Open3D's composite reads the scene depth and skips
   occluded splats, which solves that problem in the same pass, so the exclusivity
   may not be needed at all.
2. **Sorting on the GPU via `QRhiComputePipeline` from the start.** No CPU-sort
   stepping stone: a CPU sort that is adequate at 500k splats collapses at 5M,
   and the GPU path reshapes the buffer layout, so building the CPU one first
   means building the resource layer twice.
3. **Splat parameters live in vcg named per-vertex attributes**, and the undo
   pipeline is taught to carry them. Not `LayerData`. Made precise by decision 4: one
   attribute of a splat type, not one `float` per field.
4. **A splat layer is a point cloud carrying one `GaussianSplat<D>` per-vertex
   attribute** (2026-12-09), not a layer kind and not a set of named scalars.
   - **The type** lives in vcglib, `vcg/space/gaussian_splat.h`, lifted from the
     student's `gaussian_splat.h`: the canonical fields as the reference PLY stores them
     (SH DC colour, logit opacity, log scale, quaternion) and the `3·((D+1)² − 1)` higher
     SH coefficients, `D` from 0 to 3 — 56 to 236 bytes per splat. General geometry, so
     it goes upstream, and the SH rotation of the splat-aware Rotate goes beside it.
   - **The attribute** has one reserved name. A layer is a splat cloud when it holds it;
     its type gives the degree. One Core function (`splatDegree(mesh)`, −1 for none)
     answers this for the renderer, the splat filters and the layer panel.
   - **Hidden by construction.** A scalar is a `float` attribute (`MeshScalars::storedNames`),
     so the splat attribute is not one. The layer panel, the expression filters (which
     bind every float attribute, `expressionfilterplugin.cpp`), *Set Current Scalar*,
     rename and remove, and Python's `scalar_names()` never see the fields, with no
     filtering in any of them. Hiding by a list of names was rejected because each of
     those places would need it, and every new one too.
   - **Shown as one thing.** The layer panel gets one row, beside the custom-attribute
     rows: "Gaussian splats · degree 3". Memory accounting counts it under its own line.
   - **What still comes free:** vcg's `Reorder` keeps a splat with its point through
     deletion, compaction and subsampling, so every point-cloud filter that removes points
     works unchanged; `deepCopyMesh()` carries it through undo, Duplicate Layer and
     `addMesh` once its four types are on its list (the prerequisite).
   - **What it costs:** the fields are not readable by expressions. Selection by splat
     properties goes through a filter that computes a readable quantity into a named
     scalar (see [Filters wanted](#filters-wanted)) — clearer than the file's encodings
     anyway. And PLY needs a splat-aware reader and writer, since vcglib's PLY exporter
     writes only `float` attributes looked up by name (`io_ply.h`, `VertAttrNameVec`):
     the student's `import_ply_GS.h` / `export_ply_GS.h`, which already work on the
     struct, lifted into `wrap/io_trimesh/`.

   A filter that moves points without knowing about splats (*Apply Transform*,
   smoothing) still leaves the ellipsoids and the SH basis behind: a correctness hazard,
   not a crash. The answer is in the transform path: freezing a layer matrix on a splat
   cloud rotates the quaternions and SH bands, or refuses a matrix that is not a
   similarity (Open3D's rule).
5. **Every common splat format is read, into the same type** (2026-12-09). vcglib holds
   the header-only readers and writers lifted from the student's branch — PLY, `.splat`,
   `.ksplat` — each filling `GaussianSplat<D>` with the canonical encodings (logit
   opacity, log scale, SH DC rather than an 8-bit colour). `io_vcg` exposes them: it
   already owns `.ply`, so a splat PLY is told apart by its header (`f_dc_0`, `opacity`,
   `scale_0`, `rot_0`) and read by the splat reader instead of the generic one; two
   importers claiming `.ply` would make the choice depend on plugin order. SPZ, which
   needs Niantic's library (vcpkg `spz`, MIT), goes in a small `io_splat` plugin, as do
   PlayCanvas's compressed PLY and SOG later. A format that stores less (`.splat` has no
   SH, 8-bit colour and rotation) gives a degree-0 cloud. Writing: PLY always; the others
   only when a reader needs it, since most are lossy.
6. **The SH degree is a load option** (2026-12-09). `loadParameters(filename)` reads the
   header, so the option appears only for a splat file, offering 0 up to the file's own
   degree and defaulting to it. The chosen degree is the `D` the reader instantiates: the
   higher bands are never stored, about 180 of 236 bytes per splat saved at degree 0.
   The `f_rest_*` fields are channel-major (all red coefficients, then green, then blue,
   each run `(d+1)² − 1` long), so reading at a lower degree takes the head of each run,
   and writing it back gives the layout a standard viewer expects. *Reload with Options...*
   restores the bands from the file, and the choice is recorded with the layer like every
   load option. A point budget (as `io_las`'s `maxPoints`) is the second option worth
   having for multi-million-splat captures.

### Why not LayerData

`LayerData` was designed for layer-scoped, plugin-owned blobs — an abstract
domain, a solver state — that are *about* a layer without being part of its
geometry. Splat parameters are the opposite: they are strictly per-vertex and
must follow vertices through deletion, compaction and reordering. Outlier
removal and selection-based deletion do exactly that, and vcg's attribute
machinery already handles it (`PointerToAttribute::Reorder`), while `LayerData`
by design does not — it is dropped wholesale when geometry changes.

## Prerequisite: named attributes in the undo pipeline

**Done for three types** (2026-09-21, `int` added 2026-09-27). `deepCopyMesh()` in
[`src/core/document_internal.cpp`](../../../src/core/document_internal.cpp) carries
named per-vertex, per-face and per-edge attributes of type `float`, `Point3f` and
`int` through undo, Duplicate Layer and `addMesh`, and memory accounting counts them
(`customAttributeBytes`); [Data Model](../data_model.md) states the rule.

vcglib's attributes are type-erased, so the copy names the types it carries rather than
using a registry: a type outside the list is silently left behind. Decision 4 settles the
remaining choice: **the four `GaussianSplat<D>` types go on that list**, per-vertex only,
with their byte count in memory accounting. They are trivially copyable, so the existing
templated copy serves; one helper dispatches the four degrees so neither list grows by
hand per degree.

## Rendering

The standard structure is three passes per frame, two of them compute:

1. **Preprocess and cull** (compute). Transform each splat to view space, project
   the 3×3 covariance to a 2D screen-space conic, discard splats outside the
   frustum or below a size or opacity threshold, and append the survivors to a
   compacted list with their depth key.
2. **Sort** (compute). A 4-pass least-significant-digit radix sort over 8-bit
   digits of a 32-bit quantized-depth key, payload being the splat index.
   Histogram, prefix scan, scatter per pass. The output is an index buffer.
3. **Draw**. One instanced screen-aligned quad per surviving splat, in sorted
   order; evaluate the Gaussian in the fragment shader; premultiplied alpha
   blending, depth test on, **depth write off**.

Points to settle while building it:

- **Compute availability.** No `QRhiComputePipeline` exists anywhere in the
  codebase today, so this is new ground here. Guard on
  `rhi->isFeatureSupported(QRhi::Compute)`: Metal, Vulkan, D3D11/12 and
  OpenGL 4.3 / ES 3.1 support it; older GL does not. Decide what a machine
  without compute is told — most likely that splat layers cannot be displayed.
- **Re-sort policy.** Even a GPU sort is worth skipping. Re-sort when the view
  direction has rotated past a threshold, not every frame.
- **Layer transforms.** A layer transform carrying a rotation must rotate the
  covariances *and* the SH basis. Either bake transforms into the splat data
  when they are applied, or carry the rotation into the shader. This is a
  rendering decision, not only a filter one, and it should be taken early
  because it interacts with the compute preprocess pass.
- **SH degree.** Degree 0 gives a picture and a small vertex buffer; degree 3 is
  what makes it look right and costs 48 floats per splat. Ship 0 first, but size
  the buffers for 3.

## Filters wanted

| Filter | Difficulty | The hard part |
|---|---|---|
| **Rotate (splat-aware)** | High | Composing the per-splat quaternion is trivial. Rotating the **spherical harmonics** is not: SH coefficients live in a world-space basis and rotating them means applying a Wigner-D rotation per band — block-diagonal, 1+3+5+7 for degree 3. vcglib already has `vcg/math/spherical_harmonics.h`, which the student's branch extended. A non-uniform scale or shear breaks the model outright and would need the covariance re-decomposed (polar or eigen) back into scale and rotation, or the operation refused. Open3D 0.20 has the SH rotation (Ivanic–Ruedenberg) and refuses the general case; both lift, see [Open3D 0.20](#open3d-020-2026-09). |
| **Outlier removal** | Low | Ordinary point-cloud work on the splat centres — vcglib has the kd-tree and the cleaning machinery. The only real requirement is that vertex deletion carries the attributes, which vcg's `Reorder` already does once the undo prerequisite is in. Worth also offering opacity- and size-based culling, which are cheaper and often more effective on splat data than geometric outlier tests. |
| **Compute splat scalar** (selection by splat characteristics) | Low | The fields are hidden (decision 4), so one filter writes a chosen quantity into a named scalar, made current: opacity (sigmoid, 0–1), footprint size in world units (from the exp scales), anisotropy (largest over smallest scale), and later isolation (k-NN distance on the centres). Selection, the histogram, the color map and expressions then work on it with no new UI, and the quantity is visible before it is used as a threshold. Decoded values, not the file's logit and log encodings, so thresholds mean something. |

## Staging

0. **Named attributes in the undo pipeline.** Done for `float`, `Point3f` and `int`
   (see the prerequisite); the splat struct, if stage 1 keeps one, is still to add.
1. **Loading and inspection.** PLY and `.splat` readers over the student's
   headers; splats as per-vertex attributes; no renderer. Verified by round-trip
   and by the mesh↔splat converter, which makes the data visible as ellipsoids
   with zero renderer work.
2. **Compute-sorted renderer.** Exclusive splat mode, SH degree 0, the three-pass
   structure above.
3. **Production.** SH degree 3, the three filters, `.ksplat` and compressed
   formats, culling and LOD, and possibly relaxing the exclusive mode.

Rough effort: **3–5 days** for stage 1,
**1–2 weeks** for stage 2, **2–4 weeks** for stage 3.

Revised 2026-11-04, with Open3D 0.20 as a source:

- **Stage 1** also reads SPZ, through the vcpkg `spz` port.
- **Stage 2** becomes a port of Open3D's tile-based pipeline rather than the instanced-quad
  design above: three shaders as they are, three with their subgroup operations rewritten
  over shared memory, indirect dispatch replaced, and the QRhi resource and pass plumbing,
  which is the real work. Composited against the scene depth, not exclusive. About a week,
  with most of the design and debugging risk gone.
- **Stage 3** takes the Ivanic–Ruedenberg rotation into vcglib for the splat-aware Rotate,
  and adds the degree-3 SH evaluation that Open3D's shader leaves out.

Revised 2026-12-09, after decisions 4 to 6:

- **Stage 0** finishes with the four `GaussianSplat<D>` types added to `deepCopyMesh()`'s
  list and to memory accounting.
- **Stage 1**, about a week: in vcglib, the type and the PLY, `.splat` and `.ksplat`
  readers and writers lifted from the student's branch, rewritten to the library's idioms
  (see `vcglib/AGENTS.md`); in MeshLab, `splatDegree()`, the splat PLY path and the
  SH-degree option in `io_vcg`, the layer-panel row, the *Compute Splat Scalar* filter,
  and `io_splat` with SPZ. The splat-aware freeze of a layer matrix can follow.
- **Stage 2** reads the attribute and packs Open3D's compact GPU layout from it,
  repacking when the layer's geometry revision changes.

## Open questions

Settled 2026-12-09: the layer kind and the hiding of the fields (decision 4), the SH
degree (a load option, decision 6). Still open:

- Transform baking versus shader-side transform (see above). Decision 4 leans towards
  the shader carrying the layer matrix while it is a matrix, and the freeze baking it.
- Which filters a splat cloud should warn about: the ones that move points
  (smoothing, *Apply Transform* with a non-similarity) silently detach the ellipsoids.
  A warning keyed on `splatDegree()` is cheap; a per-filter flag is not.
- Python access: whether `Mesh` exposes the splats as one structured array, or only
  through *Compute Splat Scalar*.
- Writing the compressed formats, or reading them only.
- PLY files that store SH or rotation under other names (some trainers' variants): map
  them in the vcglib splat PLY reader's header check.

## Non-goals

- Training or optimizing splats. MeshLab views and edits; it does not fit.
- Any CUDA dependency. The renderer is QRhi and stays that way.
- Mixing splat and mesh layers in one view, initially.
- Reimplementing a third-party viewer inside MeshLab rather than using its
  technique.
