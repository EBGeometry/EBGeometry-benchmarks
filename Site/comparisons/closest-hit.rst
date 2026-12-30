Closest-hit rays
================

Where a ray first hits a triangle mesh: the query behind rendering, visibility and line-of-sight.

**Libraries.** EBGeometry's ``TriMeshSDF`` (``firstHit()``), in its default configuration (the baseline) and at
the host's SIMD width, against tinybvh's binary BVH and its 4- and 8-wide CPU layouts, each built with tinybvh's
own default builder, in builds with CGAL, CGAL's ``AABB_tree`` with ``first_intersection()``, in its Epick and
``Simple_cartesian<double>`` kernels, and, in builds with libigl, libigl's ``igl::AABB`` with ``intersect_ray()``.

**Inputs.** The armadillo of `common-3d-test-models <https://github.com/alecjacobson/common-3d-test-models>`__,
in float. Two ray sets: **coherent**, one camera frame, where neighboring rays travel together; and
**incoherent**, as many rays with random origins and directions, where they do not.

**What differs.** EBGeometry also returns the hit point and the surface normal, which its time includes, and
widens its triangle test slightly so that no ray slips through a crack between two triangles. tinybvh's threaded
builds are reported beside its single-thread ones; EBGeometry's, CGAL's and libigl's builders are single-threaded. CGAL
computes in double, from the same float triangles and rays (which convert to double exactly), and its Epick kernel
decides whether a ray crosses a triangle with exact predicates. libigl's tree holds the float triangles, and tests a
ray against a triangle in double.

**Checked.** Every ray against tinybvh's binary BVH, and a sample against a double-precision brute force over
every triangle. Differences of accepted kinds (two triangles at the same distance, a ray grazing an edge) are
counted, and any other fails the result.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-hit"></div>
