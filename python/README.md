# pymeshlab2

Python bindings for [MeshLab](https://github.com/cnr-isti-vclab/meshlab2): load
meshes and rasters into a `MeshSet` and run any of MeshLab's filters on them as
methods, without the application.

```python
import pymeshlab2

ms = pymeshlab2.MeshSet()
ms.load_new_mesh("bunny.ply")
print(len(ms.list_filters()), "filters")
```

The wheel is built from the same sources as the MeshLab application, so a
`pymeshlab2` release exposes the filters of the MeshLab release with the same
version. Scripts written in MeshLab's own Python console run here unchanged,
except for the `ms` and `mlgui` objects that only the application provides.

`pymeshlab2` is not the legacy [`pymeshlab`](https://pypi.org/project/pymeshlab/)
package: its API differs and it is not a drop-in replacement. The two can be
installed side by side.

The repository's [examples](examples/) include filter discovery, mesh inspection,
normalization, procedural geometry, raster access, and an inventory report.
[sphere_accessibility.py](examples/sphere_accessibility.py) builds a block with
known-radius carvings and a matching noisy copy. Run it with
`python python/examples/sphere_accessibility.py --output /tmp/fixture/fixture.mlp`.
Add `--measure` to print accessibility comparisons for the two layers.
[filleted_cubes.py](examples/filleted_cubes.py) unions colored cubes and rounds
their concavities with offsetting. Run it with
`python python/examples/filleted_cubes.py --output /tmp/cubes/filleted.mlp`.
