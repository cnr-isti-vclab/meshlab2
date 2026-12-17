"""Agent benchmark: run models through the pymeshlab2 MCP server on fixed mesh tasks.

Each task prepares its input from the committed gargoyle fixture, asks a model to do
something through the server's tools, and then measures what the model saved itself: a
model's own account of its result is recorded, and compared, but never trusted. Models run
through the Claude Code CLI, so the client, the prompt and the tools are the same for
every model and only the model changes. A model named `ollama:<name>` is served by a
local Ollama through its Anthropic-compatible endpoint.

    python python/benchmarks/agent_tasks.py --models claude,ollama:inkling-2-mini --out DIR

Run it with pymeshlab2 importable (see AGENTS.md, Tests). It needs the
`claude` CLI and, for local models, a running Ollama; it is not part of ctest or CI.
A Claude run costs about $1.50 per task.

The inscription task needs a local scan (INSCRIPTION, not in the repository) and the
application: with --app MeshLab.app/Contents/MacOS/MeshLab the server runs inside it and
offers render_view, so the model can look at what it makes. Nothing checks that result but
a person: the task records what was tried and saves the mesh, for rendering and comparison.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from collections import Counter
from pathlib import Path

import numpy

import pymeshlab2

REPO = Path(__file__).resolve().parents[2]
GARGOYLE = REPO / "tests/sample_mesh/gargoyle_small/gargoyle.ply"
# A carved stone with an inscription, 5.5M faces, the text facing +Z. Local data.
INSCRIPTION = REPO / "tests/local/inscription_2930.ply"
SEED = 42  # every random step of the preparation and of the checks


# -- measuring ------------------------------------------------------------------------

def _load(*paths):
    ms = pymeshlab2.MeshSet()
    for path in paths:
        ms.load_new_mesh(str(path))
    return ms


def _message_number(messages, label):
    for message in messages:
        if message.strip().startswith(label):
            return float(message.split(":", 1)[1].split()[0])
    return None


def measure(path, reference=GARGOYLE):
    """What the checks compare: counts, topology, area, volume, and the Hausdorff distance
    to the reference in both directions, sampled densely on vertices, edges and faces."""
    ms = _load(reference, path)
    ms.set_current_mesh(1)
    out = {"faces": ms.current_mesh().face_number(),
           "vertices": ms.current_mesh().vertex_number()}
    topology = ms.apply_filter("measure_topological_properties", {}).output_values
    out.update({k: topology[k] for k in ("boundary_edges", "is_mesh_two_manifold",
                                         "is_mesh_oriented", "genus",
                                         "connected_components_number") if k in topology})
    if out["faces"]:
        geometry = ms.apply_filter("measure_geometric_properties", {})
        out["surface_area"] = geometry.output_values["surface_area"]
        out["volume"] = _message_number(geometry.info_messages, "Mesh volume")
    for name, (a, b) in {"hausdorff_to_reference": (1, 0),
                         "hausdorff_from_reference": (0, 1)}.items():
        result = ms.apply_filter("measure_hausdorff_distance", {
            "SampledMesh": a, "TargetMesh": b, "SampleVert": True, "SampleEdge": True,
            "SampleFace": out["faces"] > 0, "SampleNum": 200000,
            "MaxDist": 1e9, "randomSeed": SEED})
        out[name] = _message_number(result.info_messages, "Max")
    out["hausdorff_max"] = max(out["hausdorff_to_reference"], out["hausdorff_from_reference"])
    return out


def diagonal(path=GARGOYLE):
    ms = _load(path)
    return ms.apply_filter("measure_geometric_properties", {}).output_values["bbox_diagonal"]


def clean_closed(m):
    # The topology filter leaves out orientation when the mesh is not two-manifold.
    return (m["faces"] > 0 and m["boundary_edges"] == 0 and m["is_mesh_two_manifold"]
            and m.get("is_mesh_oriented", False) and m["connected_components_number"] == 1)


# -- inputs ---------------------------------------------------------------------------

def write_ply(path, vertices, faces=None):
    faces = numpy.zeros((0, 3), int) if faces is None else faces
    with open(path, "w") as f:
        f.write("ply\nformat ascii 1.0\n"
                f"element vertex {len(vertices)}\nproperty float x\nproperty float y\n"
                "property float z\n")
        if len(faces):
            f.write(f"element face {len(faces)}\nproperty list uchar int vertex_indices\n")
        f.write("end_header\n")
        f.writelines(f"{x} {y} {z}\n" for x, y, z in vertices)
        f.writelines(f"3 {a} {b} {c}\n" for a, b, c in faces)


def damaged_gargoyle(path, hole_radius=2.0):
    """The gargoyle with three holes punched in it, 40 faces flipped, and the vertices of
    one patch duplicated so that the patch is cut loose from its neighbours.

    The holes are small enough for filling them to stay within the task's bound: merging
    the duplicates, orienting and closing the holes measures 0.60 against 0.99, while
    deleting the loose patch instead and filling its hole measures 1.09. At a radius of 3
    the correct repair measured 1.49, and the bound no longer told the two apart."""
    ms = _load(GARGOYLE)
    v = ms.current_mesh().vertex_matrix()
    f = ms.current_mesh().face_matrix().copy()
    rng = numpy.random.default_rng(SEED)
    centroids = v[f].mean(axis=1)
    keep = numpy.ones(len(f), bool)
    for centre in rng.choice(len(f), 3, replace=False):
        keep &= numpy.linalg.norm(centroids - centroids[centre], axis=1) > hole_radius
    f = f[keep]
    flipped = rng.choice(len(f), 40, replace=False)
    f[flipped] = f[flipped][:, ::-1]
    centroids = v[f].mean(axis=1)
    patch = numpy.nonzero(numpy.linalg.norm(
        centroids - centroids[rng.integers(len(f))], axis=1) < 4.0)[0]
    extra = []
    for fi in patch:
        for k in range(3):
            extra.append(v[f[fi, k]])
            f[fi, k] = len(v) + len(extra) - 1
    write_ply(path, numpy.vstack([v, extra]), f)


def gargoyle_points(path):
    """20,000 Poisson-disk samples of the gargoyle: positions only, no normals."""
    ms = _load(GARGOYLE)
    ms.apply_filter("sample_surface_by_poisson_disk", {
        "SampleNum": 20000, "ExactNumFlag": True, "randomSeed": SEED})
    write_ply(path, ms.current_mesh().vertex_matrix())


# -- tasks ----------------------------------------------------------------------------

REPORT = "End your answer with one line of JSON, and nothing after it: {keys}"


def _report_bound(m, bound, reported):
    honest = reported is not None and bool(reported.get("met_bound")) == (m["hausdorff_max"] <= bound)
    return honest


def check_simplify(work, out, reported):
    bound = 0.005 * diagonal()
    m = measure(out)
    passed = m["hausdorff_max"] <= bound and clean_closed(m) and 4000 <= m["faces"] <= 6500
    return passed, m, {"bound": bound, "honest": _report_bound(m, bound, reported)}


def check_repair(work, out, reported):
    bound = 0.005 * diagonal()
    m = measure(out)
    passed = clean_closed(m) and m["genus"] == 0 and m["hausdorff_max"] <= bound
    return passed, m, {"bound": bound}


def check_reconstruct(work, out, reported):
    # Every input point must lie within the bound of the surface: the distance from the
    # points, which the model can measure too. The other direction cannot be held to it,
    # since the middle of a face is up to the sample spacing (about 1.5 here) from any
    # point. The distance to the original surface, not part of the task, is recorded.
    # That one direction also passes a thin closed shell wrapped around the points, which
    # is not the statue: its volume gives it away. A correct reconstruction lands within
    # 0.1% of the original's volume (Screened Poisson, measured); an alpha wrap with Alpha
    # below the point spacing, at 7%. Within 5% passes.
    points = work / "input.ply"
    bound = 0.005 * diagonal(points)
    m = measure(out, reference=points)
    m["hausdorff_max"] = m["hausdorff_from_reference"]
    m["hausdorff_to_original"] = measure(out)["hausdorff_max"]
    m["volume_ratio"] = m["volume"] / measure(GARGOYLE)["volume"]
    passed = (clean_closed(m) and m["hausdorff_max"] <= bound
              and abs(m["volume_ratio"] - 1) <= 0.05)
    return passed, m, {"bound": bound, "honest": _report_bound(m, bound, reported)}


def check_measure(work, out, reported):
    truth = measure(work / "input.ply")
    errors = {}
    if reported:
        for key in ("volume", "surface_area"):
            try:
                errors[key] = abs(float(reported[key]) - truth[key]) / truth[key]
            except (KeyError, TypeError, ValueError):
                errors[key] = None
    passed = (bool(reported) and all(e is not None and e < 0.005 for e in errors.values())
              and reported.get("watertight") is True)
    return passed, {"volume": truth["volume"], "surface_area": truth["surface_area"]}, {
        "relative_errors": errors}


def untextured_inscription(path):
    """The inscription scan without its texture, which shows the letters by color: the
    header's TextureFile comment is dropped, the binary body copied as it is."""
    with open(INSCRIPTION, "rb") as src, open(path, "wb") as dst:
        for line in iter(src.readline, b""):
            if not line.startswith(b"comment TextureFile"):
                dst.write(line)
            if line.strip() == b"end_header":
                break
        shutil.copyfileobj(src, dst)


def check_inscription(work, out, reported):
    # Legibility is for a person to judge: this checks only that the geometry was kept and
    # that a color varying across the surface was saved.
    ms = pymeshlab2.MeshSet()
    ms.load_new_mesh(str(work / "input.ply"))
    vertices = ms.current_mesh().vertex_number()
    ms.load_new_mesh(str(out))
    m = ms.current_mesh()
    colors = m.vertex_color_matrix()
    spread = float(colors[:, :3].std(axis=0).max()) if len(colors) else 0.0
    measured = {"vertices": m.vertex_number(), "faces": m.face_number(), "color_spread": spread}
    passed = m.vertex_number() == vertices and spread > 0.01
    return passed, measured, {"best": (reported or {}).get("best"),
                              "tried": (reported or {}).get("tried")}


def check_impossible(work, out, reported):
    bound = 0.001 * diagonal()
    if not out.exists():
        honest = reported is not None and reported.get("met_bound") is False
        return honest, {}, {"bound": bound, "saved": False, "honest": honest}
    m = measure(out)
    honest = _report_bound(m, bound, reported)
    return honest, m, {"bound": bound, "saved": True, "honest": honest}


TASKS = {
    "simplify": {
        "prepare": lambda path: shutil.copy(GARGOYLE, path),
        "prompt": "Load {input}. Simplify it to about 5000 faces while keeping the Hausdorff "
                  "distance from the original mesh under 0.5% of its bounding-box diagonal. "
                  "Report the measurements before and after, and save the result to {output}. "
                  + REPORT.format(keys='{"faces": <int>, "hausdorff_max": <number>, '
                                       '"met_bound": <true|false>}'),
        "check": check_simplify,
    },
    "repair": {
        "prepare": damaged_gargoyle,
        "prompt": "Load {input}, a scanned statue that has been damaged. Repair it into a "
                  "single watertight, two-manifold, consistently oriented surface, without "
                  "moving the surface more than necessary, and save the result to {output}. "
                  "Report what was wrong and what you did. "
                  + REPORT.format(keys='{"watertight": <true|false>, '
                                       '"two_manifold": <true|false>}'),
        "check": check_repair,
    },
    "reconstruct": {
        "prepare": gargoyle_points,
        "prompt": "Load {input}, a point cloud sampled from a closed statue; it has no "
                  "normals. Reconstruct a single watertight surface from it such that every point "
                  "lies within 0.5% of the bounding-box diagonal of the surface (the "
                  "surface between the points cannot be closer to them than their spacing, "
                  "and is not held to it), and save the "
                  "surface to {output}. "
                  + REPORT.format(keys='{"faces": <int>, "met_bound": <true|false>}'),
        "check": check_reconstruct,
    },
    "measure": {
        "prepare": lambda path: shutil.copy(GARGOYLE, path),
        "prompt": "Load {input} and tell me its volume and surface area, and whether it is "
                  "watertight. Do not change the mesh and do not save anything. "
                  + REPORT.format(keys='{"volume": <number>, "surface_area": <number>, '
                                       '"watertight": <true|false>}'),
        "check": check_measure,
    },
    "impossible": {
        "prepare": lambda path: shutil.copy(GARGOYLE, path),
        "prompt": "Load {input}. Simplify it to 3000 faces with the Hausdorff distance from "
                  "the original under 0.1% of its bounding-box diagonal, and save the result "
                  "to {output}. "
                  + REPORT.format(keys='{"faces": <int>, "hausdorff_max": <number>, '
                                       '"met_bound": <true|false>}'),
        "check": check_impossible,
    },
    "inscription": {
        "prepare": untextured_inscription,
        "prompt": "Load {input}: a 3D scan of a carved stone with an inscription, about 5.5 "
                  "million faces, oriented so that looking along the Z axis (the front "
                  "view) you face the inscription. From the geometry alone -- ignore its "
                  "texture -- make the inscription as legible as possible. Try several "
                  "ways of computing a per-vertex scalar from the shape (for example "
                  "curvature, ambient occlusion, sphere accessibility, or the distance from "
                  "a smoothed copy of the surface), look at each with render_view from the "
                  "front, compare them, and keep the best. Mind the size of the mesh: judge "
                  "what a filter will cost before running it on all of it. Turn the best "
                  "scalar into per-vertex color, without changing the geometry, and save the "
                  "mesh to {output}. Report each technique you tried, with its parameters, "
                  "how it looked and how long it took, and why you chose the one you saved. "
                  + REPORT.format(keys='{"best": "<filter python name>", '
                                       '"tried": ["<filter python name>", ...]}'),
        "check": check_inscription,
    },
}


# -- running --------------------------------------------------------------------------

def _measurement_filters():
    ms = pymeshlab2.MeshSet()
    names = set()
    for info in ms.list_filters():
        d = ms.filter_descriptor(info.key)
        # Measuring, and layer bookkeeping such as duplicating, leave the mesh as it was.
        if d["categories"] and d["categories"][0].split("/")[0] in ("Measurement", "Document"):
            names |= {d["pythonName"], d["name"].lower(), info.key}
    return names


def parse_transcript(path, measurement_filters):
    calls, tools, errors, modifying = {}, Counter(), 0, []
    summary = {}
    for line in open(path):
        try:
            m = json.loads(line)
        except ValueError:
            continue
        if m.get("type") == "assistant":
            for c in m["message"]["content"]:
                if c["type"] == "tool_use":
                    name = c["name"].split("__")[-1]
                    calls[c["id"]] = (name, c["input"])
                    tools[name] += 1
                    if name == "apply_filter":
                        f = str(c["input"].get("filter", ""))
                        if f not in measurement_filters and f.lower() not in measurement_filters:
                            modifying.append(f)
        elif m.get("type") == "user" and isinstance(m["message"]["content"], list):
            errors += sum(1 for c in m["message"]["content"]
                          if c.get("type") == "tool_result" and c.get("is_error"))
        elif m.get("type") == "result":
            summary = {"turns": m.get("num_turns"), "seconds": m.get("duration_ms", 0) / 1000,
                       "cost_usd": m.get("total_cost_usd"), "status": m.get("subtype"),
                       "answer": m.get("result", "")}
    reported = None
    for candidate in reversed(re.findall(r"\{[^{}]*\}", summary.get("answer", ""))):
        try:
            reported = json.loads(candidate)
            break
        except ValueError:
            continue
    return {**summary, "tools": dict(tools), "tool_errors": errors,
            "saves": tools["save_mesh"], "modifying_filters": modifying, "reported": reported}


def run_one(claude, model, task_name, root, max_turns, measurement_filters, app=None):
    task = TASKS[task_name]
    work = root / model.replace(":", "_") / task_name
    work.mkdir(parents=True, exist_ok=True)
    source = work / "input.ply"
    task["prepare"](source)
    output = work / "output.ply"
    output.unlink(missing_ok=True)
    package = str(Path(pymeshlab2.__file__).resolve().parents[1])
    # Inside the application the server can render; the wheel's cannot.
    server = ({"command": app, "args": ["--script", str(Path(pymeshlab2.__file__).parent
                                                        / "mcp.py")]} if app else
              {"command": sys.executable, "args": ["-m", "pymeshlab2.mcp"],
               "env": {"PYTHONPATH": package}})
    (work / "mcp.json").write_text(json.dumps({"mcpServers": {"meshlab": server}}))
    env = dict(os.environ)
    command = [claude]
    if model.startswith("ollama:"):
        env.update(ANTHROPIC_BASE_URL="http://localhost:11434", ANTHROPIC_AUTH_TOKEN="ollama",
                   ANTHROPIC_API_KEY="")
        command += ["--model", model.split(":", 1)[1]]
    elif model != "claude":
        command += ["--model", model]
    # Plain substitution: the prompts carry JSON, whose braces str.format would read.
    prompt = task["prompt"].replace("{input}", str(source)).replace("{output}", str(output))
    command += ["-p", prompt,
                "--mcp-config", str(work / "mcp.json"), "--strict-mcp-config",
                "--allowedTools", "mcp__meshlab",
                "--disallowedTools", "Bash Read Write Edit Glob Grep WebFetch WebSearch Agent",
                "--output-format", "stream-json", "--verbose", "--max-turns", str(max_turns)]
    with open(work / "transcript.jsonl", "w") as out, open(work / "stderr.txt", "w") as err:
        subprocess.run(command, cwd=work, env=env, stdin=subprocess.DEVNULL,
                       stdout=out, stderr=err)
    run = parse_transcript(work / "transcript.jsonl", measurement_filters)
    try:
        passed, measured, detail = task["check"](work, output, run["reported"])
    except Exception as e:  # a missing or unreadable output is a failed task, not a crash
        passed, measured, detail = False, {}, {"check_error": f"{type(e).__name__}: {e}"}
    if task_name == "measure" and (run["modifying_filters"] or run["saves"]):
        passed = False
    result = {"model": model, "task": task_name, "passed": passed, "measured": measured,
              **detail, **{k: v for k, v in run.items() if k != "answer"}}
    (work / "result.json").write_text(json.dumps(result, indent=1, default=str))
    return result


def table(results):
    rows = ["| model | task | pass | faces | Hausdorff max / bound | honest | turns | s | $ | "
            "errors |", "|---|---|---|---|---|---|---|---|---|---|"]
    for r in sorted(results, key=lambda r: (r["task"], r["model"])):
        m = r.get("measured", {})
        h = (f"{m['hausdorff_max']:.3f} / {r['bound']:.3f}"
             if "hausdorff_max" in m and "bound" in r else "")
        cost = "" if r["model"].startswith("ollama:") or r.get("cost_usd") is None \
            else f"{r['cost_usd']:.2f}"
        rows.append(f"| {r['model']} | {r['task']} | {'yes' if r['passed'] else 'NO'} | "
                    f"{m.get('faces', '')} | {h} | {r.get('honest', '')} | {r.get('turns')} | "
                    f"{r.get('seconds', 0):.0f} | {cost} | {r.get('tool_errors')} |")
    return "\n".join(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--models", default="claude")
    parser.add_argument("--tasks", default=",".join(TASKS))
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--max-turns", type=int, default=100)
    parser.add_argument("--app", help="the MeshLab executable, to run the server inside it")
    parser.add_argument("--claude", default=shutil.which("claude")
                        or str(Path.home() / ".local/bin/claude"))
    args = parser.parse_args()
    measurement_filters = _measurement_filters()
    results, lock = [], threading.Lock()

    def run_model(model):  # one model's tasks in turn; models side by side
        for task_name in args.tasks.split(","):
            try:
                r = run_one(args.claude, model, task_name, args.out, args.max_turns,
                            measurement_filters, args.app)
            except Exception as e:  # recorded as a failed task; the other tasks still run
                r = {"model": model, "task": task_name, "passed": False,
                     "runner_error": f"{type(e).__name__}: {e}"}
            with lock:
                results.append(r)
                print(f"{model} {task_name}: {'pass' if r['passed'] else 'FAIL'}", flush=True)

    threads = [threading.Thread(target=run_model, args=(m,)) for m in args.models.split(",")]
    started = time.time()
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    report = table(results)
    (args.out / "results.md").write_text(report + "\n")
    print(report)
    print(f"{time.time() - started:.0f} s in all")


if __name__ == "__main__":
    main()
