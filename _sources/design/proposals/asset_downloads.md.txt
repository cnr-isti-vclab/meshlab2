# Asset Downloads

Stage 3 of [Environment Lighting](../history/environment_lighting.md): a catalogue of assets
MeshLab knows about but does not ship, and one small module that downloads them into the
per-user asset folder on the user's click. Environment maps are the first client -- Paul
Debevec's light probes, whose copyright allows no redistribution -- and other proposals that
need downloaded files reuse it ([Neural Network Inference](neural_inference.md) for its
weights). Stages 1 and 2 of Environment Lighting shipped on 2026-11-30 (the asset folder, the
registry, five shipped maps, the PBR material lit by them) and are described in
[Rendering](../rendering.md); this is the part that was not implemented, split out on
2026-12-11.

**Status: not implemented.** Since the plan was written, `Qt6::Network` has been linked into
the application for the update check (`src/ui/updatecheck.cpp`), which fetches over HTTPS, so
the TLS packaging the plan worried about is in place on every platform the update check runs on.
The catalogue file exists (`environments/environments.json`) and for now only names and credits
the shipped maps.

See also: [Environment Lighting §3.3](../history/environment_lighting.md#33-the-user-folder)
(the asset folder), [Rendering](../rendering.md).

## 1. The Debevec light probes: downloaded, not shipped

The Light Probe Image Gallery (pauldebevec.com/Probes, page dated 2004) carries no
licence, only *"Images Copyright © 1998, 1999 Paul Debevec. If you'd like to use them,
let us know!"*. That is not permission to redistribute them in a GPL repository or
package. So:

- **Download on demand.** The catalogue lists the probes with URL, checksum and that
  copyright line. The user picks one, sees the line and confirms, and MeshLab fetches it
  from Debevec's site into the user folder. MeshLab never redistributes the files.
- **Ask him for permission.** A written yes moves them among the shipped maps ([Environment Lighting §3.1](../history/environment_lighting.md#31-shipped-cc0)), with
  the permission recorded in the catalogue entry.

Only the probes made from two mirrored-ball images are offered: Uffizi Gallery (1500², the
gallery gives 500:1 dynamic range), Grace Cathedral (1000², 200,000:1), St. Peter's Basilica
(1500², 200,000:1), Galileo's Tomb (1000², 7000:1), Eucalyptus Grove (900², 5000:1). The
single-image probes (Kitchen, Breezeway, Campus, Beach) show the photographer and sample
the back poorly. A latitude-longitude `.hdr` exists at least for Uffizi
(`new/uffizi_probe_latlong.hdr`); the others are read from their angular maps, which the registry already reads.

## 2. The asset catalogue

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

## 3. Stage 3 as planned

**Catalogue and downloads**: the download module, the Debevec entries in the catalogue, and
their tests: a checksum mismatch is rejected and leaves no file behind, tested against a local
file URL, with no network.

## 4. Left from stages 1 and 2

- The **white-furnace and rotation render probes** of the plan's verification: the furnace
  numbers in [Rendering](../rendering.md#the-pbr-material) were measured, but no probe in
  `tests/render_probes/` keeps them.
- The AppImage script and the Windows portable workflow copy the shipped maps, and neither had
  been run with that change when it landed.

## 5. Open questions

- Radiance scaling on the new PBR model (§6).
- Whether *Add environment…* should also accept a downloaded `.zip` from Poly Haven, or
  only the `.hdr` inside it.
- Debevec's answer (§1).
