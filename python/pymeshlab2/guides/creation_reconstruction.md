# Choosing a reconstructor (Creation/Reconstruction)

**What the input carries makes the first cut.**
- **Oriented normals required:** Screened Poisson, Smooth Signed Distance, Poisson (CGAL), Marching Cubes (APSS and RIMLS), the three Ball Pivoting filters, Kinetic Partition. A cloud without normals needs *Compute Point Cloud Normals* (any backend), then *Orient Point Cloud Normals*. Inconsistently oriented normals spoil all of these without an error.
- **Positions only:** Alpha Wrapping, Alpha Shape, Voronoi Filtering, Advancing Front, Scale Space, Convex Hull.
- **Aligned range scans**, not one cloud: Volumetric Merging, Zippering.

**What the result must be makes the second.**
- **Approximating and watertight:** Screened Poisson, Smooth Signed Distance, Poisson (CGAL). They fit a smooth closed surface through noise and across gaps; where the data runs out they invent surface, which *Trim Surface by Scalar Isovalue* on the density they store removes. They can also close small separate blobs where the data is sparse: remove those by size (*Remove Isolated Components by Diameter*) rather than giving up the reconstruction.
- **Watertight without normals:** Alpha Wrapping. The surface lies outside the points by *Offset*, so no fit is closer than that; a smaller *Alpha* follows concavities at a cost in faces and time. With *Alpha* near the point spacing or below it, the ball slips between the points and wraps them as a thin hollow shell: closed and close to every point, but not the solid. Its volume gives it away. The fallback when normals cannot be oriented reliably: thin parts, heavy noise.
- **Interpolating:** Ball Pivoting, Alpha Shape, Voronoi Filtering, Advancing Front. Every vertex is an input point, so noise stays in; where the sampling is thin they leave holes and non-manifold spots, and a watertight result needs repair afterwards.
- Scale Space approximates by moving the points before meshing them; Kinetic Partition is piecewise planar, for buildings and rooms, not organic shapes.

**A first try** for a closed object from a bare cloud: compute normals, orient them, Screened Poisson.

**To check the result**, run *Measure Hausdorff Distance* with the points as *Sampled mesh* and the surface as *Target mesh*. The reverse direction stays near the point spacing for any surface, and *Measure Chamfer Distance* scores an interpolating result zero by construction.
