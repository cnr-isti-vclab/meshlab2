MeshLab Python API
=====================

MeshLab is a mesh processing application with an embedded Python console.
This documentation covers the embedded Python environment and the public
``pymeshlab2`` facade backed by the private ``_meshlab`` module.

For a practical overview of the in-app Python environment, see
:doc:`python_scripting`.

The documentation is shared on purpose: the core Python API is the
``pymeshlab2.MeshSet`` interface and the filter set built on top of it. MeshLab
adds desktop-specific conveniences such as the predefined live ``ms`` object and
the ``mlgui`` helper for view snapshots and render-state access.

.. toctree::
   :maxdepth: 2
   :caption: API Reference

   python_scripting
   api/meshset
   api/mlgui
   api/filters
   expressions
   texture_metrics
   api/types

.. toctree::
   :maxdepth: 1
   :caption: Examples

   examples/first_steps

.. toctree::
   :maxdepth: 1
   :caption: Development

   building

Design documents describing the internal architecture are available at
`docs/design/ <https://github.com/cnr-isti-vclab/meshlab2/tree/main/docs/design>`_.
