from pathlib import Path

import pymeshlab2 as mod


SAMPLE_MESH = Path(__file__).resolve().parents[2] / "tests/data/simple.off"


def test_current_mesh_exposes_geometry_as_numpy_arrays():
    meshset = mod.MeshSet()
    meshset.load_new_mesh(str(SAMPLE_MESH))
    mesh = meshset.current_mesh()

    assert isinstance(mesh, mod.Mesh)
    assert mesh.id() == meshset.current_mesh_id()
    assert meshset.mesh(meshset.current_mesh_index()).id() == mesh.id()
    assert mesh.vertex_matrix().shape == (mesh.vertex_number(), 3)
    assert mesh.face_matrix().shape == (mesh.face_number(), 3)
    assert mesh.vertex_normal_matrix().shape == (mesh.vertex_number(), 3)
    assert mesh.face_normal_matrix().shape == (mesh.face_number(), 3)


def test_mesh_reads_scalars_by_name():
    import numpy as np
    import pytest

    meshset = mod.MeshSet()
    meshset.load_new_mesh(str(SAMPLE_MESH))
    meshset.apply_filter("compute_vertex_scalar_by_expression", {"q": "x", "name": "height"})
    # An expression reads a scalar by its name: height is the current one here.
    meshset.apply_filter("compute_vertex_scalar_by_expression", {"q": "2*height", "name": "twice"})
    mesh = meshset.current_mesh()

    assert mesh.current_scalar_name() == "twice"
    assert mesh.scalar_names() == ["twice", "height"]
    x = mesh.vertex_matrix()[:, 0]
    assert np.allclose(mesh.vertex_scalar_array(), 2 * x)
    assert np.allclose(mesh.vertex_scalar_array("twice"), 2 * x)
    assert np.allclose(mesh.vertex_scalar_array("height"), x)
    assert mesh.scalar_names("face") == []
    assert mesh.current_scalar_name("face") == ""
    with pytest.raises(ValueError, match="no vertex scalar is called 'missing'; there are: twice, height"):
        mesh.vertex_scalar_array("missing")
    with pytest.raises(ValueError):
        mesh.scalar_names("corner")


def test_mesh_keeps_its_meshset_alive():
    import gc

    def loaded():
        meshset = mod.MeshSet()
        meshset.load_new_mesh(str(SAMPLE_MESH))
        return meshset

    # The MeshSet is a temporary: the Mesh must keep it, and its document, alive.
    mesh = loaded().current_mesh()
    other = loaded().mesh(0)
    gc.collect()
    assert mesh.vertex_matrix().shape == (mesh.vertex_number(), 3)
    assert other.face_number() == mesh.face_number()
