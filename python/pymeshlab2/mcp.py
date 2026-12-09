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

import json
import os
import re
import sys
import traceback

import numpy

from . import MeshSet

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
"""


def _words(text):
    return re.findall(r"[a-z0-9]+", text.lower())


class Server:
    def __init__(self):
        self.ms = MeshSet()
        # The searchable text of each filter. It does not depend on the mesh, unlike the
        # defaults and ranges describe_filter resolves, so it is read once.
        self.catalogue = []
        for info in self.ms.list_filters():
            d = self.ms.filter_descriptor(info.key)
            self.catalogue.append({
                "key": info.key,
                "python_name": d["pythonName"],
                "name": d["name"],
                "category": d["categories"][0] if d["categories"] else "",
                "summary": d["shortDescription"],
                "fields": (
                    (3, set(_words(d["name"] + " " + d["pythonName"]))),
                    (2, set(_words(" ".join(d["tags"] + d["categories"])))),
                    (1, set(_words(d["shortDescription"]))),
                    (0.5, set(_words(d["longDescriptionMarkdown"]))),
                ),
            })
        # The display names the instructions and list_filters show, so a model may call a
        # filter by what it read; MeshSet itself takes python names and ids.
        self.by_name = {f["name"].lower(): f["python_name"] for f in self.catalogue}
        self.tools = {
            "list_filters": (self.list_filters, True, "List the filters, one line each "
                "(python name, name, summary), grouped by category. Pass a category, such "
                "as Repair or Meshing/Remeshing, to list only that part.",
                {"category": {"type": "string", "description": "Category or its prefix, "
                              "one of " + ", ".join(sorted({f["category"].split("/")[0]
                                                            for f in self.catalogue}))
                              + "; empty for all."}}, []),
            "search_filters": (self.search_filters, True, "Find filters by words, ranked. "
                "Each result says whether the filter can run on the current document.",
                {"query": {"type": "string"},
                 "limit": {"type": "integer", "default": 10}}, ["query"]),
            "describe_filter": (self.describe_filter, True, "A filter's full description: "
                "every parameter with type, help, default and range resolved against the "
                "current mesh, input requirements, what it modifies, references.",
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

    # -- tools ------------------------------------------------------------------------

    def list_filters(self, category=""):
        lines, heading = [], None
        for f in sorted(self.catalogue, key=lambda f: (f["category"], f["python_name"])):
            if category and not f["category"].lower().startswith(category.lower()):
                continue
            if f["category"] != heading:
                heading = f["category"]
                lines.append(f"\n## {heading}")
            lines.append(f"{f['python_name']} | {f['name']} | {f['summary']}")
        return "\n".join(lines).strip() or f"No filter in category {category!r}."

    def search_filters(self, query, limit=10):
        terms = _words(query)
        scored = []
        for f in self.catalogue:
            # A term counts once, in the strongest field it starts a word of.
            score = sum(max((w for w, words in f["fields"]
                             if any(word.startswith(t) for word in words)), default=0)
                        for t in terms)
            if score:
                scored.append((score, f))
        scored.sort(key=lambda s: -s[0])
        applicability = {i.key: i for i in self.ms.list_filters()}
        results = []
        for score, f in scored[:max(1, int(limit))]:
            info = applicability[f["key"]]
            results.append({
                "python_name": f["python_name"], "name": f["name"],
                "category": f["category"], "summary": f["summary"],
                "applicable": info.applicable,
                **({"not_applicable_because": info.applicability_error}
                   if not info.applicable else {}),
            })
        return results or f"No filter matches {query!r}; try other words or list_filters."

    def _filter(self, filter):
        return self.by_name.get(filter.strip().lower(), filter)

    def describe_filter(self, filter):
        d = self.ms.filter_descriptor(self._filter(filter))
        d.pop("key", None)
        return d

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
                value = tool[0](**(params.get("arguments") or {}))
                text = value if isinstance(value, str) else json.dumps(value, default=str)
                return {"content": [{"type": "text", "text": text}], "isError": False}
            except Exception as e:
                # A failed call is the model's to read and correct, not a protocol error.
                return {"content": [{"type": "text", "text": f"{type(e).__name__}: {e}"}],
                        "isError": True}
        raise _RpcError(-32601, f"Method not found: {method}")


class _RpcError(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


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
