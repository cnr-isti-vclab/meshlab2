# 3MF I/O

Reads and writes 3MF through the upstream
[3MF Consortium lib3mf](https://github.com/3MFConsortium/lib3mf), obtained from the pinned vcpkg
manifest. No lib3mf source is copied or patched here. The original MeshLab plugin is in
`.reference/meshlab/src/meshlabplugins/io_3mf` for comparison.

- **Open** merges every build item into one layer, item and component transforms baked in.
- **Import Layers** makes a layer of each build item, named by its object, the item's transform
  as the layer matrix (components inside an item are baked), as the original plugin did.
- **Save** writes the layer as one mesh object; **Export Visible Layers** writes one object and
  build item per visible layer, with its name and matrix.

Both ways: geometry, the unit, colors and base color textures (embedded PNG or JPEG, an image
several layers use stored once). 3MF colors triangle corners: vertex colors are written as each
corner's vertex color and read back exactly; corner colors that give a vertex two colors are
read as face colors averaged over the corners. Base materials are read by their display color.
Not read: composite materials and multi-properties (the log says so), beam lattices, slices,
the thumbnail and metadata. The rules are in `docs/design/data_model.md`.
