# Neural Network Inference

**Status: proposal, 2026-12-11. Nothing implemented.** It covers one inference engine and one
model store for the filters that need a trained network. Three uses are known: the LPIPS
perceptual metric (first client), texture super-resolution, and possibly learned inpainting.
**Network weights are never shipped with MeshLab.** They are downloaded on demand, after the
user has seen what they are and under which licence.

See also: [Image Comparison](image_comparison.md) (LPIPS as a later backend),
[Environment Lighting §3.3](../history/environment_lighting.md#33-the-user-folder) and [Asset Downloads](asset_downloads.md) (the asset folder and
the download catalogue this reuses), [Third-Party Code](../third_party.md).

## 1. The clients

| Client | Network | Size | Compute | What it needs from the engine |
|---|---|---|---|---|
| **LPIPS** (image comparison) | AlexNet features and five learned 1×1 layers, Zhang et al. 2018 | ≈10 MB | light: one forward pass per image pair | fp32 numbers that match the PyTorch reference; a per-pixel map |
| **Texture super-resolution** | Real-ESRGAN x4plus (RRDBNet) | ≈17 MB | heavy: a 4096² texture at ×4 is 256 tiles of 256², with overlap | a GPU path, tiling, progress and cancel between tiles |
| **Learned inpainting** (not requested yet) | LaMa (Fourier convolutions) | ≈200 MB | moderate, but large activations | FFT or DFT operators, which not every engine supports |

The super-resolution analysis is from a session of 2026-09-13/14 that was never written down.
It recommended Real-ESRGAN on ncnn with Vulkan, as the upscalers in common use do, behind an
interface that compiles out, after a first spike that ran the prebuilt `realesrgan-ncnn-vulkan`
tool. It flagged the undo cost of upscaled textures (a 16K RGBA image is 1 GB per snapshot) as the
open question on the MeshLab side. That question belongs to the super-resolution filter's own
proposal, not to this one.

## 2. The engine

Measured from the vcpkg ports in this checkout:

| Engine | Port, licence | Dependencies it adds | GPU on macOS | Model format |
|---|---|---|---|---|
| **OpenCV `dnn`** | `opencv4` 4.12, Apache-2.0: **already a dependency** (image comparison, `default-features: false`) | the `dnn` feature: `protobuf`, `flatbuffers` | no | ONNX, read directly |
| **ncnn** | `ncnn` 20260526, BSD-3-Clause | none on the CPU; `vulkan` feature: `glslang`, `vulkan` (MoltenVK on macOS) | **yes**, Vulkan through MoltenVK | its own `.param`/`.bin`, converted from ONNX or PyTorch with `pnnx` |
| **ONNX Runtime** | `onnxruntime` 1.23.2, MIT | `abseil`, `protobuf`, `onnx`, `flatbuffers`, `boost-config`, `boost-mp11`, `wil` | **no**: the port's features are `cuda`, `tensorrt`, `openvino`, `kleidiai`, `framework`, and none is Core ML | ONNX, read directly |
| libtorch | `libtorch` | hundreds of MB | — | rejected for size |

Each engine is the best fit for one client:

- **For LPIPS the engine barely matters**, and OpenCV `dnn` costs least. It is already linked, and
  turning on one feature adds protobuf. It reads the ONNX file as published.
- **Super-resolution wants a GPU**, and among these ports only ncnn has one on macOS. ONNX
  Runtime would be CPU-only there, and so would OpenCV `dnn`.
- **ncnn's own format** means converting every model, and so hosting the converted files
  ourselves. That is only possible where the model's licence allows redistribution (§4).

**Recommendation: no engine abstraction up front.** LPIPS goes on OpenCV `dnn`, inside the image
comparison plugin, with nothing shared beyond the model store (§3). When super-resolution is
approved, its proposal measures ncnn with Vulkan against OpenCV `dnn` on the CPU for a real
texture. Only if it then takes a second engine does a small shared interface appear: load a
model, run a tiled forward pass, report progress, cancel. Two engines would be a measured
choice, not a framework built in advance. If ncnn wins and also reads LPIPS correctly, LPIPS
moves to it, and the `dnn` feature is dropped again.

## 3. The model store

**The model store reuses the asset machinery that Environment Lighting designed** rather than
inventing its own. `AssetFolders` (`src/core/assetfolders.h`) was written "for environment maps,
and later other downloadable files". Its stage 3, the catalogue and download module, is designed
but not built, and the model store would be its second client:

- **Folder:** `AssetFolders::userDir("models")`, under the per-user application data folder (not
  the cache location, which macOS may clear), with `MESHLAB2_ASSET_DIR` for tests.
- **Catalogue:** `models/models.json`, shipped with the application, one entry per model:

  ```json
  { "id": "lpips-alex-v0.1", "name": "LPIPS (AlexNet), v0.1",
    "url": "https://huggingface.co/<repo>/resolve/<commit>/lpips_alex.onnx",
    "sha256": "…", "bytes": …,
    "licence": "BSD-2-Clause (LPIPS layers); AlexNet weights: see note",
    "licenceNote": "…", "attribution": "Zhang et al. 2018",
    "engine": "opencv-dnn", "inputs": "…" }
  ```

- **Pinning:** a Hugging Face URL names a commit (`/resolve/<commit>/<file>`), never a branch, and
  the file is checked against the recorded `sha256` before use. A model that changes upstream fails
  its check instead of silently changing results. Updating a model is a reviewed edit to the
  catalogue.
- **Consent, once per model:** the first time a filter needs a model, the dialog shows its name,
  size, source and licence, with *Download* and *Cancel*. Nothing downloads without that click,
  as the Environment Lighting design already requires.
- **Offline and CI:** a filter whose model is absent refuses with a message naming the model and how
  to get it. That is the contract the smoke tier already accepts, so the filter would go into its
  `expectedRefusals()` table, as Structuring did. Behavioural tests skip when the model is absent,
  like the dataset tests.
- **Python:** the asset design keeps `Qt6::Network` out of `MeshLab2Core`, so the wheel has no
  download module. pymeshlab2 reads the same folder and catalogue. `pymeshlab2.fetch_model(id)` uses
  Python's own `urllib` with the same checksum, and a filter called before the fetch refuses as
  above. Scripts never download implicitly.
- **Hosting:** an upstream Hugging Face repository at a pinned commit, where one publishes the file
  the engine reads. Otherwise a repository of ours, for files we convert (an ONNX export of LPIPS,
  ncnn conversions), which is allowed only if the model's licence allows redistribution.

Building this is Environment Lighting's stage 3, plus a `models` catalogue. Whichever lands first
sets the TLS packaging the other reuses, as that proposal already notes for Usage Statistics.

## 4. Licences, per model

Not bundling makes the licence the user's informed choice rather than our redistribution. But it
does not remove the question where *we* host a converted file. Each catalogue entry records its
licence, checked against the source, before it is added:

| Model | Code licence | Weights | Open |
|---|---|---|---|
| LPIPS | BSD-2-Clause (richzhang/PerceptualSimilarity) | the learned layers come from that repository; the AlexNet backbone is torchvision's ImageNet-trained AlexNet | the backbone's terms: torchvision's code is BSD-3-Clause, and the weights inherit the ImageNet question. Check before we host an export |
| Real-ESRGAN | BSD-3-Clause (xinntao/Real-ESRGAN) | released with the repository | confirm the weights' terms and any training-data caveat |
| LaMa | Apache-2.0 (advimman/lama) | released with the repository | confirm, if inpainting is ever proposed |

These rows are from memory and are to be verified against each repository before any entry is
written. None is a measurement.

## 5. Stages

| Stage | What | Gate |
|---|---|---|
| 1 | The asset catalogue and download module (Environment Lighting stage 3), with a `models` catalogue | that proposal's stage 3 approved; TLS packaging decided |
| 2 | LPIPS in `filter_image_comparison` on OpenCV `dnn`: an ONNX export of LPIPS-alex, checked against PyTorch scores on fixed image pairs, then pinned in the catalogue | the AlexNet weights' terms (§4); hosting of the export |
| 3 | Texture super-resolution, in its own proposal: engine measured as in §2, undo cost, tiling | stage 1; a requested feature |

## 6. Open questions

1. **LPIPS hosting:** export the ONNX ourselves (reproducible from the reference code, pinned and
   published by us), or find an existing export on Hugging Face and pin it? The second hosts
   nothing, but trusts someone else's conversion, which stage 2's check against PyTorch would catch.
2. **Download UI:** the consent dialog appears when a filter first needs a model. Should the
   Preferences also get a *Models* page listing what is installed, with sizes and *Remove*?
3. **Engine for super-resolution:** accept that stage 3 may add ncnn beside OpenCV `dnn`, two
   engines for two kinds of workload, or require one engine for everything even at the cost of
   CPU-only upscaling on macOS?
