fcpw
====

`fcpw <https://github.com/rohan-sawhney/fcpw>`__: an acceleration library for closest points and ray intersections on 3D triangle meshes and 2D line segments, with CPU vectorization (Enoki), a GPU path (Slang), refitting, instancing and CSG.

fcpw is the work of Rohan Sawhney (MIT license), and was built for walk-on-spheres solvers for PDEs, which need exactly these queries, many times over. Its vectorized BVH is among the fastest closest-point structures there are. Thank you to its authors.

**Configurations.** Its surface-area-heuristic BVH, vectorized with Enoki at the instruction set's width, in float.

Closest point on a mesh
-----------------------

See the full comparison: :doc:`../comparisons/closest-point`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point" data-contender="fcpw"></div>

