# Is a raster's opacity in the raster view its own? A view keeps one per raster, written to the
# render state as raster_opacities (raster id -> opacity); a raster the state does not list is
# drawn at the default, 0.75. A state from before that held one raster_opacity for whichever
# raster the view showed: it must still land on the state's current raster. The render path
# lives in the MeshLab executable, which a Qt test cannot link, so this cannot be a ctest.
#
# Run it with a real GPU and a real window server; QT_QPA_PLATFORM=offscreen gives no QRhi:
#
#     build-release/MeshLab.app/Contents/MacOS/MeshLab \
#         --generate-docs tests/render_probes/raster_opacity
import json, os
import _meshlab as ml

W = H = 160

ok = True
def check(label, condition):
    global ok
    ok = ok and condition
    print("  %-66s %s" % (label, "ok" if condition else "FAILED"))


def find_fixture(name):
    here = os.path.abspath(os.getcwd())
    while True:
        candidate = os.path.join(here, "tests", "sample_mesh", name)
        if os.path.exists(candidate):
            return candidate
        parent = os.path.dirname(here)
        if parent == here:
            raise SystemExit("cannot find tests/sample_mesh/%s above %s" % (name, os.getcwd()))
        here = parent


def diff(a, b):
    return sum(abs(a[i] - b[i]) for i in range(len(a))) / len(a)


ms = ml.MeshSet()
ms.load_project(os.path.join(find_fixture("gargoyle_small"), "gargoyle.mlp"))
print("raster opacity: %d rasters" % ms.raster_number())


def render(index, extra):
    state = {"view_mode": "RasterImage", "current_raster_index": index}
    state.update(extra)
    return bytes(ms.render_snapshot(json.dumps(state), W, H))


# The legacy key goes to the state's current raster. Each snapshot puts the view's own state back
# afterwards, so every call also round-trips raster_opacities through export and import.
opaque = render(0, {"raster_opacity": 1.0})
clear = render(0, {"raster_opacity": 0.0})
default = render(0, {"raster_opacities": []})
print("  mean |opaque - clear| %.1f  |default - opaque| %.1f  |default - clear| %.1f"
      % (diff(opaque, clear), diff(default, opaque), diff(default, clear)))
check("opacity 1 and 0 draw differently", diff(opaque, clear) > 5)
check("the default (0.75) is nearer opaque than clear", diff(default, opaque) < diff(default, clear))
check("an unlisted raster is drawn at the default",
      diff(render(0, {"raster_opacities": [{"raster_id": "999999", "opacity": 0.0}]}), default) < 0.5)
# Per raster: raster 1 set to 0 is not raster 1 at its default.
check("a second raster has its own opacity",
      diff(render(1, {"raster_opacity": 0.0}), render(1, {})) > 5)
try:
    render(0, {"raster_opacities": [{"raster_id": 7}]})
    check("a malformed raster_opacities entry is refused", False)
except RuntimeError:
    check("a malformed raster_opacities entry is refused", True)

print("\nRESULT:", "all checks passed" if ok else "FAILURES ABOVE")


def generate(*args, **kwargs):
    return None
