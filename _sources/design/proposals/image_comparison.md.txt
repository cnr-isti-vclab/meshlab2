# Image comparison in MeshLab

**Status, 2026-12-11: implementation in progress.** The initial filters and their limitations are described below. The remaining stages, names, estimates and defaults are recommendations for review.

## Initial implementation in progress

The first document information filters compare current planes of two raster layers, or two live texture assets selected on mesh layers. They produce numerical summaries, open a modeless comparison viewer, and optionally export a scalar float PFM and a PNG validity mask. The viewer shows reference, test and map side by side with synchronized pan and zoom, pixel-value inspection, a selectable color map, an adjustable range and a color legend; its colorized PNG export does not alter the float map. Inputs are required to share pixel coordinates and dimensions. They compare encoded sRGB, interpreting untagged images as sRGB and converting tagged inputs through Qt; nonzero input alpha and an optional external mask select pixels. Absolute difference averages three channel differences. SSIM uses luma (Rec. 709 weights applied to the encoded sRGB values, not linear luminance), an 11×11 Gaussian of sigma 1.5, normalized valid weights and at least 50% full-kernel support, including at the image boundary. Invalid map pixels are NaN. Means, quantiles, standard deviation, the count and fraction of pixels worse than a threshold (above it for the absolute difference, below it for SSIM), RGB per-channel MAE/MSE, aggregate MAE/MSE/RMSE and PSNR are returned. The OpenCV dependency uses its core and image-processing modules; mask-normalized SSIM uses OpenCV Gaussian and arithmetic operations. Snapshot and map exports share the original PFM writer.

Raster inputs currently use one-based layer positions and their current planes, not a raster-picker control. The initial filters do not yet support mixed source types, two foreground masks or UV coverage, linear-light or float inputs, color-difference metrics, FLIP or MS-SSIM, project-persisted result layers, cancellation, or JSON report export. SSIM summary statistics use valid local windows; aggregate color errors use valid input pixels. The rest of this document remains the proposed scope, not a claim that those stages are complete.

## Goal

Compare two corresponding images in MeshLab, inspect where they differ, and report reproducible numerical summaries. The motivating cases are two snapshots of the same view, a rendered image against a photograph with known pixel correspondence, and texture images before and after processing. Depth and view-space normal snapshots are also useful inputs.

The basic result is a scalar difference map with an independently controlled visualization, a mask describing which pixels were evaluated, and a report that records the metric and its settings. The input images stay available for visual inspection.

## Existing facilities and integration boundary

- A document raster has a camera, one or more planes, and a current plane. Its plane image is a `QImage` and is decoded through the document's raster machinery. `Document::addRasterImage` can add a displayed image. See [Data Model](../data_model.md) and [document.h](../../../src/core/document.h).
- Snapshot already exports a color PNG, a foreground mask PNG, floating-point linear depth PFM and optionally view-space normal PFM with the same fitted camera and dimensions. Its PFM writer is the file-local `writePfm` in [snapshotdialog.cpp](../../../src/ui/snapshotdialog.cpp). Color and mask carry camera metadata. See [Rendering](../rendering.md#snapshot-capture).
- Filter descriptors currently define `None`, `SingleMesh`, and `WholeDocument` input domains, and information, mesh modification, and new-mesh output domains. Parameters include file paths and meshes, but no raster selector. `outputValues` can return numerical results. See [meshfilterplugin.h](../../../src/plugins/meshfilterplugin.h) and [Adding a Filter](../adding_a_filter.md).
- A focused search for SSIM, PSNR, CIEDE2000 and image comparison in `src/`, `plugins/`, `vcglib/vcg/` and `vcglib/wrap/` found no reusable comparison implementation. Recheck before implementation.

A file-based information filter could deliver numbers with little framework work. A raster-only tool could display a colorized map using `QImage`. Both inputs, the float map, mask, summaries, undo, project save and Python access need a coherent design. Stage 0 must establish the smallest shared extension by tracing existing raster creation, undo and save paths. A dedicated comparison dialog backed by the same computational service is an alternative if raster parameters and outputs would otherwise distort filter semantics. Do not select either route until the audit and a small end-to-end prototype settle it.

## Image I/O

Use MeshLab's existing Qt image facilities for camera-associated images, texture assets, external color images, masks and PNG previews. Reuse the document and texture loading paths for live in-memory images, and `QImageReader` and `QImageWriter` for files where appropriate. The supported formats are those provided by the deployed Qt build and image plugins. Preserve image color-space metadata and avoid conversions that quantize values before metric evaluation.

Extract Snapshot's existing `writePfm` into a shared image-I/O utility and use it for floating-point difference maps as well as Snapshot depth and normal exports. Preserve the existing one- and three-channel float32 PFM format, little-endian data, bottom-first row order, original units, error handling and atomic save behavior. Test byte-level compatibility with existing Snapshot exports. Add a corresponding PFM reader for the depth and normal comparison stage, including validation of dimensions, channel count, scale, byte order, truncation and non-finite values. Float maps need a suitable in-memory representation independent of an 8-bit preview.

Qt's deployed format support and precision should be measured before HDR input is specified. Evaluate an additional codec or image-I/O library only for an identified format or precision requirement that Qt's deployed plugins cannot satisfy. Ordinary LDR image comparison and PFM output do not require such a dependency.

## Inputs and correspondence

1. Select reference and test independently from camera-associated raster planes, mesh texture assets, or image files. Support all pairings, including two textures from different mesh layers, a texture against a file, and two raster planes. Support snapshot PNGs in the first stage. Select explicit depth or normal PFM files for the corresponding later stage.
2. Require identical width and height and matching pixel coordinates. Report a size mismatch with both sizes. Never silently resize, align, change camera, crop, or register. Camera metadata, when available, can be compared and reported; missing metadata must be visible to the user. Equal metadata alone does not establish scene correspondence.
3. Keep each image's profile and transfer function with the calculation. Define and report the behavior for an untagged image. The proposed default for ordinary untagged PNG/JPEG is sRGB with D65; tagged images are converted through their profiles. Offer encoded-sRGB and linear-sRGB numerical comparison as explicit choices. Report the chosen domain, range, conversion and reference white. Perceptual metrics receive the domain specified by their implementation.
4. Define alpha explicitly. By default compare pixels selected by the mask and require both inputs to have nonzero alpha. An explicit alpha option can compare alpha as a separate scalar channel; do not silently composite over a background. Record the choice.
5. Reject incompatible formats, non-finite floating values in included pixels, and an empty evaluation mask with an actionable message. Inputs and outputs are not modified on failure or cancellation.

## Texture images and UV coverage

Texture assets are first-class sources in the same comparison tool as camera-associated raster planes. A source specifies a mesh layer and a texture slot, with the layer and slot name recorded in the report. MeshLab already keeps texture assets in `Document::MeshEntry::textureAssets`, offers `textureref` parameters tied to a source mesh, and loads associated images through `TextureAssociationUtils::loadAssociatedTextureImage`. Audit these paths and their material-slot mapping for multiple textures, packed images and unsaved in-memory edits. Read the live document image, including edits that have not yet been saved. Follow the existing texture output and undo conventions if the user chooses to add a preview to a mesh. [Adding a Filter](../adding_a_filter.md) documents `textureref` and texture outputs.

The default texture comparison works in image coordinates. It is meaningful when the two images use the same atlas layout and resolution, including comparing a texture before and after a filter. Different UV layouts, repacked atlases, or a texture compared against a camera image need a correspondence established by the user or a separate surface-based reprojection. Neither equal image dimensions nor similar mesh geometry establishes that correspondence.

Offer full-image comparison and an optional UV coverage mask for each selected mesh and texture slot. Propose intersection and union policies with separate uncovered counts. Use the existing texel-coverage rasterization where it supports the required coordinate, slot and pixel-center conventions. Audit overlaps, per-wedge coordinates, multiple materials, tiled UVs and out-of-range coordinates before specifying behavior. Report the coverage source and handle gutter/dilation pixels explicitly. A user-supplied mask remains available. Neighborhood metrics apply the mask rules below, including chart boundaries and padding.

A texture may encode base color, normals, roughness or another material quantity. Record its selected role, profile and transfer function. Apply color metrics only when the chosen interpretation is color. A normal texture needs its own tangent-space decoding and frame convention, distinct from Snapshot's view-space normals. Add that mode only when the texture semantic and tangent-frame assumptions are made explicit. Compare raw channels under a declared numerical domain for other data textures.

## Masks and borders

Allow no mask, a user-supplied binary mask, or one foreground mask per input. A selected mask must match the image dimensions. For a mask PNG, zero means excluded and nonzero included. For two foreground masks provide **intersection**, **union**, **reference**, and **test** policies. Report reference-only, test-only and common foreground pixel counts so silhouette changes remain measurable. Intersection is the proposed default for surface color/depth/normal comparisons. Union is useful for silhouette inspection; color or geometry scores in one-sided pixels require an explicit background/fill policy and must not silently treat missing depth or normals as zero.

Neighborhood metrics need an additional rule. Compute their local statistics from valid pixels only using normalized weights. Require a configurable minimum valid support, proposed initially as 50% of the full kernel weight, and mark insufficient-support centers invalid. Apply the same rule to the image boundary, record the threshold and kernel, and test the behavior on mask holes and a foreground edge. For FLIP, whose spatial filtering is defined by the reference implementation, audit the dependency and select a mask/boundary policy against its API before claiming masked results. An initially supported alternative is to compute FLIP on full images and pool only explicitly valid centers, with a stated influence radius and no claim that excluded neighbors cannot affect the map.

## Metrics and outputs

| Metric | Map and summary | Proposed calculation and implementation | Main decisions |
| --- | --- | --- | --- |
| Absolute RGB difference, MAE, MSE and RMSE | Per-channel absolute map and scalar channel-mean map; per-channel and aggregate MAE/MSE/RMSE | Straightforward native CPU implementation. Aggregate over the same included pixels and equally weighted selected channels. | Report domain and range. Retain the float scalar map. |
| PSNR | Global scalar derived from aggregate MSE | `10 log10(peak²/MSE)`, with user-visible peak in the selected domain. Identical images yield positive infinity. | No independent PSNR map. Serialize infinity explicitly in JSON/Python rather than as an invalid JSON number. |
| SSIM | Local similarity map and mean SSIM | Evaluate rmgr::ssim as the optimized LDR implementation. Verify its formulation against the 2004 SSIM 11×11 Gaussian window, sigma 1.5, K1 0.01 and K2 0.03. Compare luminance initially and record the dynamic range. | Preserve signed local values and record the scale, kernel and masking policy. Compare against a known implementation. |
| MS-SSIM | Per-scale scores and global score; optional per-scale maps | A separate stage using a documented reference implementation and its downsampling and pooling rules. | Specify the image-size minimum and mask propagation at each scale. Avoid presenting a fabricated single-resolution map. |
| ΔE2000 | Per-pixel ΔE map and distribution | Convert color-managed inputs to CIELAB with an explicit reference white and chromatic adaptation, then apply CIEDE2000. Evaluate the [MIT C++ implementation](https://github.com/gfiumara/CIEDE2000) and its test vectors. | Document the adopted white point, adaptation and treatment of out-of-gamut inputs. |
| LDR-FLIP | Error map and distribution | Evaluate [NVIDIA FLIP](https://github.com/NVlabs/flip), BSD-3-Clause, C++ code. Record upstream version, view parameters and color input. | Confirm API, dependencies, mask behavior and license for every file actually used before pinning. |
| HDR-FLIP | Error and exposure maps plus distribution | Evaluate the same upstream HDR implementation using linear HDR inputs and recorded exposure and tone-mapping settings. | Requires an actual HDR float-image reader and storage path; define supported ranges and NaN handling. |
| Depth difference | Signed test-minus-reference and absolute maps in model units | Read Snapshot's float PFM and foreground masks. Summarize signed bias, MAE, RMSE and percentiles. | Both captures need the same camera coordinates and scale. Missing pixels are reported separately. |
| Normal difference | Angular map in degrees | Normalize valid nonzero view-space vectors, clamp the dot product, and use `acos`. Report mean, median, high percentile and maximum. | Both snapshots must use the same camera axes and normal orientation. Zero normals are invalid. |

All scalar difference maps, including SSIM, are stored and exported with their metric and units. A heat map is a view of those values, with a reported color scale and an explicit invalid-pixel color. The viewer offers fixed user bounds and an automatic percentile scale. A difference map saved only as an 8-bit heat map cannot support later numerical analysis, so keep float output independently, such as PFM plus a PNG preview and a JSON report. Use the shared Snapshot PFM writer for scalar float maps and Qt for the PNG preview. The corresponding PFM reader and any document-level float raster storage remain to be designed.

**LPIPS** is a useful learned metric for a later backend. Its [reference code](https://github.com/richzhang/PerceptualSimilarity) uses PyTorch and network weights. Evaluate packaging, weight licenses, model selection, inference runtime, preprocessing and platform support before estimating a native integration. A separate optional backend is a candidate. No global LPIPS score or upsampled feature map should be described as a calibrated pixel error.

## Numerical report

For every scalar map report valid and excluded pixel counts, mean, median, standard deviation, minimum, maximum, 95th and 99th percentiles, and the count and fraction above a user-specified threshold. For SSIM use the valid similarity distribution and optionally report a separately named dissimilarity. MSE, RMSE and PSNR are global reductions as defined above. Per-channel RGB numbers accompany the aggregate. Report both foreground overlap counts and the chosen pooling mask.

Keep numeric map values and summary settings independent of the heat-map color scale. The report records input identities, dimensions, selected planes, camera metadata status, masks, pixel count, metric version and parameters, color conversion, units, and any resampling or preprocessing. Machine-readable output is available to scripts and can be saved beside the maps. Filename collisions and partial output failures must be handled through the existing export conventions.

## Reuse and dependency choices

Use the existing Qt image-loading and writing, color-management and texture-association paths, and share one metric engine between raster, texture and file sources. Reuse an existing library when it supplies the needed map, parameters, license and cross-platform behavior. The following candidates require an actual build, license and output comparison in stage 0 before a dependency decision.

| Candidate | What it offers | Assessment to perform |
| --- | --- | --- |
| [NVIDIA FLIP](https://github.com/NVlabs/flip) | BSD-3-Clause C++ LDR/HDR perceptual error maps | Strong first candidate for a pinned implementation. Audit its included third-party files and actual input, mask and build requirements. |
| [CIEDE2000](https://github.com/gfiumara/CIEDE2000) | MIT C++ ΔE2000 calculation | Candidate for a small vendored implementation and test vectors. RGB profile conversion and Lab adaptation remain separate responsibilities. |
| [OpenImageIO](https://github.com/AcademySoftwareFoundation/OpenImageIO) | General image I/O and processing, with FLIP support in its image algorithms | Optional HDR or unsupported-format candidate only if the deployed Qt image plugins cannot meet a specific requirement. Check the pinned vcpkg port, license, binary size, dependencies, API and color-management options. |
| [rmgr::ssim](https://github.com/romigrou/ssim) | zlib-licensed C++ SSIM with optional per-pixel map, x86 SSE/AVX/FMA and ARM NEON/ASIMD paths, optional OpenMP and no external runtime dependencies | Candidate for the optimized LDR SSIM backend, to compare with OpenCV. The upstream README describes an 8-bit grayscale API and does not document weighted masked windows. Audit the API, luminance conversion, boundary and mask semantics, precision, build options and supported CPUs before integration. |
| [OpenCV quality module](https://github.com/opencv/opencv_contrib/tree/4.x/modules/quality) | Established image-quality implementations including SSIM and MSE | Check the matching OpenCV/contrib package, transitive dependencies, deployment cost and whether map, mask, window and color semantics match this proposal. |
| [LPIPS reference](https://github.com/richzhang/PerceptualSimilarity) | Learned perceptual distance with pretrained networks | Separate optional backend. Verify weight licenses, PyTorch or another inference runtime, portability and packaging. |

The initial source scan found no existing OpenCV or OpenImageIO dependency declared in the top-level `vcpkg.json` or CMake files. Verify transitive and configured dependencies before deciding. MAE, MSE, RMSE and PSNR need only simple reductions and are reasonable to implement locally if the chosen image library does not already provide the required mask and channel semantics. SSIM and MS-SSIM should preferentially reuse a suitable tested implementation. A custom implementation remains an option when a candidate's masking, boundary behavior or dependencies do not fit, and must be checked against a pinned reference. ΔE2000 and FLIP should use the existing candidates when their audits succeed. Record exact revisions, files, local changes and licenses following [Third-Party Code](../third_party.md).

### OpenCV as an image-processing backend

OpenCV merits evaluation for direct operations on both camera-associated raster images and mesh texture assets, as well as comparison. Candidate operations include Gaussian and bilateral filtering, edge detection, morphology and image resizing, plus camera-related tools such as feature detection and image registration. Select concrete operations and document their parameters and output semantics before implementation. These operations need the same live image selection, result ownership, undo, color/alpha and Python support as comparison. MeshLab already has texture-domain operations in `filter_texture_signal_processing`, and camera mutual information in `filter_camera`. Compare each proposed OpenCV operation's behavior and intended use with what is already available.

The checked-out vcpkg repository is at the project's pinned baseline `37bb045`. Its `opencv4` port offers a `quality` feature, which requests `contrib`, which requests `calib3d`. Its default features enable additional modules. Inspect the port's actual CMake options and resulting package rather than assuming either a minimal set of libraries or that all contrib modules are built. Test with default features disabled and the required features explicitly selected. OpenCV 4.5 and later uses Apache-2.0 for the main project; audit the selected modules, third-party notices and enabled components. [vcpkg port](https://github.com/microsoft/vcpkg/blob/37bb045f3c7a747d3e5d1c13b6fe6a0aec4b5d00/ports/opencv4/vcpkg.json) · [OpenCV license](https://github.com/opencv/opencv/blob/4.x/LICENSE)

Run a small vcpkg prototype on the existing supported macOS, Linux and Windows configurations. Measure clean dependency build time, installed and shipped binary sizes, runtime memory, and incremental CI cost, and check application and Python-wheel packaging. Qt remains responsible for the image I/O described above. Audit `QImage` and `cv::Mat` conversion for channel order, alpha, color profile, row stride, buffer lifetime and 8/16-bit and float precision. Avoid a silent color or precision conversion.

Compare OpenCV's SSIM map and score against rmgr::ssim using the same inputs, luminance convention, kernel, borders and pooling, with and without map output. Verify the selected `quality` API and the actual mask support before deciding how to meet the normalized masked-window contract. Benchmark both on Apple Silicon and x86 at 1024², 2048² and 4096². The result can justify OpenCV on its broader capabilities while allowing the faster or more suitable SSIM backend to be chosen independently. The earlier 15–27 day estimate does not include delivering a general image-processing suite. Stage 0 must measure and estimate the added dependency and a separately agreed first set of operations.

### Prototype measurements (2026-12-11)

The standalone [SSIM prototype](../../../tools/ssim_prototype/README.md) passes Qt grayscale image data directly to OpenCV and rmgr::ssim. It uses OpenCV 5.1.0 from Homebrew, not the project's pinned vcpkg OpenCV 4 port; rmgr::ssim revision `2ef5a2344ff0c7069d5c532ececd51997cdf4175`; and a Release (`-O3`) build on macOS ARM64. Each call is single-threaded, requests a full float map, and runs in a fresh process. Times are medians of three calls, and memory is median peak process RSS, including the loaded libraries, image data and output map. This measures a prototype, not a MeshLab filter or package-size impact. The fixture is `tests/sample_mesh/gargoyle_small/DSC_0039.JPG`, scaled to a square with Qt and given deterministic ±10-level noise in 8-bit grayscale.

| Image | OpenCV time | rmgr time | OpenCV peak RSS | rmgr peak RSS |
|---|---:|---:|---:|---:|
| 1024² | 22.0 ms | 26.0 ms | 96 MiB | 34 MiB |
| 2048² | 55.3 ms | 104.7 ms | 298 MiB | 52 MiB |
| 4096² | 215.5 ms | 415.7 ms | 1102 MiB | 124 MiB |

**Important dispatch limitation:** the tested rmgr version detects ARM NEON under Linux only, and falls back to its generic implementation on macOS ARM64. Therefore this is not a comparison of both libraries' best optimized implementations. OpenCV's build and dispatch are those of the installed Homebrew binary. Those runs do not establish parallel speed, other CPUs, warm-run behavior, or masked performance.

For the 1024² noisy pair, scores were 0.673437462 (OpenCV) and 0.673477948 (rmgr); full-map mean absolute difference was 0.000212, with maximum 0.1378. Excluding a five-pixel border, mean absolute difference fell to 0.00000284 and maximum to 0.000200. Both gave exactly 1 for the identical pair; for a one-pixel shift their scores were 0.961945526 and 0.961943507. The border effect matters: rmgr duplicates edge samples while OpenCV uses its Gaussian blur default border. Similarity here means agreement between implementations, not independent proof of accuracy or perceptual quality. Neither implementation was tested with weighted masks, high-bit-depth input, or color. Compare against an independent reference and specify border and mask semantics before selecting a backend.

### Pinned vcpkg OpenCV 4.12 measurements (2026-12-11)

Repeated the experiment above with the project's pinned vcpkg baseline `37bb045` and `opencv4[core,quality]:arm64-osx@4.12.0#9` in an isolated installation. The port also enables `contrib` and `calib3d`; default features were disabled. OpenCV is statically linked, built Release with `-O3`, as is the prototype. Both implementations ran in the same executable, on the same machine and fixtures, with a single thread and full map. Each figure is the median of three fresh processes. Peak RSS includes the process, Qt, both linked implementations and image buffers; it is not incremental algorithm allocation.

| Image | OpenCV 4.12 time | rmgr time | OpenCV 4.12 peak RSS | rmgr peak RSS |
|---|---:|---:|---:|---:|
| 1024² | 17.4 ms | 26.5 ms | 91 MiB | 31 MiB |
| 2048² | 68.7 ms | 103.8 ms | 293 MiB | 49 MiB |
| 4096² | 315.2 ms | 423.8 ms | 1098 MiB | 121 MiB |

For the 1024² noisy pair, both versions of OpenCV produced the same scores and reported map-difference statistics at the prototype's printed precision: OpenCV 0.673437462, rmgr 0.673477948; whole-map mean absolute difference 0.000211871 and maximum 0.137807; five-pixel-border-excluded mean 0.000002843 and maximum 0.000200. Both score 1 for identical images; the shifted pair scores 0.961945526 and 0.961943507. These observations do not constitute a byte-for-byte map comparison or an independent accuracy validation. The generic rmgr macOS ARM dispatch caveat, edge handling differences and absent mask, float-input and multithread checks still apply. OpenCV 4.12 and 5.1 were different builds (static vcpkg versus dynamic Homebrew), so their timings do not isolate the effect of version.

The isolated installation took 3.3 minutes to build Debug and Release with six build jobs on this machine, and occupied approximately 420 MiB for all installed packages. This is not a measurement of added deployed app size or CI time. The executable used the installed static libraries; no OpenCV dependency was added to the MeshLab build. See the [prototype instructions](../../../tools/ssim_prototype/README.md).

OpenCV's `quality` module does not include LPIPS among its metrics. OpenCV has a separate DNN inference module, but supporting LPIPS would still require an appropriate network, pretrained weights, preprocessing, feature comparison and validation against a reference implementation. The [original LPIPS implementation](https://github.com/richzhang/PerceptualSimilarity) uses PyTorch; its model and weights, deployment, license, memory and runtime would need separate evaluation. See the [OpenCV quality module](https://github.com/opencv/opencv_contrib/tree/4.x/modules/quality).

### SSIM implementation evaluation

[rmgr::ssim](https://github.com/romigrou/ssim) is a candidate SSIM implementation to evaluate alongside OpenCV. Its optional full-resolution map and SIMD and OpenMP paths match the intended interactive and batch workflows. Upstream publishes its own throughput figures on an older x86 laptop and an ARM Cortex-A53; those numbers establish neither performance on MeshLab's supported machines nor a comparison with a modern build. Its documentation describes an 8-bit grayscale API, so quantify any luminance quantization against a floating-point reference and do not silently reduce high-bit-depth images. The README does not document support for weighted masked windows. Check the actual API and source before choosing an adaptation.

Keep the mask requirement explicit. Pooling a full-image SSIM map only at valid centers can still let excluded neighbors affect each window. Either use a compatible optimized weighted implementation, extend the library with documented masked normalized convolution and tests, or expose a distinct full-window mode and a correct masked mode. Establish an unmasked fast path and a weighted masked path without forcing 8-bit conversion of float inputs. Do not equate center-only masking with normalized masked SSIM.

Prototype and benchmark in Release on Apple Silicon and x86 with the map enabled, at 1024², 2048² and 4096². Report wall time, peak memory, thread count, runtime SIMD path, and error against a double-precision reference for unmasked and masked cases. Include flat images, extreme contrast, small neighborhoods and mask edges. Compare an optimized CPU reference and the selected OpenMP/threading setup before promising a speedup. The candidate's zlib notice and any source patches belong in the repository's third-party records if adopted.

## User workflow

The initial workflow should let the user choose two sources, a metric, masks and the relevant settings, then preview reference, test and difference at the same zoom. The result view exposes the numerical report and supports synchronized zoom and pan, split view and toggling. The map can be saved as float data, a colorized image and a report. A raster result can be added to the document where that integrates cleanly with undo and project saving. Metrics run without a GUI through the same calculation path.

A mesh filter is not assumed to be the final UI. If this becomes a filter, propose a name and category through [Vocabulary](../vocabulary.md), and specify raster input/output and result lifetime in the descriptor and undo framework. Do not attach the result to an arbitrary mesh solely to fit an existing domain.

## Implementation stages and estimates

Estimates are engineering days for one developer familiar with MeshLab, including integration and targeted tests. They are planning judgments made before the prototype measurements and initial implementation above. Ranges include ordinary debugging and review, not extended cross-platform packaging delays.

| Stage | Deliverable | Estimate | Main uncertainty |
| --- | --- | ---: | --- |
| 0 | Audit Qt image, raster, texture, undo and Python paths and metric libraries, choose an input/output design, prototype one image pair and shared PFM export | 2–4 days | Whether current raster storage and filter contracts can carry the result cleanly |
| 1 | Raster and texture selection, CPU absolute difference, MAE, MSE, RMSE and PSNR, mask policies, reports, shared Snapshot PFM writer and Qt preview export, synchronized inspection and script entry point | 6–10 days | Cross-layer texture selection, UV masks, UI, result ownership, persistence and cancellation |
| 2 | Integrate and benchmark optimized SSIM with correct mask semantics, ΔE2000, reference cross-checks and maps | 4–7 days | Color management and neighborhood boundaries |
| 3 | LDR-FLIP backend and visual/report integration | 3–6 days | Upstream API, mask semantics and build integration |
| 4 | MS-SSIM, PFM reader and float depth/normal comparison | 4–8 days | Multiscale masks and reusable PFM input |
| 5 | HDR-FLIP with HDR float inputs and exposure map | 4–8 days | Deployed Qt HDR format support, float storage and HDR color conventions |

Stages 0–3 total **15–27 days**. Stages 4–5 add **8–16 days**. Reusing an existing image-selection or result UI may shorten stage 1. Supporting arbitrary float raster planes, full project persistence, or a new raster-aware filter domain could enlarge stage 0–1 once audited. LPIPS is excluded from the estimate until an inference backend is chosen. Parallelize CPU calculations only after profiling, and test large images for memory use before choosing a storage strategy.

## Verification

- Exact synthetic cases for identical images, a one-pixel error, constant offset, known MSE/PSNR, channel order, alpha and a single masked pixel. Check infinity and JSON serialization.
- Published CIEDE2000 test vectors and a separate color conversion reference. Compare SSIM maps and pooled scores against a pinned reference with the same range, window and border policy.
- FLIP reference vectors and generated maps, including recorded pixels-per-degree settings. Exercise each explicitly supported mask policy.
- Masks with unequal silhouettes, holes, image edges and insufficient neighborhood support. Ensure excluded pixels do not enter reported reductions under the stated policy.
- Compare unsaved in-memory textures on one and two mesh layers, different slots and texture/file and texture/raster pairs. Exercise shared and changed UV layouts, per-wedge coordinates, coverage masks, seams and gutter pixels.
- Compare the shared PFM writer byte-for-byte with existing Snapshot output. Exercise PFM input for grayscale and RGB, row order, endian and scale, malformed headers, truncation and non-finite values.
- Snapshot color, depth, normals and mask at the same fitted camera, including invalid/background values, size mismatch and unequal camera metadata.
- GUI and script paths agree on numerical outputs; cancellation and errors leave no partial document result. Exercise undo, save/reload and output export according to the chosen integration.
- Measure runtime and peak memory at 1024², 2048² and 4096² on a named Release build, reporting metric, mask and hardware. Compare original and decoded inputs to catch unintended quantization.

## Decisions for review

1. Should results be owned by a comparison view, a document raster, or a mesh texture asset? Which combinations should be available for export and project persistence?
2. Which mask policy should be selected initially, and should union include an explicit silhouette-only result?
3. Which direct image operations should be included with OpenCV, and should they be available for both raster and texture inputs?
4. Is the proposed CPU-first sequence appropriate, with HDR and LPIPS following the initial LDR tools?
5. Which benchmarks and representative texture, photo and snapshot pairs should set acceptance criteria?
