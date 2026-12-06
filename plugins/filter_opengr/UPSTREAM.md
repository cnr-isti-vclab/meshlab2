# OpenGR integration

*Align Layer to Reference by Super4PCS (OpenGR)* and *Align Sets by Super4PCS (OpenGR)* run the
matching of [OpenGR](https://github.com/STORM-IRIT/OpenGR) (Apache-2.0), the library of 4PCS
(Aiger, Mitra and Cohen-Or 2008) and Super4PCS (Mellado, Aiger and Mitra 2014), from the
submodule `external/opengr`, whose gitlink is the exact upstream revision.

Only the header-only matching (`src/gr`) is used, with Eigen from vcpkg. OpenGR's own I/O, its
applications and its CMake package are not built. `OpenGR_USE_OPENMP` is not defined: the
matching runs on one thread, which on the default 200 samples takes a fraction of a second.

What the plugin adds around the library:

- **Document space.** Every layer's points are taken through its matrix (normals through its
  inverse transpose), and the matrix OpenGR returns is a correction composed onto the moving
  layers' matrices, as the Open3D aligners do. Which layers move and which are the reference is
  `AlignmentLayers` (`src/plugins/alignmentlayers.h`), shared with Open3D.
- **Checks only on data that exists.** The normal and color checks of the pair filter run only
  when every layer has normals, or colors; otherwise they would compare against zero vectors.
- **The reference is OpenGR's P.** The bases are drawn from P and sought in Q, and the matrix moves
  Q onto P: the moving layers are Q. OpenGR (and CGAL's wrapper) advise the smaller set as P.
- **Reproducibility.** OpenGR's `randomSeed` comes from the filter's; a run that the time limit
  ends depends on the machine's speed, and the log says when that happened.

Updating: move the submodule, rebuild, and run `FilterTests::openGRAlignsRangeMaps`.
