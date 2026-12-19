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

What each library covers
------------------------

The comparisons can only measure what two libraries have in common. Most of the libraries here are
specialists, built for one kind of query on one kind of geometry; EBGeometry covers them together, and
combinations no specialist answers, such as the distance to a mesh with analytic shapes cut from it. The
table lists what each library's documentation describes (*Mesh sign*: inside or outside; *CSG*: analytic
shapes and their combinations); a blank means it does not list it. All of them are header-only, except
fcpw, which needs Eigen.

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
