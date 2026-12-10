"""Build a block with nine known-radius carvings, clean and noisy.

    python sphere_accessibility.py --output /tmp/accessibility/fixture.mlp
    python sphere_accessibility.py --output /tmp/accessibility/fixture.mlp --measure

The columns use radii 0.50, 0.80 and 1.10. Rows at y=5, 0.35 and -5
are spherical bowls, blind cylindrical bores and toroidal grooves. The torus
major radius is 1.70. Lengths are in model units. Cutter surfaces and the
remeshed result are approximations to those continuous shapes.

The optional report compares the face-barycenter accessibility with each
nominal cutter radius, on clean-surface patches away from the rims and floors.
The noisy copy retains the clean mesh's face ordering. The project is saved
before measuring, so it remains an input for independent experiments.
"""

from __future__ import annotations

import argparse
from math import hypot, tau
from pathlib import Path
from random import Random
from statistics import median

import pymeshlab2


def main(argv: list[str] | None = None) -> Path:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--output", type=Path, default=Path("sphere_accessibility_test/sphere_accessibility.mlp"),
                        help="project path, with mesh files saved alongside it")
    parser.add_argument("--edge-length", type=float, default=0.12,
                        help="target remeshing edge length in model units")
    parser.add_argument("--noise", type=float, default=0.01,
                        help="maximum absolute displacement per coordinate")
    parser.add_argument("--seed", type=int, default=42, help="noise seed")
    parser.add_argument("--measure", action="store_true", help="print accessibility comparisons")
    args = parser.parse_args(argv)
    if args.edge_length <= 0 or args.noise < 0:
        parser.error("edge length must be positive and noise must be non-negative")

    radii = (0.50, 0.80, 1.10)
    columns = (-7.5, 0.0, 7.5)
    bowl_y, bore_y, groove_y = 5.0, 0.35, -5.0
    torus_major_radius = 1.7

    fixture = pymeshlab2.MeshSet()

    fixture.create_hexahedron(size=1.0)
    fixture.scale(axisX=23.0, axisY=16.0, axisZ=4.0, uniformFlag=False)
    fixture.translate(axis=(0.0, 0.0, -2.0))  # Plate top at z=0, bottom at z=-4

    for x, radius in zip(columns, radii):
        fixture.create_sphere(radius=radius, subdiv=4)
        fixture.translate(axis=(x, bowl_y, 0.08 * radius))

        fixture.create_cylinder(
            radius=radius, height=3.75 * radius,
            axis=(0.0, 0.0, 1.0), sides=96, stacks=16,
        )
        fixture.translate(axis=(x, bore_y, -0.875 * radius))

        fixture.create_torus(
            h_radius=torus_major_radius, v_radius=radius,
            h_subdiv=96, v_subdiv=48,
        )
        fixture.translate(axis=(x, groove_y, 0.09 * radius))

    cutters = range(1, fixture.mesh_number())
    expression = "0 - (" + " | ".join(map(str, cutters)) + ")"
    clean = fixture.mesh_csg_expression_trueform(expression=expression).new_mesh_indices[0]

    for i in range(clean):
        fixture.set_mesh_visibility(i, False)
    fixture.remove_hidden_mesh_layers()
    fixture.set_current_mesh(0)
    fixture.rename_current_mesh_layer(newName="Accessibility clean")
    fixture.remesh_isotropically_vcglib(
        TargetLen=args.edge_length, Iterations=8, FeatureDeg=35.0,
    )

    noisy = fixture.duplicate_current_layer().new_mesh_indices[0]
    fixture.set_current_mesh(noisy)
    fixture.rename_current_mesh_layer(newName="Accessibility noisy")
    # A smooth noise field moves nearby vertices together, including at the cut rims.
    rng = Random(args.seed)
    waves = ((0.55, "9*x-7*y+4*z"), (0.30, "-14*x+5*y+11*z"), (0.15, "18*x+16*y-7*z"))
    coordinates = {}
    for axis in "xyz":
        terms = [f"{weight}*sin({phase}+{rng.uniform(0, tau)})" for weight, phase in waves]
        coordinates[axis] = f"{axis}+{args.noise}*({' + '.join(terms)})"
    fixture.compute_vertex_coordinates_by_expression(**coordinates)

    fixture.set_mesh_visibility(noisy, False)
    fixture.set_current_mesh(0)
    project = args.output
    fixture.save_project(str(project))
    print(f"Saved clean and noisy meshes to {project}")

    # Measure after saving so the project on disk remains an unmeasured input.
    if args.measure:
        # Pair faces by index and choose patches using their clean barycenters.
        mesh = fixture.mesh(0)
        vertices = mesh.vertex_matrix()
        sample_faces = {}
        for i, face in enumerate(mesh.face_matrix()):
            a, b, c = (vertices[j] for j in face)
            x, y, z = ((a[k] + b[k] + c[k]) / 3 for k in range(3))
            for column, radius in zip(columns, radii):
                dx = x - column
                bowl_distance = hypot(dx, y - bowl_y)
                bore_distance = hypot(dx, y - bore_y)
                ring_distance = hypot(dx, y - groove_y)
                if bowl_distance < 0.9 * radius and -radius < z < -0.20 * radius:
                    sample_faces.setdefault(("Bowl", radius), []).append(i)
                elif (0.85 * radius < bore_distance < 1.05 * radius
                      and -1.60 * radius < z < -0.35 * radius):
                    sample_faces.setdefault(("Bore wall", radius), []).append(i)
                elif (abs(ring_distance - torus_major_radius) < 0.9 * radius
                      and -radius < z < -0.20 * radius):
                    sample_faces.setdefault(("Groove", radius), []).append(i)
        for layer in (0, noisy):
            fixture.set_current_mesh(layer)
            fixture.compute_sphere_accessibility(mode="global", maxRadius=1.5)
            mesh = fixture.current_mesh()
            values = mesh.face_scalar_array("sphere_accessibility")
            print(f"\n{mesh.label()}   nominal  median  median abs error  faces")
            for (shape, nominal), indices in sorted(sample_faces.items()):
                measured = [values[i] for i in indices]
                error = median(abs(v - nominal) for v in measured)
                print(f"{shape:9} {nominal:7.3f} {median(measured):7.3f} {error:17.4f} {len(indices):6}")
        fixture.set_current_mesh(0)

    return project


if __name__ == "__main__":
    main()
