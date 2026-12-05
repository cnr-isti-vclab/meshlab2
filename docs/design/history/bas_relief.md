# Bas-relief from a 3D view

Completed 2026-12-04.

The four filters create a new closed rectangular plate from the visible surface
of the current triangle mesh. They share camera sampling and plate construction.
The depth transformations are independent implementations of the papers.

| Published method | Target | Evidence and scope |
|---|---|---|
| Cignoni, Montani and Scopigno (1997) §3.1 | Cignoni filter | One image-precision projection. Preserve the perspective depth mapping and scale the relief height. |
| Weyrich et al. (2007) §§3.1–3.4 | Weyrich filter | One projected height field, logarithmic gradient compression, silhouette handling and shared Poisson integration. Optional feature enhancement uses one diffusion band. |
| Kerber et al. (2010) §2 | Kerber Range filter | One masked bilateral split, followed by diffusion on the detail layer and three-band recombination. |
| Kerber et al. (2010) §3 | Kerber Gradient filter | Two masked bilateral splits (horizontal and vertical), with foreground outlier rejection and shared Poisson integration. |

Four filters in one plugin. The existing screen rasterizer and camera state are
reused. The mesh-independent height processing and regular-grid plate builder
live in vcglib. The plugin owns the camera, mesh transform and document changes.

By default the camera's recorded viewport sets the framing and aspect, with a
square fallback for camera states without a viewport. **Fit to Mesh** uses the
same perspective framing as Snapshot's **Fit the image to the scene**, applied
to the current layer's triangle surface. It keeps the eye fixed and adjusts
the camera aim, field of view, and image aspect to enclose the surface. The
live view stays as it was. Fit requires a perspective camera from which the
whole surface can be framed. The resolution sets the number of samples along
the longer side in both modes, up to 4096. A square grid at that limit has
16.8 million samples and produces about 33.6 million triangles. Integer
rounding retains the whole fit and the
samples stay square. The plate lies in the XY plane with the bottom-left
sample at the origin and positive Z facing the viewer. Its scale comes from the
camera's framing plane through its orbit center. Relief height and backing
thickness are fractions of the longer side. The backing extends below the
lowest surface height. A constant field makes a flat plate.

The CPU sampler clips in homogeneous coordinates and interpolates post-divide
depth over the visible triangles. Perspective depth is affine in reciprocal
view depth, preserving a plane's slopes in image space. Background is tracked
independently of depth. The sampled near-to-far depth convention is also used
for orthographic cameras, with linear depth in that case.

Cignoni fits the far plane to the deepest referenced face vertex in camera
space, keeping the camera's framing and near plane. The background is placed
at that surface depth. The fit covers the whole layer surface, including faces
hidden in the chosen view. The sampler skips the redundant far-plane clip so
roundoff cannot discard faces on that plane. This puts more of the height
budget into the object itself when the viewport's far plane would leave
empty space behind it.
The three other methods use the camera's regular depth range.

The two screen-space clipping paths share vcglib's
`ClipOutlineByHalfSpace` traversal. Each caller supplies its signed distance,
intersection calculation, boundary policy, and output consumer.

| Previous loop | Shared target | Measured behavior to preserve | Result |
|---|---|---|---|
| `touches` in `selectfilterplugin.cpp` | `ClipOutlineByHalfSpace` in `vcg/space/clip_half_space.h` | One strict eye plane, projected edges of two vertices and faces of three vertices, closing crossing emitted last | Same outline and intersection arithmetic |
| `rasterizeReliefDepth` in `basrelieffilterplugin.cpp` | Same helper | Six inclusive homogeneous planes, polygon scratch space for nine vertices, closing crossing emitted first on each plane | Same polygon order for the raster fan |
| **Two callers** | **One traversal** | **One eye plane or six frustum planes** | **Both keep their clip policies** |

The gradient methods use forward differences and the matching transpose for
integration. The solve includes zero targets at suppressed discontinuities.
Weyrich measures slopes in units of normalized height per long side of the
plate so smooth slopes have similar values at different resolutions. It can
fix the background samples to zero or let them participate in the solve.
Its feature scale is an optional single band based on diffusion that
excludes silhouettes. It integrates at the requested sample resolution.
Kerber Gradient detects outliers separately on both axes, then excludes their
union from the filters. It integrates on the rectangle and uses the foreground
mask in its final height normalization. Both gradient methods minimize the
discrete gradient error with sparse conjugate gradients.
Both use a geometric multigrid V-cycle with bilinear prolongation,
transpose restriction, and reversed red-black Gauss-Seidel sweeps on the way
back to the fine grid. The outer boundary stays free and the relative
residual tolerance stays at \(10^{-7}\). Kerber Gradient, Weyrich with a
receding background, and a fully covered grid use one fixed reference height.
When Weyrich fixes a background, its samples stay fixed on the fine grid and
a coarse cell is free only if all samples in its fine block are free.
This keeps holes and gaps constrained during coarse correction. Thin
foreground features are still represented and smoothed on the finer grids.
The coarsest system is solved directly.
On the larger grids, MeshLab runs independent rows of each color through
its shared worker pool. A color completes before the next begins.
Restriction also groups rows by the coarse rows they write, and prolongation
writes independent fine rows. Small levels run inline.
Progress and cancellation checkpoints run during bilateral filtering,
diffusion, Poisson assembly, and conjugate-gradient iterations. Preconditioner
setup and plate construction report their stage before starting and check
for cancellation before proceeding to the next stage.

References

- [Cignoni et al., Computer-Assisted Generation of Bas- and High-Reliefs](https://doi.org/10.1080/10867651.1997.10487476)
- [Weyrich et al., Digital Bas-Relief from 3D Scenes](https://doi.org/10.1145/1276377.1276417)
- [Kerber et al., Real-time Generation of Digital Bas-Reliefs](https://doi.org/10.3722/cadaps.2010.465-478)


## Archive move

| Current | Target | Evidence | Verdict |
|---|---|---|---|
| `docs/design/bas_relief.md` | `docs/design/history/bas_relief.md` | One 93-line document, an unused destination, and one incoming vocabulary link | Archive one document, update the vocabulary link, and add one History index entry |
