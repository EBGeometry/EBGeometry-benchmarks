EBGeometry benchmarks
=====================

`EBGeometry <https://ebgeometry.github.io/EBGeometry/>`__ answers geometric questions (the distance to a
solid, which side of it a point is on, where a ray first hits it, the nearest points of a cloud) about any solid
that can be described: meshes, point clouds, analytic shapes and their combinations, with the same code on
CPUs and GPUs. This site measures it against other open-source libraries on the questions they share, on
many machines: anyone can run the suite on their own computer and contribute the results.

Every comparison is made on one machine, in one run: how fast each library answers the same queries on the
same input, relative to EBGeometry's default configuration. Every answer is checked against a reference, so
that speed is only compared between libraries that computed the same thing.

.. raw:: html

   <div class="bench-grid"></div>

On the GPU, libraries are compared only on the same runtime, device, precision and compiler (see
:doc:`comparisons/gpu` and :doc:`comparisons/kokkos`):

.. raw:: html

   <div class="bench-grid" data-device="gpu"></div>

What each library covers
------------------------

The comparisons can only measure what two libraries have in common. Most of the libraries here are
specialists, built for one kind of query on one kind of geometry; EBGeometry covers them together, and
combinations no specialist answers, such as the distance to a mesh with analytic shapes cut from it. The
table lists what each library's documentation describes (*Mesh sign*: inside or outside; *CSG*: analytic
shapes and their combinations); a blank means it does not list it. All of them are header-only (CGAL with Boost's
headers, libigl with Eigen), except fcpw, which needs Eigen (cuBQL can also be built as a library), and ArborX, which is built on Kokkos.
*Written here*: ArborX has no closest-hit query for triangles; the benchmark
writes one from its ray traversal. *Exact*: CGAL decides inside or outside with exact predicates. *Mesh Booleans*:
CGAL computes the union, intersection and difference of closed meshes as a new mesh (its Boolean operations on meshes,
by corefinement, and with exact constructions on 3D Nef polyhedra), and answers queries on the resulting mesh; it does
not combine analytic shapes. *Copyleft module*: libigl's mesh Booleans (``igl::copyleft::cgal::mesh_boolean``, and
its ``CSGTree`` of meshes) are in its copyleft modules, through CGAL, and are not used here; its MPL-2.0 core has no
Booleans and no combinations of analytic shapes. libigl's points: k nearest neighbors on an octree (``igl::knn``).

.. list-table::
   :header-rows: 1
   :stub-columns: 1
   :class: bench-capabilities

   * -
     - Points
     - Mesh distance
     - Mesh sign
     - Mesh rays
     - CSG
     - GPU
   * - EBGeometry
     - ✓
     - ✓
     - ✓
     - ✓
     - ✓ (+ rays)
     - CUDA, HIP
   * - nanoflann
     - ✓
     -
     -
     -
     -
     -
   * - picoflann
     - ✓
     -
     -
     -
     -
     -
   * - kd3
     - ✓
     -
     -
     -
     -
     -
   * - fcpw
     -
     - ✓ (+ 2D)
     -
     - ✓
     - meshes
     - Slang
   * - TriangleMeshDistance
     -
     - ✓
     - ✓
     -
     -
     -
   * - tinybvh
     -
     -
     -
     - ✓
     -
     - ✓
   * - cuBQL
     - ✓
     - ✓
     - ✓ (point inside)
     - ✓
     -
     - CUDA, HIP
   * - ArborX
     - ✓
     - ✓ (unsigned)
     -
     - written here
     -
     - Kokkos (CUDA, HIP, SYCL)
   * - CGAL
     - ✓
     - ✓
     - ✓ (exact)
     - ✓
     - mesh Booleans
     -
   * - libigl
     - ✓ (k nearest)
     - ✓
     - ✓ (pseudonormal, winding numbers)
     - ✓
     - mesh Booleans (copyleft module)
     -

Thank you
---------

Every library on this site is excellent work, shared freely by people who put years into it. We compare with
them because they are among the best at what they do: each is a reference point that keeps EBGeometry honest, and
several taught us how a query can be done well. Where one of them is faster, that is worth knowing, and where
EBGeometry keeps up, it is because the bar they set is high. If you need what one of them does, use it, and thank
its authors.

* `nanoflann <https://github.com/jlblancoc/nanoflann>`__, by Jose Luis Blanco-Claraco, from FLANN by Marius Muja
  and David G. Lowe: a k-d tree widely used in robotics and point-cloud processing.
* `picoflann <https://github.com/rmsalinas/picoflann>`__, by `rmsalinas <https://github.com/rmsalinas>`__: a k-d
  tree in one small header.
* `kd3 <https://github.com/KaruroChori/kd3>`__, by `KaruroChori <https://github.com/KaruroChori>`__: a k-d tree
  laid out for SIMD from the start.
* `fcpw <https://github.com/rohan-sawhney/fcpw>`__, by Rohan Sawhney: fast closest points and rays, on CPUs and
  GPUs, built for walk-on-spheres solvers that need these queries many times over.
* `TriangleMeshDistance <https://github.com/InteractiveComputerGraphics/TriangleMeshDistance>`__, by José Antonio
  Fernández Fernández (Interactive Computer Graphics, RWTH Aachen): the signed distance to a mesh, done carefully
  and simply.
* `tinybvh <https://github.com/jbikker/tinybvh>`__, by Jacco Bikker: state-of-the-art BVHs for ray tracing, on CPUs
  and GPUs, with a teacher's care for clarity.
* `cuBQL <https://github.com/NVIDIA/cuBQL>`__, by NVIDIA: fast and general BVH builders and queries on the GPU, with
  a clean way to write a query of one's own.
* `ArborX <https://github.com/arborx/ArborX>`__, by Andrey Prokopenko, Daniel Arndt, Damien Lebrun-Grandié, Bruno
  Turcksin and its other authors: geometric search on every backend of `Kokkos <https://github.com/kokkos/kokkos>`__,
  for large scientific codes.
* `CGAL <https://www.cgal.org>`__, by the CGAL Open Source Project (the AABB tree by Pierre Alliez, Stéphane Tayeb
  and Camille Wormser; spatial searching by Hans Tangelder and Andreas Fabri; Polygon Mesh Processing by Sébastien
  Loriot, Jane Tournois, Ilker O. Yaz and their co-authors): robust geometry on exact predicates, in a library that
  much of computational geometry is built on.
* `libigl <https://libigl.github.io>`__, led by Alec Jacobson and Daniele Panozzo, with many co-authors, on `Eigen
  <https://eigen.tuxfamily.org>`__: simple, readable geometry processing, and the winding numbers that make inside
  and outside well defined for meshes that are open or intersect themselves.

The maintainers of every library are welcome to correct how it is configured or described here: open an issue or a
pull request.

.. toctree::
   :caption: About
   :maxdepth: 1
   :hidden:

   about/comparisons
   about/run
   about/contribute

.. toctree::
   :caption: Results
   :maxdepth: 1
   :hidden:

   comparisons/index
   libraries/index
   machines/index
   data
