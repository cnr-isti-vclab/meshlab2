"""Union twenty colored cubes and round their concavities with an offset.

    python filleted_cubes.py --output /tmp/cubes/filleted.mlp
    python filleted_cubes.py --output /tmp/cubes/filleted.mlp --resolution 0.05

The project retains the Boolean union, outward offset and final surface.
Only the final layer is visible. The same resolution controls the offset grid
and the target edge length of isotropic remeshing, in model units.
"""

from __future__ import annotations

import argparse
from colorsys import hsv_to_rgb
from pathlib import Path
from random import Random

import pymeshlab2


def main(argv: list[str] | None = None) -> Path:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--output", type=Path, default=Path("cubes_fillet/cubes_fillet.mlp"),
                        help="project path, with mesh files saved alongside it")
    parser.add_argument("--resolution", type=float, default=0.04,
                        help="offset grid cell size and remeshing target edge length")
    parser.add_argument("--radius", type=float, default=0.20,
                        help="outward and inward offset distance")
    parser.add_argument("--seed", type=int, default=42, help="cube arrangement and color seed")
    args = parser.parse_args(argv)
    if args.resolution <= 0 or args.radius <= 0:
        parser.error("resolution and radius must be positive")

    ms = pymeshlab2.MeshSet()
    rng = Random(args.seed)
    hues = list(range(20))
    Random(args.seed + 1).shuffle(hues)

    # Overlapping cubes have independent rotations and distinct vertex colors.
    for i, hue in enumerate(hues):
        row, col = divmod(i, 5)
        ms.create_hexahedron(size=1.0)
        for axis in ("x", "y", "z"):
            ms.rotate(rotAxis=axis, angle=rng.uniform(-180.0, 180.0))
        ms.translate(axis=(
            0.70 * (col - 2) + rng.uniform(-0.07, 0.07),
            0.70 * (row - 1.5) + rng.uniform(-0.07, 0.07),
            rng.uniform(-0.25, 0.25),
        ))
        rgb = hsv_to_rgb(hue / len(hues), 0.72, 0.95)
        color = "#" + "".join(f"{round(c * 255):02x}" for c in rgb)
        ms.set_vertex_color(color1=color)

    union = ms.mesh_csg_expression_trueform(
        expression=" | ".join(map(str, range(len(hues)))),
    ).new_mesh_indices[0]

    # Keep a combined copy of the colored cube surfaces for the final transfer.
    ms.set_mesh_visibility(union, False)
    color_source = ms.merge_visible_layers(
        MergeVisible=True, DeleteLayer=True, MergeVertices=False,
    ).new_mesh_indices[0]
    ms.set_mesh_visibility(color_source, False)

    ms.set_current_mesh(0)
    ms.rename_current_mesh_layer(newName="Boolean union")

    def offset_current(distance: float, label: str) -> None:
        result = ms.remesh_uniformly_by_volumetric_resampling(
            Offset=distance, CellSize=args.resolution,
        )
        ms.set_current_mesh(result.new_mesh_indices[0])
        ms.remove_isolated_components_by_face_count(min_component_size=100)
        ms.close_holes(MaxHoleSize=150, NewFaceSelected=False)
        ms.rename_current_mesh_layer(newName=label)

    # Inset the outward offset itself to round concave corners and narrow pits.
    offset_current(args.radius, "Outward offset")
    offset_current(-args.radius, "Concave fillets")
    ms.remesh_isotropically_trueform(targetLength=args.resolution, iterations=3)
    ms.smooth_vertices_by_laplacian_vcglib(stepSmoothNum=2, cotangentWeight=False)
    ms.transfer_vertex_attributes_from_another_layer(
        sourceMesh=color_source, ColorTransfer=True, UpperBound=2 * args.radius,
    )

    ms.set_current_mesh(color_source)
    ms.remove_current_mesh_layer()
    final = ms.mesh_number() - 1
    ms.set_current_mesh(final)
    for i in range(ms.mesh_number()):
        ms.set_mesh_visibility(i, i == final)

    ms.save_project(str(args.output))
    print(f"Saved {ms.mesh_number()} layers to {args.output}")
    return args.output


if __name__ == "__main__":
    main()
