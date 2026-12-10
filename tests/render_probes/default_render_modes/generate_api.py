# Does a render state draw each mesh the way it looks on load? A mesh the state leaves out,
# or gives only some settings, starts from its load-time mode (RenderWidget::
# defaultRenderModeForMesh): points for a point cloud, fill for a surface. It used to start
# from the bare settings struct, fill only, so a point cloud rendered through a script or the
# MCP server came out empty. The render path lives in the MeshLab executable, which a Qt test
# cannot link, so this cannot be a ctest.
#
# Run it with a real GPU and a real window server; QT_QPA_PLATFORM=offscreen gives no QRhi:
#
#     build-release/MeshLab.app/Contents/MacOS/MeshLab \
#         --generate-docs tests/render_probes/default_render_modes
import json, math, os, tempfile
import _meshlab as ml

W = H = 200
BARE = {"show_trackball_gizmo": False, "show_axis_gizmo": False, "show_view_cameras": False,
        "scene_background_top_color": [0, 0, 0, 255],
        "scene_background_bottom_color": [0, 0, 0, 255]}
TRACKBALL = {"center": [0, 0, 0], "radius": 1, "distance": 2.6, "fov_y_degrees": 40.0}

ok = True
def check(label, condition):
    global ok
    ok = ok and condition
    print("  %-66s %s" % (label, "ok" if condition else "FAILED"))


def lit(buf):
    return sum(1 for i in range(0, len(buf), 4) if buf[i] + buf[i + 1] + buf[i + 2] > 30)


def render(ms, modes=None):
    state = {"trackball": TRACKBALL, "render_settings": BARE}
    if modes is not None:
        state["mesh_render_modes"] = [{"mesh_id": str(ms.current_mesh_id()), "settings": modes}]
    return bytes(ms.render_snapshot(json.dumps(state), W, H))


def generate(_docs_dir):
    # A sphere of points with no normals and no faces, as a scan or a sampling gives.
    path = os.path.join(tempfile.mkdtemp(), "cloud.ply")
    n = 2000
    with open(path, "w") as f:
        f.write("ply\nformat ascii 1.0\nelement vertex %d\n" % n)
        f.write("property float x\nproperty float y\nproperty float z\nend_header\n")
        for i in range(n):  # a Fibonacci sphere: even, and deterministic
            z = 1 - 2 * (i + 0.5) / n
            r, a = math.sqrt(1 - z * z), i * math.pi * (3 - math.sqrt(5))
            f.write("%f %f %f\n" % (0.8 * r * math.cos(a), 0.8 * r * math.sin(a), 0.8 * z))
    ms = ml.MeshSet()
    ms.load_new_mesh(path)

    left_out = render(ms)
    partial = render(ms, {"show_wire": False})
    check("a point cloud the state leaves out is drawn (%d lit pixels)" % lit(left_out),
          lit(left_out) > 500)
    check("settings that do not touch the points leave them as on load", partial == left_out)
    check("show_points false still hides them", lit(render(ms, {"show_points": False})) == 0)

    ms.apply_filter("create_sphere", {})
    check("a surface the state leaves out is drawn filled", lit(render(ms)) > 5000)

    if not ok:
        raise SystemExit("default_render_modes: FAILED")
    print("default_render_modes: all checks passed")
