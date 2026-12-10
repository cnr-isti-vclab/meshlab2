# Python examples

Run these from the repository root with Python and the `pymeshlab2` wheel
installed. Paths below are examples; choose your own input and output paths.
The scripts with command-line options describe them with `--help`.

| Example | What it does |
| --- | --- |
| [list_filters.py](list_filters.py) | Lists filter keys, Python names and display names. |
| [mesh_info.py](mesh_info.py) | Loads a mesh and prints its summary. Uses `tests/data/simple.off` by default. |
| [normalize_and_save.py](normalize_and_save.py) | Centers, aligns and scales a mesh, then saves it. Uses the same sample mesh by default. |
| [raster_basics.py](raster_basics.py) | Reports raster count and current raster in an empty mesh set. |
| [create_noisy_isosurface.py](create_noisy_isosurface.py) | Creates an isosurface from Perlin noise and reports the new layer. |
| [wavy_box.py](wavy_box.py) | Creates, refines, deforms and isotropically remeshes a cube. |
| [inventory.py](inventory.py) | Writes a Markdown inventory of a mesh directory; options add measurements and ZIP contents. |
| [sphere_accessibility.py](sphere_accessibility.py) | Saves clean and noisy blocks with known-radius carvings; optionally compares sphere-accessibility measurements. |
| [filleted_cubes.py](filleted_cubes.py) | Unions 20 colored cubes, rounds concavities with offsets and saves the intermediate and final layers. |
| [surface_reuse.py](surface_reuse.py) | Experiments with dividing a source surface into panels and matching them to a target surface. |

```bash
python python/examples/list_filters.py
python python/examples/mesh_info.py tests/data/simple.off
python python/examples/normalize_and_save.py tests/data/simple.off --output /tmp/normalized.ply
python python/examples/raster_basics.py
python python/examples/create_noisy_isosurface.py --resolution 64
python python/examples/wavy_box.py
python python/examples/inventory.py tests/data -o /tmp/inventory.md --geometry --topology
python python/examples/sphere_accessibility.py --output /tmp/accessibility/fixture.mlp --measure
python python/examples/filleted_cubes.py --output /tmp/cubes/filleted.mlp
```

For `surface_reuse.py`, load a source and target as layers 0 and 1 in the
MeshLab Python environment, then run the script. Its parameters and limitations
are described in [Surface Reuse](../../docs/design/surface_reuse.md).
