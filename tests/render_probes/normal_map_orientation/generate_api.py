# Tangent-space normal maps tilt the shading normal the way the map says: red towards +u, green
# towards +v (the mesh's own v, upwards in the image, as glTF, USD and MikkTSpace bakers mean it).
# The fill shaders build the tangent frame per pixel from screen-space derivatives, whose sign
# depends on which way the framebuffer's y runs on each graphics API: a frame that ignores it
# turns every map by 180 degrees on Metal, Vulkan and D3D, and bumps read as dents. Decided on
# the GPU: a probe, not a ctest.
#
# How it tells: a quad turned 35 degrees away from the view, lit by the headlight alone, with a
# normal map tilting its normal by 25 degrees. Tilted towards +u (or +v), the normal turns further
# from the viewer and the quad darkens against a flat map; tilted towards -u (-v), it turns towards
# the viewer and the quad brightens. A frame of the wrong sign swaps the two.
#
# Run it with a real GPU and a real window server (QT_QPA_PLATFORM=offscreen gives no QRhi):
#
#     build-release/MeshLab.app/Contents/MacOS/MeshLab \
#         --generate-docs tests/render_probes/normal_map_orientation
import base64, json, math, os, struct, tempfile, zlib
import _meshlab as ml

W = H = 160
TURN = math.radians(35)
TILT = math.radians(25)


def png(rgb):
    """A 4 x 4 PNG of one color."""
    raw = b"".join(b"\x00" + bytes(rgb) * 4 for _ in range(4))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def data_uri(blob, mime):
    return "data:%s;base64,%s" % (mime, base64.b64encode(blob).decode())


def quad_gltf(path, axis, normal_rgb):
    """A unit quad with u along its first edge and v along its second, turned by TURN about the
    vertical (axis "u") or horizontal (axis "v") screen axis, so that its normal leans away from
    the viewer in the direction its u (or v) runs; white, with the given normal map."""
    c, s = math.cos(TURN), math.sin(TURN)
    eu = (c, 0.0, -s) if axis == "u" else (1.0, 0.0, 0.0)
    ev = (0.0, 1.0, 0.0) if axis == "u" else (0.0, c, -s)
    corners = [(0, 0), (1, 0), (1, 1), (0, 1)]
    pos, uv = [], []
    for u, v in corners:
        pos += [eu[k] * (u - 0.5) + ev[k] * (v - 0.5) for k in range(3)]
        uv += [u, 1.0 - v]   # glTF's v runs down the image
    blob = struct.pack("<12f", *pos) + struct.pack("<8f", *uv) + struct.pack("<6H", 0, 1, 2, 0, 2, 3)
    gltf = {
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2, "material": 0}]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0,
                                                "roughnessFactor": 1.0},
                       "normalTexture": {"index": 1}}],
        "textures": [{"source": 0}, {"source": 1}],
        "images": [{"uri": data_uri(png((255, 255, 255)), "image/png")},
                   {"uri": data_uri(png(normal_rgb), "image/png")}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3",
             "min": [min(pos[k::3]) for k in range(3)], "max": [max(pos[k::3]) for k in range(3)]},
            {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC2"},
            {"bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR"}],
        "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 48},
                        {"buffer": 0, "byteOffset": 48, "byteLength": 32},
                        {"buffer": 0, "byteOffset": 80, "byteLength": 12}],
        "buffers": [{"byteLength": len(blob), "uri": data_uri(blob, "application/octet-stream")}],
    }
    with open(path, "w") as f:
        json.dump(gltf, f)


def tangent_rgb(x, y):
    """The color of a tangent-space normal (x, y, sqrt(1 - x^2 - y^2))."""
    z = math.sqrt(max(0.0, 1.0 - x * x - y * y))
    return tuple(int(round((c * 0.5 + 0.5) * 255)) for c in (x, y, z))


SETTINGS = {"show_trackball_gizmo": False, "show_axis_gizmo": False, "show_view_cameras": False,
            "scene_background_top_color": [0, 0, 0, 255], "scene_background_bottom_color": [0, 0, 0, 255],
            "environment_intensity": 0.0, "headlight_intensity": 1.0}


def brightness(path, shading):
    ms = ml.MeshSet()
    ms.load_new_mesh(path)
    mode = {"mesh_id": str(ms.mesh_id(0)),
            "settings": {"show_wire": False, "fill_backface_culling": True, "fill_material": 1,
                         "fill_pbr": {"shading": shading, "albedo_source": 2, "albedo_index": -1,
                                      "normal_source": 2, "normal_index": -1, "normal_map_space": 0,
                                      "normal_scale": 1.0}}}
    state = {"trackball": {"center": [0, 0, 0], "radius": 0.8, "distance": 2.5, "fov_y_degrees": 40.0},
             "render_settings": SETTINGS, "mesh_render_modes": [mode]}
    buf = bytes(ms.render_snapshot(json.dumps(state), W, H))
    px = [buf[i] + buf[i + 1] + buf[i + 2] for i in range(0, len(buf), 4) if buf[i] + buf[i + 1] + buf[i + 2] > 6]
    return sum(px) / max(1, len(px)) / 3.0, len(px)


ok = True
def check(label, cond):
    global ok
    print("  [%s] %s" % ("PASS" if cond else "FAIL", label))
    ok = ok and cond


folder = tempfile.mkdtemp(prefix="normal_map_probe_")
s = math.sin(TILT)
# Smooth and flat shading run the two fill shaders, each with its own copy of the frame.
for shading, shader in ((0, "smooth"), (1, "flat")):
  for axis, channel in (("u", "red"), ("v", "green")):
    results = {}
    for name, (x, y) in {"flat": (0.0, 0.0), "plus": (s, 0.0) if axis == "u" else (0.0, s),
                         "minus": (-s, 0.0) if axis == "u" else (0.0, -s)}.items():
        path = os.path.join(folder, "quad_%s_%s.gltf" % (axis, name))
        quad_gltf(path, axis, tangent_rgb(x, y))
        results[name] = brightness(path, shading)
    flat, plus, minus = results["flat"][0], results["plus"][0], results["minus"][0]
    print("\n  %s shading, %s channel (+%s): flat map %.1f, tilted to +%s %.1f, tilted to -%s %.1f (%d pixels)"
          % (shader, channel, axis, flat, axis, plus, axis, minus, results["flat"][1]))
    check("the quad faces the viewer and is drawn", results["flat"][1] > 1000)
    check("%s above 0.5 turns the normal towards +%s, away from the viewer: darker" % (channel, axis), plus < flat - 3)
    check("%s below 0.5 turns it towards the viewer: brighter" % channel, minus > flat + 3)

print("\nRESULT:", "all checks passed" if ok else "FAILURES ABOVE")


def generate(*args, **kwargs):
    return None
