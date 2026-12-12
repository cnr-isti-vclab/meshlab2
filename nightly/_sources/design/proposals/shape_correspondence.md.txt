# Shape Correspondence by Functional Maps

**Status: proposal, 2026-12-11. Only the first step is implemented:** the remeshing,
as *Remesh by Intrinsic Delaunay Sampling (ReMatching)* in `plugins/filter_rematching`.
The proposal covers the rest of the ReMatching pipeline: a dense correspondence between two
layers that are not aligned, and may not even be the same object, and the transfer of
attributes through it.

See also: [Vocabulary](../vocabulary.md) (`Transfer` / `Between Layers` already anticipates
"a computed match between two layers"), [Coarse Alignment Methods](coarse_alignment_methods.md)
(rigid alignment, which this is not), [Adding a Filter](../adding_a_filter.md).

## What MeshLab cannot do today

Every filter in `Transfer/Between Layers` (for example *Transfer Vertex Attributes from Another
Layer*, *Transfer Texture from Another Layer*) finds the source point as the **closest point in
space**. That needs the two layers to be aligned and to have nearly the same shape. It cannot:

- carry a color, a scalar, a segmentation or a texture between two poses of one body, or two
  statues of one subject, or two scans before and after a restoration that moved a limb;
- give a model the landmarks of a template;
- answer "which part of this cast corresponds to which part of that one".

A *correspondence* answers all three: for every vertex of one layer, a point on the other,
found from intrinsic shape alone (distances along the surface, not in space). The functional
maps framework (Ovsjanikov et al. 2012) is the standard way to compute one, and ZoomOut
(Melzi et al. 2019) its standard refinement. Both are well understood and need little code.
What they cannot do alone is scale: they need Laplacian eigenvectors, and an eigensolve on a
million-vertex scan takes minutes and gigabytes.

## The ReMatching pipeline

ReMatching (Maggioli, Baieri, Rodolà and Melzi, ECCV 2024, arXiv:2305.09274) makes it scale in
three steps:

1. **Remesh** both layers to a few thousand vertices, keeping the topology and the intrinsic
   metric. Implemented: `rm::remesh`, vendored in `plugins/filter_rematching/upstream`.
   Measured on an optimized build: 1.3 s for a scan of 1 million faces, 2.7 s for one of
   2.2 million, at 3000 or 30000 target vertices alike; a genus-15 statue kept its genus at
   703, 1277 and 3250 vertices.
2. **Match** the two low-resolution meshes with any functional-map method. The paper uses
   ZoomOut, and the product-preservation optimization of Nogneng and Ovsjanikov (2017).
3. **Extend** the result to the original meshes. Each original vertex is projected on the
   closest point of its remeshed copy, which is a blend of at most three low-resolution
   vertices. That gives a sparse matrix $U$ ($n \times s$, three entries a row) that extends any
   low-resolution function, the eigenvectors included: $\Phi = U_M \hat\Phi$. The point map is
   then found at full resolution by a nearest-neighbor search in the spectral embedding:
   each row of $U_N \hat\Psi C$ against the rows of $U_M \hat\Phi$.

The paper reports a 750k-vertex faun matched to a 3.5M-vertex statue in about 2 minutes. On
the SHREC'19 benchmark it reports an average geodesic error of 5.87·10⁻² with ZoomOut, against
29.36·10⁻² for ZoomOut at full resolution and 16.84·10⁻² for Scalable Functional Maps
(Magnet and Ovsjanikov 2023).

Note: the recipe returned by `rm::remesh` maps each **low-resolution** vertex to the original.
$U$ is the other direction, from every original vertex to the low-resolution surface, and is a
closest-point query: vcglib's `GridStaticPtr` and `GetClosestFaceBase`, as the existing
transfer filters do.

## Proposed filters

The output is a transfer, so the filters go in `Transfer/Between Layers`. They follow the
grammar of the existing ones, *Transfer … from Another Layer*, with the method as a qualifier.

| Stage | Filter | What it does |
|---|---|---|
| 1 | *Transfer Vertex Attributes from Another Layer by Functional Map (ReMatching)* | Computes the correspondence from the current layer to the source layer, then pulls the chosen attributes (colors, scalars, normals, positions) through it. Two transfer modes: **pointwise** (each vertex takes the source value at its matched point: values are exact, the map's errors show as jumps) and **spectral** ($f_M = \Phi C \Psi^{+} f_N$: smooth, low-pass filtered by the basis size, the mode the paper prefers for functions). |
| 1 | the same filter, *Store the Map* option | Writes the matched source vertex index of every vertex as a named per-vertex attribute, so that scripts and MCP clients can read the correspondence itself. |
| 2 | *Transfer Texture from Another Layer by Functional Map (ReMatching)* | The texture version, through the pointwise map, for layers that already have a parametrization. |
| 2 | landmarks | Lets user-picked point pairs (a measurement or annotation tool) constrain the initial map. |

The remeshing filter stays useful alone. The pipeline does **not** call it on the layers: it
remeshes internal copies, so the document gains no layers it did not ask for.

### What stage 1 needs, and what is already here

| Piece | Source | Code to write |
|---|---|---|
| Remeshing | `filter_rematching/upstream` (done) | none |
| Cotangent Laplacian and mass matrix | libigl `cotmatrix`, `massmatrix` (vcpkg, already linked by `filter_igl`) | none |
| First 50–200 eigenpairs of a few-thousand-vertex Laplacian | libigl `igl::eigs`, or Spectra (vcpkg `spectra`, header-only, MPL-2.0), see Q3 | a call |
| Initial functional map | see Q1 | 50–300 lines, depending on the answer |
| ZoomOut | Eigen: alternate a nearest-neighbor point map and a basis growth | about 100 lines |
| Nearest neighbor in 50–200 dimensions | brute force at low resolution; nanoflann (vcpkg, BSD-2) or brute force in blocks at full resolution | a call |
| Projection matrix $U$ | vcglib closest-point grid | about 50 lines |
| Attribute pull | as in *Transfer Vertex Attributes from Another Layer* | reuse |

Everything that is general geometry processing (the projection, ZoomOut on given bases) could
go to vcglib as a `functional_map.h`: vcglib headers already use Eigen (`harmonic.h`,
`geodesic_heat.h`, `implicit_smooth.h`). The filter would then be a thin adapter.

## Open questions

**Q1. The initial map.** ZoomOut refines a map; it does not find one. The paper's SHREC'19 runs
use the benchmark's initialization. Three options, cheapest first:

- **From a rigid pre-alignment.** If the layers are roughly aligned in space, the closest-point
  map gives the initial $C$. Users would run an aligner first: *Align … by Congruent Point Sets
  (OpenGR)*, then ICP. This is cheap but useless for different poses.
- **From descriptors.** Wave or heat kernel signatures, solved for $C$ with Laplacian
  commutativity and orientation preservation (Ren et al. 2018). This is the standard automatic
  start, but it fails on intrinsic symmetries: left and right swap.
- **From landmarks.** A few point pairs the user picks. This is the most robust, and needs a
  picking tool with two layers.

The proposal is the rigid option plus descriptors for stage 1, and landmarks in stage 2. This
is a question for Paolo and the authors: which initialization they would trust on cultural
heritage scans.

**Q2. Where the correspondence lives.** The options are a transfer that recomputes the map
every time (simple and stateless; its cost is unmeasured, the paper's 2 minutes for 750k against 3.5M vertices is the only figure), or a map stored on the layer and reused.
`MeshEntry::pluginData` fits a stored map: it is dropped on any geometry change, which is
exactly when a map goes stale. Stage 1 proposes stateless, plus the *Store the Map* attribute.

**Q3. The eigensolver.** `igl::eigs` is already linked but is a simple subspace iteration;
Spectra is the usual choice for 100 eigenpairs. Measure both on the remeshed gargoyle
fixture before choosing.

**Q4. The full-resolution nearest-neighbor search.** The paper names it as the bottleneck at
millions of vertices. A cheaper variant would map the low-resolution vertices only, then send
each original vertex through its projection. That gives a point inside a target triangle,
not a nearest neighbor. It would need the authors' view on whether it loses accuracy.

## Tests

- **Behavioural:** a mesh against a copy deformed by a non-rigid bend, with ground truth from
  the vertex identity. Assert the average geodesic error, in units of the diagonal, below a
  bound, and the transferred coordinates as colors.
- **Real data:** two range maps of `rangemaps` are the same object, so the map between them
  must agree with the alignment to within the scan resolution.
- **Smoke:** the filter is a two-layer filter, so it joins the smoke tier only through the
  multi-layer fixtures.

## Licences

| Piece | Licence |
|---|---|
| ReMatching core (vendored) | MIT |
| libigl | MPL-2.0 |
| Spectra (if chosen) | MPL-2.0 |
| nanoflann (if chosen) | BSD-2-Clause |

No network weights and no learned components are involved.
