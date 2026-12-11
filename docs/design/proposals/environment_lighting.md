# Environment Lighting

Image-based lighting for the PBR fill material: a high-dynamic-range environment map lights
the surface and can be shown behind it, and the PBR material becomes a real
metallic-roughness model. It also adds a per-user asset folder and a download catalogue,
which other proposals that need downloaded files can share. **Stages 1 and 2 implemented
(2026-11-30)**: the asset folders, the registry, the five shipped maps, the environment
background, and the PBR material lit by the map, as described in [Rendering](../rendering.md);
the departures from this plan are listed in §7. Stage 3 (downloads) is not implemented.
When this was written MeshLab had no network code; `Qt6::Network` has since been linked
for the update check (`src/ui/updatecheck.cpp`), and stage 1 added the per-user asset
folder (`AppDataLocation`).

See also: [Rendering](../rendering.md) · [USD Support §6](usd_support.md) (the material
model this shading reads) · [Preferences](../preferences.md)

## 1. Decisions taken (2026-11-30)

- **The PBR material is replaced, not supplemented.** It becomes metallic-roughness
  shading with GGX highlights, lit by the environment. The current Blinn-Phong mode does
  not survive as a third material. Every existing PBR view changes look. The USD proposal
  left this open ("it will also decide what the current mode becomes"); this settles it.
- **The environment is fixed to the scene.** It turns with the model, so reflections
  slide across the surface as the trackball rotates it. A camera-fixed option may come
  later; nothing here precludes it.
- **The environment is not part of a project.** A `.mlp` or a glTF does not carry the map.
  The render settings name it by id (§4), as they name a color map.
- **Shipped maps include the academic classics where the licence allows**: Debevec's
  Uffizi probe and its siblings (§3.2).

## 2. Maps: format and conversion

**Input is an equirectangular (latitude-longitude) `.hdr` file.** That is how HDRIs are
distributed (Poly Haven, ambientCG, photographic tools), so it is what users have. A
cubemap is the GPU-side representation and is never asked of the user. Reading needs no
new dependency: stb_image (already compiled once, `src/core/stbimageimpl.cpp`) reads
Radiance `.hdr` through `stbi_loadf`.

- **Angular maps** (Debevec's light-probe format) are converted to equirectangular on
  load. The mapping is a few lines in the same loader, so probes only offered in that form
  still work.
- **`.exr`** would need tinyexr (BSD-3, in vcpkg). Left out until a user asks; the
  registry reports an `.exr` it cannot read like any other invalid file.

## 3. Where maps come from

Three sources, one registry. The registry is modeled on `ColorMapRegistry`
(`src/render/colormap.cpp`): shipped entries first, then the folders, invalid files
reported and skipped, never fatal.

### 3.1 Shipped, CC0

Five Poly Haven maps at 1k (1024×512), 1.2–1.7 MB each, 7.3 MB in total:

| Kind | Use |
|---|---|
| Neutral studio, soft boxes | **the default**: even light, no color cast |
| Overcast outdoor | soft, nearly directional; good for scans |
| Sunny outdoor | hard light, warm and cool tones |
| Interior with windows | mixed light |
| High-contrast studio | shiny and metallic surfaces |

1k is enough for lighting: irradiance needs about 32 px, and the glossy levels are blurred
anyway. As a sharp background it looks soft, which is accepted: the background is context.
The particular maps are chosen at implementation time and recorded in the catalogue (§3.4),
with source URL, author and licence.

They are installed **next to the application**, not compiled into it: `<app>/environments/`
(on macOS the bundle's `Contents/Resources/environments/`). That keeps the executable small
and puts the shipped maps beside the user's in the same file form. How each packaging
step (macOS bundle, AppImage, Windows installer, the Python wheel) copies the folder is
part of stage 1.

### 3.2 The Debevec light probes: downloaded, not shipped

The Light Probe Image Gallery (pauldebevec.com/Probes, page dated 2004) carries no
licence, only *"Images Copyright © 1998, 1999 Paul Debevec. If you'd like to use them,
let us know!"*. That is not permission to redistribute them in a GPL repository or
package. So:

- **Download on demand.** The catalogue lists the probes with URL, checksum and that
  copyright line. The user picks one, sees the line and confirms, and MeshLab fetches it
  from Debevec's site into the user folder. MeshLab never redistributes the files.
- **Ask him for permission.** A written yes moves them into §3.1, with
  the permission recorded in the catalogue entry.

Only the probes made from two mirrored-ball images are offered: Uffizi Gallery (1500², the
gallery gives 500:1 dynamic range), Grace Cathedral (1000², 200,000:1), St. Peter's Basilica
(1500², 200,000:1), Galileo's Tomb (1000², 7000:1), Eucalyptus Grove (900², 5000:1). The
single-image probes (Kitchen, Breezeway, Campus, Beach) show the photographer and sample
the back poorly. A latitude-longitude `.hdr` exists at least for Uffizi
(`new/uffizi_probe_latlong.hdr`); the others are read from their angular maps (§2).

### 3.3 The user folder

MeshLab gets **one per-user asset folder**, shared by every feature that needs files
downloaded or added by the user, rather than a folder per feature:
`QStandardPaths::AppDataLocation`.

| Platform | Path |
|---|---|
| macOS | `~/Library/Application Support/MeshLab/MeshLab/` |
| Linux | `~/.local/share/MeshLab/MeshLab/` |
| Windows | `%APPDATA%\MeshLab\MeshLab\` |

(Qt appends the organization and the application name, both `MeshLab`.)

This is the platform-correct equivalent of a `~/.meshlab`. Inside it, one subfolder per
kind of asset: `environments/` now, others (sample models, for instance) as their proposals
need them. It is not the cache location, which macOS may clear: a map the user added has to
stay. The panel has a **Show folder** button, so nobody needs the path. `MESHLAB2_ASSET_DIR`
overrides the root, for tests and portable installs.

**Adding a map**: *Add environment…* copies the chosen file into
`<asset dir>/environments/`, so it stays available after the original moves.
Dropping a file into the folder by hand works too; it is listed from the next start.

### 3.4 The asset catalogue

A JSON file per kind of asset, shipped with the application beside the files it lists (`environments/environments.json`),
listing what MeshLab knows about. Both the shipped and the downloadable maps are in it:

```json
{ "id": "uffizi", "name": "Uffizi Gallery, Florence",
  "url": "https://www.pauldebevec.com/Probes/new/uffizi_probe_latlong.hdr",
  "sha256": "…", "bytes": …,
  "mapping": "equirectangular",
  "licence": "© 1998 Paul Debevec, used on request (not redistributed)",
  "attribution": "Paul Debevec, Light Probe Image Gallery",
  "shipped": false }
```

One small download module, outside the rendering code, uses it: fetch with
`QNetworkAccessManager`, verify the checksum, write to a temporary name and rename into the
asset folder. **The download starts only on the user's click**, after the licence is
shown. Offline, the panel lists only what is present. Another proposal that needs
downloads adds a catalogue file and reuses the module unchanged.

Downloading is new to MeshLab:
- `Qt6::Network` becomes a dependency of the application, not of `MeshLab2Core`, so the
  Python wheel does not take it.
- Each package needs Qt's TLS backend: SecureTransport on macOS, Schannel on Windows,
  OpenSSL on Linux, which the AppImage has to bundle or find.

The [Usage Statistics](usage_statistics.md) proposal would add network code too; whichever
lands first sets the TLS packaging the other reuses.

## 4. Settings

In `GlobalRenderSettings`, beside the background colors: one environment for the whole
scene, like the background.

| Field | JSON key | Default |
|---|---|---|
| `sceneBackground` | `scene_background` | `Gradient` / `Environment` / `EnvironmentBlurred` (stage 1) |
| `environmentId` | `environment` | `studio_small_09` (stage 1) |
| `environmentOrientation` | `environment_orientation` | identity (a quaternion `[w, x, y, z]`, set by the light drag; was a yaw in degrees in stage 1) |
| `environmentExposure` | `environment_exposure` | 0 (stops; stage 1) |
| `environmentIntensity` | `environment_intensity` | 1 (stage 2) |
| `headlightIntensity` | `headlight_intensity` | 0 under PBR (§6; stage 2) |

The JSON field-count constants move with them, as the tests pin. A stored id that is not
present on load falls back to the default map, and the panel shows the map drawn. The
`render_snapshot` JSON accepts the same keys, so a script can name a map.

## 5. Preprocessing

Each map is processed once, on a worker thread, when it is first selected. The result is
cached on disk under the content hash, in the cache location (rebuildable, so macOS may
clear it):

1. **Diffuse irradiance as 9 spherical-harmonic coefficients** (bands 0–2), convolved with
   the clamped cosine. That is 9 `vec4` added to the uniform block, with no texture.
   vcglib already has `vcg::math::SphericalHarmonics`
   (`vcglib/vcg/math/spherical_harmonics.h`). Its `Project(functor, n)` takes a functor
   over (θ, φ), so a bilinear lookup into the equirectangular image is enough to use it.
   Its normalization is checked against a constant map before use. Whatever it lacks is
   added there (the cosine convolution is three constants).
2. **A pre-filtered specular cubemap**: RGBA16F, 128 px per face, one mip level per
   roughness from 0 to 1 (GGX importance sampling, "split-sum"). That is about 130k texels;
   the estimate of 0.1–0.3 s with TBB is not measured.
   This is rendering-specific image processing, not geometry, so it lives in
   `src/render/` as a function with no Qt or GPU dependency, not in vcglib.
3. **The background**: the original equirectangular image, uploaded as RGBA16F and sampled
   directly by the background shader. The blurred background mode samples a mip of the
   specular cubemap instead.

The second half of the split-sum, the BRDF integration table, is replaced by the published
analytic fit (Karis, "Physically Based Shading on Mobile", 2014): a few shader lines, no
lookup texture. Upload is plain QRhi: a `QRhiTexture::CubeMap` with one
`QRhiTextureUploadEntry` per face and mip level, with no render-to-cubemap pass.

While a map is being processed, the previous one stays in use; the first frame after
startup uses a flat gray irradiance.

## 6. Shading

**The PBR material** (`fill_smooth.frag` and its flat variant):
- **Inputs**: base color, roughness, metallic, occlusion and normal, from the material
  slot (`MeshIOMaterialSlot`: `metallicFactor` and `metallicTexture` are already kept but
  not yet drawn), with the panel's existing overrides.
- **Model**: Lambert diffuse from the SH irradiance, plus specular from the pre-filtered
  cubemap at the roughness's mip level. The two are weighted by Schlick Fresnel and the
  analytic BRDF fit, with F0 = mix(0.04, baseColor, metallic).
- **Occlusion** multiplies the diffuse term, and the specular term through the usual
  specular-occlusion approximation.
- **The headlight stays** as an optional extra directional light (GGX), with its own
  intensity: off by default under PBR, there to bring out a detail.
- **Environment vectors**: normal and reflection vectors go from view space to the
  scene's frame through the inverse of the view rotation, then through the
  environment's rotation. That is what fixes the environment to the scene.

**Tone mapping and exposure** are applied at the end of the PBR fill and the environment
background: an exposure multiply, then a fixed curve (ACES fit). The frame stays an 8-bit
swapchain, so no HDR render target or extra pass is needed. Transparency (`fillOpacity`)
blends the tone-mapped values, which is acceptable for its purpose.

**Not changed:**
- **Plain material.** It could later take the SH irradiance as an "ambient from
  environment" option, at almost no cost.
- **UV view.**
- **Points.** A point layer with a PBR fill keeps drawing with the plain path, as today.
- **Radiance scaling** keeps scaling the lighting term on the plain material. Whether to
  offer it on the new PBR model is left open.
- **Emissive and alpha-cutoff.** The slot keeps them; drawing them is a later step and not
  required by this proposal.

## 7. Stages

1. **Asset folder, registry, shipped maps.**
   - `AppDataLocation` root, `EnvironmentRegistry`, `.hdr` and angular-map loading.
   - The five CC0 maps and their packaging on every platform.
   - The panel's map list, *Add environment…* and *Show folder*.
   - Environment background modes with exposure and tone mapping. The fill stays as
     today.
2. **Preprocessing and the new PBR**: SH and the pre-filtered cubemap with their cache;
   the shader change; metallic read from the slot; headlight intensity.
3. **Catalogue and downloads**: `Qt6::Network`, the download module, the Debevec
   entries, TLS packaging.

Each stage ships on its own. Stage 3 is independent of stage 2.

**Stage 2 as built (2026-11-30)**, where it differs from the plan above:
- No disk cache: computing a shipped map's lighting takes 22 ms (Release build, the maintainer's Mac), so it
  is computed on first use and kept in memory for the session, shared by every view.
- The diffuse projection is written out (a sum over the map's texels with their solid
  angles) rather than through vcglib's `SphericalHarmonics::Project`, which samples a
  functor at random and leaves the basis order and constants to match by hand; the
  shader's evaluation and the projection share one basis function, `shIrradianceBasis`.
- The pre-filtered levels are computed in `environmentmap.cpp` beside the loader, not in a
  separate file.
- Exposure is one setting, `environmentExposure`, for the background and the material.
- Metallic is drawn from a texture only when it shares the roughness image (glTF); a
  separate metallic image (USD) contributes its factor alone. The panel has no metallic
  control.
- The glTF importer keeps only materials with a base-color texture (its slots are indexed by
  base-color image), so an untextured glTF material, its metallic and roughness included,
  is not drawn. That is the importer's model, not this stage's, and is left as it is.
- Without any map (the Python wheel) the material is lit by a gray of radiance 0.5 and the
  headlight at least 1.
- Radiance scaling stays a plain-material option; the back-lighting modes do not apply to
  PBR, whose normal is turned towards the viewer.

**Stage 1 as built (2026-11-30)**, where it differs from the plan above:
- The catalogue sits beside the maps it lists (`environments/environments.json`), and for now
  only names and credits the shipped maps; downloads (stage 3) will add entries to it.
- The blurred background samples a mip of the equirectangular texture, about 32 texels around
  the horizon, not the pre-filtered cubemap, which does not exist until stage 2.
- An orthographic view draws its backdrop as a perspective view with the trackball's field
  of view: parallel rays would show one color of the environment.
- A missing id is not logged; the panel shows the map drawn in its place.
- Maps dropped into the user folder by hand are listed from the next start, not on the fly.
- The Python wheel ships no maps (the shipped folder is beside the MeshLab executable), so
  `render_snapshot` there draws the gradient unless the user folder has a map.
- Packaging: the macOS bundle carries the maps in `Contents/Resources/environments`
  (CMake `MACOSX_PACKAGE_LOCATION`); elsewhere a post-build step copies them beside the
  executable, and the AppImage script and the Windows portable workflow copy that folder.
  Neither of the last two has been run with the change.

## 8. Verification

**Unit tests** (offscreen, ctest):
- A constant environment gives constant irradiance and the same value at every
  pre-filtered mip.
- A single bright texel gives the expected clamped-cosine lobe in irradiance.
- The angular-map conversion maps known directions to the right pixels.
- **Registry tests**, mirroring the color-map ones: shipped maps found, the user folder
  searched, an invalid file reported and skipped, a missing id falling back to the
  default.
- **Catalogue tests**: a checksum mismatch is rejected and leaves no file behind; tested
  against a local file URL, no network.

**Render probes** (`tests/render_probes/`, real GPU):
- **White furnace**: a white, fully rough, non-metallic sphere under a uniform white
  environment renders at the environment's brightness after the same tone mapping. A
  metallic sphere passes too.
- **Rotation**: turning the trackball moves the reflection by the expected angle; turning
  the environment by 180° flips the lit side.

**Not testable headlessly:** whether it looks right. Each shipped map is checked by eye on
a scan and a metallic sphere, from a montage.

## 9. Open questions

- Radiance scaling on the new PBR model (§6).
- Whether *Add environment…* should also accept a downloaded `.zip` from Poly Haven, or
  only the `.hdr` inside it.
- Debevec's answer (§3.2).
