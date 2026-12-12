# Python Scripting

MeshLab can expose an embedded Python console and script editor when it is built
with `MESHLAB2_PYTHON_CONSOLE=ON`. The embedded interpreter works on the live
application document, so scripts can inspect the current scene, run filters,
load/save meshes and rasters, and capture view snapshots.

The shared API is the `pymeshlab2.MeshSet` interface, and MeshLab reuses that
same model inside the desktop application. Generated API reference files live
under `docs/api/` when regenerated from the current filter descriptors; the
local generated snapshot can lag until the app is run with `--generate-docs`.
The desktop-only additions are the predefined live `ms` object and the `mlgui`
helper.

## Predefined Names

The script environment is the Python `__main__` namespace used by the embedded
console. Names created in the console and names created by scripts share the
same namespace for the current MeshLab session.

### `ms`

`ms` is the live document, exposed as a `pymeshlab2.MeshSet`-compatible object. This is the
main entry point for document and filter operations.

```python
print("Meshes:", ms.mesh_number())
print("Current mesh:", ms.current_mesh())
print("Rasters:", ms.raster_number())
```

Important: `ms` borrows the live MeshLab `Document`. Calling modifying methods
on it changes the open document.

If you already know the legacy PyMeshLab (`pymeshlab`), you can think of `ms` as
"the current MeshLab document presented through the same MeshSet-style API".

### `mlgui`

`mlgui` is the live GUI/view helper. It is backed by the private `_meshlab.MlGui` type. It is
available in the desktop application when an active render view exists.

```python
print(mlgui.camera_state_json())
print(mlgui.render_state_json())
mlgui.save_snapshot("/tmp/meshlab_snapshot.png", 1200, 900)
```

The camera and render-state JSON carry the projection as `"projection": "orthographic"`
inside the `trackball` object; it is left out for the default `"perspective"`. Both
projections frame the same height at the orbit centre (`2 * distance * tan(fov_y_degrees / 2)`),
so adding or removing the key changes how the scene is projected and nothing about what is
framed:

```python
import json
state = json.loads(mlgui.camera_state_json())
state["trackball"]["projection"] = "orthographic"
mlgui.apply_camera_state_json(json.dumps(state))
png = ms.render_snapshot(json.dumps({"trackball": state["trackball"]}), 800, 600)
```

Use `mlgui` for view state and rendering operations. It is not meant to be a
general document API.

### `pymeshlab2`

`pymeshlab2` is the public Python facade for standalone, GUI-less mesh processing.
In the embedded MeshLab console it is injected as a lightweight module backed by
the same private `_meshlab` extension used by the headless package.

Use it when you want a separate mesh set that does not operate on the live GUI
document.

```python
import pymeshlab2

other = pymeshlab2.MeshSet()
print("Standalone mesh set:", other.mesh_number())
```

Most scripts inside MeshLab should use the predefined `ms` object. Import
`pymeshlab2` only when you want the same public API exposed by the GUI-less
package, or when you want to create an independent `MeshSet`.

## Console and Script Editor

The Python dock contains a script editor and an interactive console side by
side. Both execute in the same `__main__` namespace, so variables created in a
script remain available at the console prompt and vice versa.

Useful entry points:

- Run the editor contents with the `Run` button or `Ctrl+Enter` / `Cmd+Return`.
  The console reports the script's starting working directory and whether it
  finished or failed. Relative paths such as `cubes_offset.mlp` resolve from
  the working directory. Use an absolute path to choose the exact destination.
- Use the console for quick one-line calls and Up/Down history navigation.
- Use the filter panel's copy-to-console action when you need exact parameter ids.
- Use the undo graph's `Generate Python Script` command to export the current
  undo path into the script editor.

History export offers two styles: full scripts keep every recorded parameter for
exact replay, while compact scripts omit parameters that matched the descriptor
defaults at the time each action was recorded.

## Running Scripts from the Command Line

The application runs a script with no window and exits:

```bash
MeshLab --script clean.py input.ply output.ply
```

On macOS the executable is `MeshLab.app/Contents/MacOS/MeshLab`. The script runs as
`python clean.py` would run it: as `__main__`, with its arguments in `sys.argv` and
its own directory first on `sys.path`. As in the console, `ms` is a `MeshSet` on a
fresh, empty document, with the per-filter methods attached, and `import pymeshlab2`
works, so a script exported from the undo graph runs unchanged, and so does one
written for the `pymeshlab2` wheel. Output goes to the terminal; the exit status is
`sys.exit()`'s, or 1 when the script raises. There is no `mlgui`, since there is no
view.

It uses the application's own interpreter and plugins, so it needs no Python install,
and filters read the preferences saved by the application. On Linux with no display
it runs offscreen; `render_snapshot()` still needs a GPU and a window server there.
On Windows the console prompt returns before the script finishes, since `MeshLab.exe`
is a GUI program; `start /wait MeshLab.exe --script ...` waits for it.

## MCP Server

`pymeshlab2` includes an [MCP](https://modelcontextprotocol.io) server, so a model
client such as Claude Code, Claude Desktop or a client for a local model can drive
MeshLab's filters:

```bash
python -m pymeshlab2.mcp
```

The client starts it and talks to it over stdin/stdout; nothing else is needed. The
server holds one document for the session and offers seven tools: `list_filters`,
`search_filters` and `describe_filter` to find a filter and read its parameters,
`apply_filter` to run one (its result includes the document afterwards),
`get_document_state`, and `load_mesh` and `save_mesh`, which also take `.mlp`
projects. Measuring is done by running the measurement filters. Everything runs
locally: the client sees descriptions, numbers and file paths, not geometry. There is
no undo.

Run inside the application instead (`MeshLab --script .../pymeshlab2/mcp.py`), the
server has an eighth tool, `render_view`, which renders the visible layers to an image
from one side; the wheel is built without rendering, so `python -m pymeshlab2.mcp` does
not offer it.

With Claude Code:

```bash
claude mcp add meshlab -- python -m pymeshlab2.mcp
```

Other clients take the same command in their configuration, typically

```json
{ "mcpServers": { "meshlab": { "command": "python", "args": ["-m", "pymeshlab2.mcp"] } } }
```

`python` must be the interpreter `pymeshlab2` is installed in; give its full path if
the client starts programs with a different `PATH`. Relative paths in `load_mesh` and
`save_mesh` are relative to the directory the client starts the server in.

## Available Module Objects

The public `pymeshlab2` facade exposes:

- `pymeshlab2.Mesh`
- `pymeshlab2.MeshSet`
- `pymeshlab2.FilterInfo`
- `pymeshlab2.FilterRunResult`
- `pymeshlab2.filter_categories()`
- `pymeshlab2.MlGui` -- inside MeshLab only; the wheel has no view to drive.

## MeshSet Basics

The live `ms` object supports the following core methods:

- `mesh_number()`
- `current_mesh()`, `current_mesh_index()`, `set_current_mesh(index)`
- `mesh(index)`
- `current_mesh_id()`, `mesh_id(index)`, `mesh_id_exists(id)`
- `set_current_mesh_visibility(visible)`
- `set_mesh_visibility(index, visible)`
- `is_current_mesh_visible()`, `is_mesh_visible(index)`
- `load_new_mesh(path, **options)` -- keyword arguments are the format's load options
- `save_current_mesh(path)`
- `import_layers(path, **options)` -- every object of a scene file (USD, glTF, FBX, PTX) as a layer of its own; `export_visible_layers(path)` -- the visible layers into one USD file
- `save_current_mesh_texture(texture_index, path)` -- one texture of the current mesh, in the format the suffix names (PNG, JPEG, TIFF, WebP ...); the texture then lives in that file. Raises `RuntimeError` for an index the mesh does not have.

Textures that filters make are kept in memory, not written while the filter runs: `save_current_mesh` writes each one next to the mesh, under its name (the filter's `textureName`, or `<layer>_<role>.png`), with a numeric suffix when a file of that name is already there. Rename one first with `rename_texture`, or write it alone with `save_current_mesh_texture`.
- `raster_number()`
- `current_raster()`, `set_current_raster(index)`
- `load_new_raster(path)`
- `clear()`
- `document_origin()`
- `load_project(path)`, `save_project(path)`
- `filter_list()`, `list_filters()`, `search_filters(query)`, `filter_descriptor(filter)`
- `apply_filter(filter, params={})`
- `render_snapshot(render_state_json, width, height)` -- inside MeshLab only (console and `--script`); the wheel is built without it

### Mesh index vs mesh id

A mesh is addressed two ways, and they are not interchangeable:

- **index** -- the 0-based position in the layer list. Every operation above
  (`mesh`, `set_current_mesh`, `set_mesh_visibility`, `is_mesh_visible`) takes
  an index, and it is what the GUI writes into exported scripts. An index
  shifts whenever a layer before it is removed, or a layer is dragged to another
  place in the list (the Layers panel's tree view allows that).
- **id** -- a persistent opaque handle, minted from 1 and never reused. It
  survives removals and reordering (it is not saved in project files: ids are
  minted again on load), and it is what the render-state JSON keys
  `mesh_render_modes` by. Obtain one with `current_mesh_id()`, `mesh_id(index)`
  or `Mesh.id()`; check it is still live with `mesh_id_exists(id)`.

The first mesh loaded therefore has **index 0** and **id 1**. Passing an index
where an id is wanted is the common mistake, so note that `mesh_render_modes`
wants the id, **as a string**:

```python
import json

ms.load_new_mesh("bunny.ply")
state = {"mesh_render_modes": [
    {"mesh_id": str(ms.current_mesh_id()), "settings": {"show_fill": True}},
]}
png = ms.render_snapshot(json.dumps(state), 800, 600)
```

`mesh_visibility` in the same JSON is, by contrast, a positional array, which
is why `set_mesh_visibility` takes an index.

Example:

```python
print("Mesh count:", ms.mesh_number())

if ms.mesh_number() > 0:
    print("Current mesh index:", ms.current_mesh_index())
    print("Current mesh id:", ms.current_mesh_id())
    print("Current mesh label:", ms.current_mesh().label())
```

## Listing Filters

Use `ms.list_filters()` for structured filter information:

```python
for info in ms.list_filters()[:20]:
    print(info.python_name, "-", info.name)
```

Each `FilterInfo` has:

- `key`
- `id`
- `plugin_id`
- `plugin_name`
- `name`
- `python_name`
- `applicable`
- `applicability_error`

Example:

```python
for info in ms.list_filters():
    if "texture" in info.name.lower():
        print(info.python_name, "|", info.name)
```

`ms.filter_descriptor(name)` returns everything else the filter declares, as a dict
keyed as in its `filters.json`: `shortDescription`, `longDescriptionMarkdown`,
`categories`, `tags`, `inputDomain`, `outputDomain`, `inputRequirements`,
`outputModifies`, `references`, and `parameters`, each with `id`, `label`, `type`,
`help`, `group`, `default` and, where declared, `min`, `max`, `enumOptions`,
`enabledWhen` and `meshRequirements`. It also lists the parameters the framework adds
to some filters, such as `selectedOnly`, and gives defaults and ranges resolved against
the current mesh: a size declared as 1% of the bounding box diagonal arrives in model
units.

```python
d = ms.filter_descriptor("remesh_isotropically_vcglib")
print(d["shortDescription"])
for p in d["parameters"]:
    print(p["id"], p["type"], p.get("default"), "-", p["label"])
```

## Running Filters

There are two equivalent styles.

Call `apply_filter()` with the filter Python name:

```python
result = ms.apply_filter("simplify_by_quadric_edge_collapse_vcglib", {
    "TargetFaceNum": 10000,
    "PreserveBoundary": True,
})
print(result.success, result.error_message)
```

Or call the dynamically generated convenience method:

```python
result = ms.simplify_by_quadric_edge_collapse_vcglib(
    TargetFaceNum=10000,
    PreserveBoundary=True,
)
print(result.success)
```

The generated convenience methods are attached to the shared `MeshSet` type when the
console starts. Their names come from each filter descriptor's `pythonName`.

## Filter Parameters

Filter parameters are passed as Python keyword arguments or as a dictionary.
Currently supported parameter value types are:

- `bool`
- `int`
- `float`
- `str`
- `None`
- 3-item `tuple` or `list` for point/vector values, for example `(1.0, 0.0, 0.0)`

Example with a vector parameter:

```python
result = ms.apply_filter("translate", {
    "traslMethod": "xyz",
    "axis": (1.0, 0.0, 0.0),
    "transformResult": "assign_matrix",
})
print(result.success)
```

Parameter names must match the filter descriptor ids. The easiest way to get a
valid call is to use the filter panel's copy-to-console action. For longer
reproducible scripts, export the current undo path from the action-history graph
and choose either the full or compact format.

## Filter Results

Filter calls return a `pymeshlab2.FilterRunResult`-compatible object.

```python
result = ms.apply_filter("measure_mesh_summary", {"precision": 3})

print("success:", result.success)
print("modified:", result.document_modified)
print("error:", result.error_message)
print("new meshes:", result.new_mesh_indices)
print("outputs:", result.output_values)

for message in result.info_messages:
    print(message)
```

Fields:

- `success`
- `document_modified`
- `error_message`
- `info_messages`
- `new_mesh_indices`
- `output_values`

`output_values` is a dict of what the filter measured. Its values are numbers, booleans,
strings and 3-tuples for points, and a filter that reports a table returns lists and
dicts of those, nested as deep as the table needs. A key that does not apply to the
layer is absent, not set to a placeholder: `is_mesh_oriented` is missing from *Measure
Topological Properties* when the mesh has non-manifold edges. Since the values are plain Python, `json.dumps(result.output_values)`
writes them to a file.

## Snapshot Examples

Save the current view to a PNG:

```python
mlgui.save_snapshot("/tmp/meshlab_view.png", 1600, 1200)
```

Capture and reapply render state:

```python
state = mlgui.render_state_json()
mlgui.save_snapshot("/tmp/meshlab_view.png", 1600, 1200, state)
```

Get raw RGBA bytes:

```python
state = mlgui.render_state_json()
pixels = mlgui.render_snapshot(state, 800, 600)
print("Bytes:", len(pixels))
```

Inside MeshLab (the console or `--script`), render from a separate mesh set without
borrowing the live GUI document:

```python
import pymeshlab2
from pathlib import Path

other = pymeshlab2.MeshSet()
other.load_new_mesh("/tmp/input.ply")
state_json = Path("/tmp/render_state.json").read_text()
pixels = other.render_snapshot(state_json, 800, 600)
print("Bytes:", len(pixels))
```

`mlgui` uses the live active render view. `MeshSet.render_snapshot(...)` uses a
hidden `HeadlessRenderContext`, so it is the right path for batch-style scripts run
with `MeshLab --script`. The `pymeshlab2` wheel is built without rendering
(`PYMESHLAB_STANDALONE`), so its `MeshSet` has no `render_snapshot`.

## Minimal Useful Scripts

Print a short document report:

```python
print("Meshes:", ms.mesh_number())
print("Rasters:", ms.raster_number())

for info in ms.list_filters()[:10]:
    print(info.python_name, "-", info.name)
```

Load a mesh and save it in another format:

```python
ms.load_new_mesh("/tmp/input.obj")
ms.save_current_mesh("/tmp/output.ply")
```

Run a filter and inspect the result:

```python
result = ms.apply_filter("measure_mesh_summary", {"precision": 2})

if not result.success:
    print("Filter failed:", result.error_message)
else:
    for message in result.info_messages:
        print(message)
```

## Caveats

- `_meshlab` is the private compiled extension module. User scripts should prefer the predefined `ms` object or `import pymeshlab2`.
- `ms` operates on the live document; scripts can modify the scene.
- `mlgui` depends on an active desktop render view.
- Standalone `pymeshlab2.MeshSet()` objects own their own document and do not
  automatically share the live application document.
- History-generated scripts replay recorded action metadata. Compact scripts are
  intentionally smaller and omit descriptor-default parameters; full scripts are
  better when exact parameter visibility matters.
- The API is still evolving. Prefer generated filter calls from the filter panel
  when you need exact parameter names.
