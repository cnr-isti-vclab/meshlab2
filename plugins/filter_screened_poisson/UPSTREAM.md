# Vendored PoissonRecon Provenance

This document records where the vendored `PoissonRecon` source subtree
came from, which vendored files were modified locally, and how to refresh it.

## Upstream source

- Upstream repository: `https://github.com/mkazhdan/PoissonRecon`
- Local reference clone used for comparison: `.reference/PoissonRecon`
- Vendored subtree in MeshLab: `plugins/filter_screened_poisson/Src`
- Current reference commit:

```text
cd6dc7d33f028b2e6496f5cd999c25cecd56aff2
```

The vendored subtree was copied from `.reference/PoissonRecon/Src` and then kept
as close as possible to the reference source. MeshLab-specific integration code is kept
outside the vendored subtree.

## MeshLab integration files outside the vendored subtree

These files are intentionally separate from `Src` so future refreshes
remain easy to review:

- `plugins/filter_screened_poisson/poissonrecon_backend.h`
- `plugins/filter_screened_poisson/poissonrecon_backend.cpp`
- `plugins/filter_screened_poisson/poissonrecon_adapter.h`
- `plugins/filter_screened_poisson/poissonrecon_adapter.cpp`
- `plugins/filter_screened_poisson/screenedpoissonfilterplugin.cpp`
- `plugins/filter_screened_poisson/CMakeLists.txt`

## PointInterpolant

*Create Isosurface from Vertex Scalar* and *Transfer Vertex Scalar by Smooth Interpolation* run
the fit of the `PointInterpolant` program (`Src/PointInterpolant.cpp`, `Execute`), which has no
library entry point as `PoissonRecon` and `SSDRecon` have in `Src/Reconstructors.h`. The fit is
reproduced in `poissonrecon_backend.cpp` (`fitInterpolant`) for values only, degree 2, free
boundary, the program's defaults, and its result is put in a `Reconstructor::Implicit`, so that
the reconstructors' level-set extraction and `Evaluator` serve it unchanged. The program's
`ConstraintDual` and `SystemDual` for values live in its `.cpp`, so they are copied there too.
What differs from the program:

- **The resolution is the program's `--width`**, a *Cell Size* in the document's units, not a
  depth; the depth follows, capped at 12.
- **No files**: the samples are the layer's vertices and scalar, moved by its matrix, as the
  reconstructors take their points; the program's `--tree`, `--grid` and 2D image outputs are not
  offered.
- **Gradient constraints are not offered.** With values 0 at the points and gradients equal to
  the normals, under the bi-Laplacian, the fit is the energy `SSDRecon` already solves through the
  same `FEMTree` calls (`Src/Reconstructors.h`, the SSD solver): not a third reconstructor.

When `PointInterpolant.cpp` changes upstream, compare `Execute`'s value path with
`fitInterpolant`. `FilterTests::pointInterpolantContoursAndTransfersAScalar` checks the result:
the isosurface at 0.5 of the distance from the origin, sampled at 4000 random points, is the sphere
of radius 0.5 within 0.0023.

## Vendored files modified locally

At the moment, three files inside `Src` differ from the reference clone:

- `plugins/filter_screened_poisson/Src/MultiThreading.h`
- `plugins/filter_screened_poisson/Src/FEMTree.h`
- `plugins/filter_screened_poisson/Src/Geometry.h`

### Thread-count setter (`MultiThreading.h`)

Purpose: expose a small setter for the PoissonRecon thread-count static so MeshLab
can control the solver thread pool from the filter parameter/UI.

Current local change:

```diff
+ static void SetNumThreads( unsigned int n ){ _NumThreads = n>0 ? n : 1; }
```

Rationale:

- MeshLab needs to map the filter `threads` parameter to the PoissonRecon backend.
- Keeping this as a one-line vendored patch is simpler and easier to reapply than
  moving thread-pool control into a larger fork.

### MSVC template-parser compatibility (`FEMTree.h`)

Purpose: allow the vendored source to compile with the conforming MSVC mode
propagated by Qt (`/permissive-`).

Current local change: parenthesize the four recursive SFINAE conditions that use
`D<Dim`, for example:

```diff
- typename std::enable_if< D< Dim >::type
+ typename std::enable_if< (D<Dim) >::type
```

Rationale:

- MSVC 14.44 otherwise reports `C2988`/`C2059` while parsing these member-template
  overloads.
- This is a syntax-only disambiguation; it does not alter the recursion or runtime
  behavior.
- The form matches existing parenthesized conditions elsewhere in the same upstream
  file and keeps MeshLab's normal conforming compiler mode enabled.

### Value-initialized `DirectSum` (`Geometry.h`)

Purpose: stop NaN vertex densities in the extracted level set.

Current local change:

```diff
- DirectSum( void ){}
+ DirectSum( void ) : _first() , _rest() {}
```

Rationale:

- `AddIsoPolygons` (`FEMTree.LevelSet.3D.inl`) gives a coplanar polygon a barycenter vertex
  with `Vertex c; c *= 0;` and then sums the polygon's vertices into it. `Vertex` is a
  `DirectSum` of two `Point`s, which zero themselves, and a plain `Real`, the density weight,
  which the empty constructor left uninitialized: whenever the stack held a NaN or an inf,
  `* 0` kept it, and the barycenter's density came out NaN.
- Measured 2026-12-09 on `.reference/meshlab/sample/rangemaps/two_finely_aligned.mlp`, Screened
  Poisson with defaults: 1,261 of 63,687 vertices had a NaN `density` before, none after.
  `FilterTests::poissonDensityIsFinite` checks it.
- Upstream master has the same constructor and the same `c *= 0` (checked 2026-12-09), so
  this is worth reporting there. Fixing the constructor rather than the one call site covers
  every other default-constructed `DirectSum` too.

## How to verify current local differences

From the MeshLab repo root:

```bash
diff -rq .reference/PoissonRecon/Src plugins/filter_screened_poisson/Src
```

For full patches of the locally modified vendored files:

```bash
diff -u .reference/PoissonRecon/Src/MultiThreading.h \
  plugins/filter_screened_poisson/Src/MultiThreading.h
diff -u .reference/PoissonRecon/Src/FEMTree.h \
  plugins/filter_screened_poisson/Src/FEMTree.h
diff -u .reference/PoissonRecon/Src/Geometry.h \
  plugins/filter_screened_poisson/Src/Geometry.h
```

Or use the helper script:

```bash
plugins/filter_screened_poisson/check_upstream_status.sh
```

## Recommended update workflow

When a newer `PoissonRecon` version needs to be integrated:

1. Update the local reference clone:

```bash
git -C .reference/PoissonRecon fetch
git -C .reference/PoissonRecon checkout <new-commit-or-tag>
```

2. Compare the current vendored subtree against the updated reference:

```bash
plugins/filter_screened_poisson/check_upstream_status.sh
```

3. Refresh the vendored subtree from the new reference copy.
   - Prefer copying `Src` cleanly from `.reference/PoissonRecon/Src`
   - Reapply the minimal local vendored patches in `Src/MultiThreading.h` and
     `Src/FEMTree.h`

4. Rebuild MeshLab and retest:

```bash
cmake --build build-release --target MeshLab2 -j4
```

5. Update this file:
   - replace the reference commit hash
   - confirm the list of locally modified vendored files is still correct
   - adjust the patch summary if needed

## Maintenance rule

Try to keep all future MeshLab-specific changes out of `Src` unless a
small vendored patch is clearly preferable. When a vendored patch is necessary,
record it here immediately.
