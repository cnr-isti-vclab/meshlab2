# Back lighting of the fill: Same lights a surface from the light and alike from the opposite one, Dimmed
# from the opposite one at half the intensity, Fancy as Same in two tones (bluish for the light, pinkish
# for the opposite one) so the side a surface shows can be read from its colour. Decided in the fill shaders, on the GPU: a probe, not a ctest.
#
# Run it with a real GPU and a real window server (QT_QPA_PLATFORM=offscreen gives no QRhi):
#
#     build-release/MeshLab.app/Contents/MacOS/MeshLab \
#         --generate-docs tests/render_probes/back_lighting
import json, os
import _meshlab as ml

BARE = {"show_trackball_gizmo": False, "show_axis_gizmo": False, "show_view_cameras": False,
        "scene_background_top_color": [0, 0, 0, 255], "scene_background_bottom_color": [0, 0, 0, 255]}
W = H = 200
DIMMED, SAME, FANCY = 0, 1, 2


def render(ms, back, distance, shading=0):
    """The sphere from `distance` along the view axis (inside it when smaller than its radius), white."""
    modes = [{"mesh_id": str(ms.mesh_id(0)),
              "settings": {"show_wire": False, "fill_back_lighting": back, "fill_backface_culling": False,
                           "fill_color": [255, 255, 255, 255],
                           "fill_plain": {"color_source": 0, "shading": shading}}}]
    tb = {"center": [0, 0, 0], "radius": 0.5, "distance": distance, "fov_y_degrees": 60.0}
    state = {"trackball": tb, "render_settings": BARE, "mesh_render_modes": modes}
    return bytes(ms.render_snapshot(json.dumps(state), W, H))


def mean_rgb(buf):
    px = [(buf[i], buf[i + 1], buf[i + 2]) for i in range(0, len(buf), 4) if buf[i] + buf[i + 1] + buf[i + 2] > 20]
    n = float(max(1, len(px)))
    return [sum(p[c] for p in px) / n for c in range(3)], len(px)


ok = True
def check(label, cond):
    global ok
    print("  [%s] %s" % ("PASS" if cond else "FAIL", label))
    ok = ok and cond


ms = ml.MeshSet()
ms.apply_filter("create_sphere")
ms.apply_filter("normalize_reference_frame")

# From inside the sphere every surface turns its back to the viewer and to a headlight.
# Ambient 0.18 plus a diffuse half as strong puts Dimmed at about 0.6 of Same there; ambient alone, the
# old dark back, would be about 0.2.
dimmed, _ = mean_rgb(render(ms, DIMMED, 0.1))
same, _ = mean_rgb(render(ms, SAME, 0.1))
fancy, _ = mean_rgb(render(ms, FANCY, 0.1))
print("\n  inside: dimmed %s  same %s  fancy %s\n" % (dimmed, same, fancy))
check("dimmed: the back of a surface is lit, at half the diffuse of same",
      0.45 * sum(same) < sum(dimmed) < 0.8 * sum(same))
check("fancy: pinkish where only the opposite light reaches (red over blue, unlike same)",
      fancy[0] / fancy[2] > 1.15 * (same[0] / same[2]))

# From outside the surface faces the light, and fancy tints it the other way.
out_same, _ = mean_rgb(render(ms, SAME, 1.8))
out_fancy, _ = mean_rgb(render(ms, FANCY, 1.8))
print("  outside: same %s  fancy %s\n" % (out_same, out_fancy))
check("fancy: bluish where the light reaches (blue over red)",
      out_fancy[2] / out_fancy[0] > 1.15 * (out_same[2] / out_same[0]))
dimmed_out, _ = mean_rgb(render(ms, DIMMED, 1.8))
check("dimmed and same agree on a surface facing the light",
      all(abs(a - b) < 6 for a, b in zip(dimmed_out, out_same)))

# The same with flat shading, whose normal comes from the triangle rather than the vertices: the back of a
# surface must still be told from its front.
FLAT = 1
f_dimmed, _ = mean_rgb(render(ms, DIMMED, 0.1, FLAT))
f_same, _ = mean_rgb(render(ms, SAME, 0.1, FLAT))
f_fancy, _ = mean_rgb(render(ms, FANCY, 0.1, FLAT))
print("  flat, inside: dimmed %s  same %s  fancy %s\n" % (f_dimmed, f_same, f_fancy))
check("flat: dimmed lights the back of a surface at half", 0.45 * sum(f_same) < sum(f_dimmed) < 0.8 * sum(f_same))
check("flat: fancy tints it pink", f_fancy[0] / f_fancy[2] > 1.15 * (f_same[0] / f_same[2]))
f_out_dimmed, _ = mean_rgb(render(ms, DIMMED, 1.8, FLAT))
f_out_fancy, _ = mean_rgb(render(ms, FANCY, 1.8, FLAT))
check("flat: the front is lit under dimmed and blue under fancy",
      sum(f_out_dimmed) > 400 and f_out_fancy[2] > 1.15 * f_out_fancy[0])

print("\nRESULT:", "all checks passed" if ok else "FAILURES ABOVE")


def generate(*args, **kwargs):
    return None
