"""MeshLab's filters as an MCP server, for model clients such as Claude or a local runtime.

    python -m pymeshlab2.mcp

The client starts this module and talks to it over stdin/stdout. It holds one document
for the session and offers a small fixed set of tools; the filters themselves are reached
through discovery (list, search, describe) rather than one tool each. Everything runs on
this machine: a client sees descriptions, measurements and file paths, never geometry.

MCP over stdio is newline-delimited JSON-RPC 2.0, and a server with tools alone needs four
methods of it, so it is written here rather than taken from the `mcp` package, which would
add an HTTP stack and a validation library to the wheel's dependencies. The design and the
reasons behind each tool are in docs/design/proposals/llm_integration.md.
"""

import base64
import json
import os
import struct
import sys
import traceback
import zlib

import numpy

# Absolute, so the module also runs as a script inside the application, whose
# interpreter provides pymeshlab2 itself (see render_view).
from pymeshlab2 import MeshSet, filter_categories

SERVER_NAME = "meshlab"
# Newest first; the client's version is echoed when it is one of these.
PROTOCOL_VERSIONS = ("2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05")

INSTRUCTIONS = """\
MeshLab processes 3D triangle meshes and point clouds: cleaning, repair, remeshing,
simplification, reconstruction, measurement, texturing. You work on one document, which
holds mesh layers; filters act on the current layer unless they take mesh parameters.

Filters are named `Verb Object (Backend)` -- Remove Duplicate Vertices (vcglib), Orient
Faces Consistently (vcglib) -- with a snake_case python name used in calls. Several filters often do the
same job through different libraries; the backend in brackets tells them apart, and
their results differ, so when one falls short, try the others.

To find a filter, use search_filters, or list_filters for the whole catalogue. Before
calling one, use describe_filter: it gives every parameter with its type, help, default
and range. Defaults and ranges are already resolved against the current mesh: lengths
(type `absperc`) are in model units, so read the bounding box from get_document_state
before choosing a size. Parameters you leave out keep their defaults.

Measure before and after changing a mesh: the Measurement filters (measure_mesh_summary,
measure_geometric_properties, measure_topological_properties,
measure_hausdorff_distance, ...) report numbers in their messages and output values.
Sampled measures such as the Hausdorff distance are estimates at their default
sampling; to accept a result against a bound, measure both directions with dense
sampling. There is no undo: run duplicate_current_layer before a step you may want to
take back, and remove_current_mesh_layer to drop trial layers you no longer need.

The first search or description to reach some categories, such as reconstruction, also
returns a guide to choosing among its filters: read it before picking one.
"""

# The trackball rotation (x, y, z, w) that shows the scene from each side.
_H = 0.5 ** 0.5
VIEWS = {"front": [0, 0, 0, 1], "back": [0, 1, 0, 0], "left": [0, _H, 0, _H],
         "right": [0, -_H, 0, _H], "top": [_H, 0, 0, _H], "bottom": [-_H, 0, 0, _H]}

# A guide to choosing among the filters of one category, named after it:
# Creation/Reconstruction is creation_reconstruction.md.
GUIDES = os.path.join(os.path.dirname(__file__), "guides")


class Server:
    def __init__(self):
        self.ms = MeshSet()
        # What list_filters and search results show of each filter. It does not depend on
        # the mesh, unlike the defaults and ranges describe_filter resolves, so it is read once.
        self.catalogue = {}
        for info in self.ms.list_filters():
            d = self.ms.filter_descriptor(info.key)
            self.catalogue[info.key] = {
                "python_name": d["pythonName"],
                "name": d["name"],
                "category": d["categories"][0] if d["categories"] else "",
                "summary": d["shortDescription"],
            }
        # The display names the instructions and list_filters show, so a model may call a
        # filter by what it read; MeshSet itself takes python names and ids.
        self.by_name = {f["name"].lower(): f["python_name"] for f in self.catalogue.values()}
        # Guides of the categories met so far, and those to send with the current reply.
        self.guides_seen, self.guides_due = set(), []
        categories = "; ".join(f"{c['name']}: {c['scope']}" for c in filter_categories())
        self.tools = {
            "list_filters": (self.list_filters, True, "List the filters, one line each "
                "(python name, name, summary), grouped by category. Pass a category, such "
                "as Repair or Meshing/Remeshing, to list only that part.",
                {"category": {"type": "string", "description": "Category or its prefix; "
                              "empty for all. The categories: " + categories + "."}}, []),
            "search_filters": (self.search_filters, True, "Find filters by words, best "
                "first, as MeshLab's filter panel does: every word must match, at the start "
                "of a word of the filter or through a synonym (decimate finds Simplify), so "
                "a few words find more than many. Each result says whether the filter can "
                "run on the current document.",
                {"query": {"type": "string"},
                 "limit": {"type": "integer", "default": 10}}, ["query"]),
            "describe_filter": (self.describe_filter, True, "A filter's full description: "
                "every parameter with type, help, default and range resolved against the "
                "current mesh, input requirements, what it modifies (outputModifies) and removes "
                "(outputDrops), references.",
                {"filter": {"type": "string", "description": "Python name or display name."}},
                ["filter"]),
            "apply_filter": (self.apply_filter, False, "Run a filter. Returns whether it "
                "succeeded, its messages and output values, and the document afterwards.",
                {"filter": {"type": "string"},
                 "params": {"type": "object", "description": "Parameter ids to values; "
                            "omitted ones keep their defaults. A point is [x, y, z], a "
                            "color \"#rrggbb\"."},
                 "mesh": {"type": "integer", "description": "Make this layer current "
                          "first."}}, ["filter"]),
            "get_document_state": (self.get_document_state, True, "The layers in the "
                "document: name, element counts, bounding box, which one is current.",
                {}, []),
            "load_mesh": (self.load_mesh, False, "Load a mesh file as a new layer, or a "
                "MeshLab project (.mlp) with its layers and rasters.",
                {"path": {"type": "string"}}, ["path"]),
            "save_mesh": (self.save_mesh, False, "Save the current layer to a file, its "
                "format chosen by the extension, or the whole document as a .mlp project. "
                "Overwrites the file.",
                {"path": {"type": "string"},
                 "mesh": {"type": "integer", "description": "Make this layer current "
                          "first."}}, ["path"]),
        }
        # Rendering needs the application: the wheel is built without it, and the server
        # gets it by running inside MeshLab (MeshLab --script .../pymeshlab2/mcp.py).
        if hasattr(self.ms, "render_snapshot"):
            self.tools["render_view"] = (self.render_view, True, "Render the visible "
                "layers to an image, framed on them and seen from one side.",
                {"view": {"type": "string", "enum": list(VIEWS), "default": "front"},
                 "width": {"type": "integer", "default": 768},
                 "height": {"type": "integer", "default": 768},
                 "settings": {"type": "object", "description": "Render settings for every "
                              "visible layer, such as {\"show_wire\": true}; others: "
                              "show_fill, show_points, show_edges, show_selection, "
                              "show_bounding_box, fill_lighting."}}, [])

    # -- tools ------------------------------------------------------------------------

    def list_filters(self, category=""):
        lines, heading = [], None
        for f in sorted(self.catalogue.values(), key=lambda f: (f["category"], f["python_name"])):
            if category and not f["category"].lower().startswith(category.lower()):
                continue
            if f["category"] != heading:
                heading = f["category"]
                lines.append(f"\n## {heading}")
            lines.append(f"{f['python_name']} | {f['name']} | {f['summary']}")
        return "\n".join(lines).strip() or f"No filter in category {category!r}."

    def search_filters(self, query, limit=10):
        results = []
        for info in self.ms.search_filters(query)[:max(1, int(limit))]:
            f = self.catalogue[info.key]
            self._guide(f["category"])
            results.append({
                "python_name": f["python_name"], "name": f["name"],
                "category": f["category"], "summary": f["summary"],
                "applicable": info.applicable,
                **({"not_applicable_because": info.applicability_error}
                   if not info.applicable else {}),
            })
        return results or (f"No filter matches every word of {query!r}; try fewer or "
                           "other words, or list_filters.")

    def _filter(self, filter):
        return self.by_name.get(filter.strip().lower(), filter)

    def describe_filter(self, filter):
        d = self.ms.filter_descriptor(self._filter(filter))
        d.pop("key", None)
        for category in d["categories"]:
            self._guide(category)
        return d

    def _guide(self, category):
        """Queue the category's guide, if it has one, the first time the category comes up."""
        if category in self.guides_seen:
            return
        self.guides_seen.add(category)
        path = os.path.join(GUIDES, category.lower().replace("/", "_").replace(" ", "_") + ".md")
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as f:
                self.guides_due.append(f.read())

    def apply_filter(self, filter, params=None, mesh=None):
        if mesh is not None:
            self.ms.set_current_mesh(int(mesh))
        result = self.ms.apply_filter(self._filter(filter), params or {})
        return {
            "success": result.success,
            **({"error": result.error_message} if result.error_message else {}),
            "messages": list(result.info_messages),
            "output_values": result.output_values,
            "new_layers": list(result.new_mesh_indices),
            "document": self.get_document_state(),
        }

    def get_document_state(self):
        layers = []
        for i in range(self.ms.mesh_number()):
            m = self.ms.mesh(i)
            layer = {"index": i, "name": m.label(), "visible": m.is_visible(),
                     "vertices": m.vertex_number(), "faces": m.face_number(),
                     "edges": m.edge_number()}
            if m.vertex_number():
                v = m.vertex_matrix()
                lo, hi = v.min(axis=0), v.max(axis=0)
                layer["bbox_min"] = [round(float(x), 6) for x in lo]
                layer["bbox_max"] = [round(float(x), 6) for x in hi]
                layer["bbox_diagonal"] = round(float(numpy.linalg.norm(hi - lo)), 6)
            layers.append(layer)
        return {"current_layer": self.ms.current_mesh_index() if layers else None,
                "layers": layers, "rasters": self.ms.raster_number()}

    def load_mesh(self, path):
        path = os.path.abspath(path)
        if path.lower().endswith(".mlp"):
            self.ms.load_project(path)
        else:
            self.ms.load_new_mesh(path)
        return self.get_document_state()

    def save_mesh(self, path, mesh=None):
        path = os.path.abspath(path)
        if mesh is not None:
            self.ms.set_current_mesh(int(mesh))
        if path.lower().endswith(".mlp"):
            self.ms.save_project(path)
        else:
            self.ms.save_current_mesh(path)
        return f"Saved {path}"

    def render_view(self, view="front", width=768, height=768, settings=None):
        w, h = int(width), int(height)
        layers = [l for l in self.get_document_state()["layers"]
                  if l["visible"] and "bbox_min" in l]
        if not layers:
            raise ValueError("No visible layer has vertices to render.")
        lo = numpy.min([l["bbox_min"] for l in layers], axis=0)
        hi = numpy.max([l["bbox_max"] for l in layers], axis=0)
        radius = max(float(numpy.linalg.norm(hi - lo)) / 2, 1e-9)
        state = {
            "trackball": {"center": ((lo + hi) / 2).tolist(), "radius": radius,
                          "distance": 2.6 * radius, "rotation_xyzw": VIEWS[view]},
            "render_settings": {"show_trackball_gizmo": False, "show_axis_gizmo": False,
                                "show_view_cameras": False},
            "mesh_render_modes": [{"mesh_id": str(self.ms.mesh_id(l["index"])),
                                   # Shaded alone unless asked: the application's
                                   # default shows the wireframe on small meshes.
                                   "settings": {"show_wire": False, **(settings or {})}}
                                  for l in layers],
        }
        return _png(bytes(self.ms.render_snapshot(json.dumps(state), w, h)), w, h)

    # -- protocol ---------------------------------------------------------------------

    def handle(self, method, params):
        if method == "initialize":
            requested = params.get("protocolVersion")
            return {
                "protocolVersion": requested if requested in PROTOCOL_VERSIONS
                else PROTOCOL_VERSIONS[0],
                "capabilities": {"tools": {}},
                "serverInfo": {"name": SERVER_NAME, "version": _version()},
                "instructions": INSTRUCTIONS,
            }
        if method == "ping":
            return {}
        if method == "tools/list":
            return {"tools": [
                {"name": name, "description": description,
                 "inputSchema": {"type": "object", "properties": properties,
                                 "required": required},
                 "annotations": {"readOnlyHint": read_only}}
                for name, (_, read_only, description, properties, required)
                in self.tools.items()]}
        if method == "tools/call":
            tool = self.tools.get(params.get("name"))
            if tool is None:
                raise _RpcError(-32602, f"Unknown tool: {params.get('name')}")
            try:
                self.guides_due.clear()
                value = tool[0](**(params.get("arguments") or {}))
                if isinstance(value, bytes):
                    return {"content": [{"type": "image", "mimeType": "image/png",
                                         "data": base64.b64encode(value).decode()}],
                            "isError": False}
                text = value if isinstance(value, str) else json.dumps(value, default=str)
                # A guide goes in a content item of its own, so the reply stays plain JSON.
                return {"content": [{"type": "text", "text": t}
                                    for t in [text, *self.guides_due]], "isError": False}
            except Exception as e:
                # A failed call is the model's to read and correct, not a protocol error.
                return {"content": [{"type": "text", "text": f"{type(e).__name__}: {e}"}],
                        "isError": True}
        raise _RpcError(-32601, f"Method not found: {method}")


class _RpcError(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def _png(rgba, width, height):
    """Encode top-down RGBA8 pixels as a PNG, with the standard library alone."""
    rows = b"".join(b"\0" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def _version():
    try:
        from importlib.metadata import version
        return version("pymeshlab2")
    except Exception:
        return "unknown"


def main():
    # The protocol owns stdout. Filters and the libraries under them print to it from C++,
    # which would corrupt the stream, so file descriptor 1 is pointed at stderr and the
    # messages go out through a private copy of the original.
    out = os.fdopen(os.dup(1), "w", encoding="utf-8", newline="\n")
    os.dup2(2, 1)
    sys.stdout = sys.stderr

    server = Server()
    for line in sys.stdin.buffer:
        if not line.strip():
            continue
        try:
            message = json.loads(line)
        except ValueError:
            reply = {"jsonrpc": "2.0", "id": None,
                     "error": {"code": -32700, "message": "Parse error"}}
        else:
            if "id" not in message:
                continue  # a notification, such as notifications/initialized
            reply = {"jsonrpc": "2.0", "id": message["id"]}
            try:
                reply["result"] = server.handle(message.get("method"),
                                                message.get("params") or {})
            except _RpcError as e:
                reply["error"] = {"code": e.code, "message": str(e)}
            except Exception as e:
                traceback.print_exc()
                reply["error"] = {"code": -32603, "message": f"{type(e).__name__}: {e}"}
        out.write(json.dumps(reply, default=str) + "\n")
        out.flush()


if __name__ == "__main__":
    main()
