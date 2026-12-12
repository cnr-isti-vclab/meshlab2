# Scene I/O

What is left of reading and writing files that hold several layers. The interface itself
(`MeshIOPlugin::holdsScenes`, `loadScene`, `savesScenes`, `saveScene`) and the two document
operations (*Import Layers*, *Export Visible Layers*) shipped with USD on 2026-11-28 and are
described in [Data Model](../data_model.md#materials-and-usd); the design that led to them is
[USD Support §5](../history/usd_support.md#5-stage-2-scenes). This proposal gathers the open
items that record left, split out of it on 2026-12-11.

**Status: not implemented; nothing here is approved.** Measured on 2026-12-11.

See also: [Data Model](../data_model.md) (layers, frames, the document origin),
[History: Project Persistence](../history/project_persistence.md) (the stored state a layer's
file is compared against), [Load Options](load_options.md) (stage 3, one file giving several
layers).

## 1. Where scene I/O stands

| Format | Import as layers | Export visible layers |
|---|---|---|
| USD (`io_usd`) | yes | yes, the only writer |
| glTF / GLB (`io_gltf`) | yes | no: *Save* bakes every node into one mesh |
| FBX (`io_fbx`, ufbx) | yes | no: writing FBX needs Autodesk's SDK |
| PTX (`io_vcg`) | yes, one layer per scan | no |
| E57 (`io_e57`) | no: *Open* merges every scan | no |
| 3MF (`io_3mf`) | yes, one layer per build item (2026-12-12) | yes |

## 2. Open items

1. **Where an imported layer comes from.** A layer imported from a scene has no file of its
   own: it cannot be reloaded, and *Save* asks for a new file. It could record the scene file
   and its prim or node (as `package.usdz[entry]` names a texture inside a package), so that
   *Reload* reads that object again and the stored-state mark knows the layer still holds it.
   That needs provenance below the file level in `MeshEntry`, in the stored-state record and in
   the project. USD Support deferred it until more than one format imported scenes; four do now.
2. **The frame a layer came from.** A Z-up USD stage read as it is comes back declared Y-up,
   since the writer declares the view's up axis for the whole stage. Recording the frame per
   layer belongs with item 1.
3. **glTF scene export**: named nodes with their transforms, the first writer after USD, since
   glTF shares USD's material model.
4. **E57 as layers**: one point-cloud layer per E57 scan with its pose (and the images it
   carries as rasters). 3MF, the other half of this item, shipped on 2026-12-12.
5. **Cameras.** Left out of scene I/O both ways (2026-11-28): a camera with no image is not a
   raster, and its place is the annotations framework to come.

USD leftovers, small:

6. **Prim `purpose`.** The plan read only `default` and `render` prims and skipped `proxy` and
   `guide`; the importer reads them all.
7. **`usdchecker` in the tests.** The 30 OpenUSD validators were run once, by hand, on
   2026-11-27; a test that runs `usdchecker` on what the round-trip tests write, when it is
   installed, would keep that true.
8. **Viewers.** Quick Look and Blender have not opened a `.usdz` MeshLab wrote.

Known limits, not tasks unless someone needs them: a branching polyline (a vertex of degree 3
or more) comes back with that vertex once per chain; the winding of a mirrored layer matrix is
left to the matrix, where the flattened import reverses it.
