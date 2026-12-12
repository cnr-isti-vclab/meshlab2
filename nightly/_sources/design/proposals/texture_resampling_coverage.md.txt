# Texture Resampling Coverage

[Texture Resampling](../history/texture_resampling.md) decided that every filter that gives a
layer new texture coordinates carries its textures across, behind a *Resample textures* option
on by default, and moved ten filters onto the shared resampler (2026-11-28 and 29). How that
works is in [Data Model](../data_model.md#parametrization-and-resampling). This proposal
is what the rule still does not cover, found when that record was closed on 2026-12-11.

**Status: not implemented; nothing approved.** Measured on 2026-12-11: the manifests that
declare `WT` in `outputModifies` and have no `resampleTextures` parameter, read against their
code.

## 1. Parametrizers that leave stale textures

These replace the faces' texture coordinates and do nothing about the layer's textures: the
images stay, bound to coordinates they no longer fit. None of their plugin sources calls the
resampler or the texture bookkeeping (`TextureAssociationUtils`).

| Plugin | Filters |
| --- | --- |
| `filter_igl` | *Parametrize by Harmonic Map*, *by Least Squares Conformal Maps*, *by As-Rigid-As-Possible*, *by SLIM* (libigl) |
| `filter_geogram` | *Parametrize by Least Squares Conformal Maps*, *by Spectral Conformal Maps*, *by Angle-Based Flattening*, *by Atlas*, and *Pack UV Charts* (geogram) |
| `filter_texture` | *Parametrize by Flat Plane* |
| `filter_expression` | *Parametrize per Wedge by Expression* |

Each would take the two calls the moved filters make, `beginParametrizationChange` before the
new coordinates and `finishParametrizationChange` after, and the `resampleTextures` parameter.
Several of these filters are newer than the survey that listed the ten.

## 2. Writers of `WT` that need nothing

Measured the same day, so the next survey need not look again: *Merge Close Wedge UVs* and
*Convert Per-Vertex UV to Per-Wedge UV* keep the mapping; *Simplify by Quadric Edge Collapse
with Texture* keeps the coordinates it collapses onto; *Transfer Color from Visible Rasters to
Texture* and the two *Colorize Texture* filters make the texture they write; *Remove Textures*
removes them; *Remesh by Intrinsic Delaunay Sampling (ReMatching)* -- to check when it gains
texture support.

## 3. Tests the record left open

The patch parametrizations' resampling (it needs registered rasters), the content
*Defragment Texture Atlas* resamples against its source, and the Texture Consolidation
variant's refusal of a layer with several textures have no test.
