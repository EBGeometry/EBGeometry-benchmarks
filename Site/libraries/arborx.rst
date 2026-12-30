ArborX
======

`ArborX <https://github.com/arborx/ArborX>`__: a performance-portable C++20 library for geometric search on CPUs and
GPUs, built on `Kokkos <https://github.com/kokkos/kokkos>`__ (Serial, OpenMP, CUDA, HIP, SYCL), with linear BVHs,
spatial, nearest and ordered queries, batched over many predicates, and algorithms built on them (clustering,
interpolation, distributed search).

ArborX is the work of Andrey Prokopenko, Daniel Arndt, Damien Lebrun-Grandié, Bruno Turcksin and its other authors,
under the BSD-3-Clause license (Kokkos: Apache-2.0 with LLVM exceptions): geometric search that runs unchanged on every
backend Kokkos has, used in large scientific codes. Thank you to its authors.

**Configurations.** A ``BoundingVolumeHierarchy`` built from the points with ``attach_indices()``, its default
construction, queried in batches, as its documentation shows: with a callback and its default traversal policy, with
predicate sorting off, and through its basic interface that stores every result (values and offsets). Kokkos runs
with its Serial and OpenMP backends on the CPU and its CUDA backend on the GPU.

**Written here.** ArborX has no closest-hit query for triangles: it has no distance from a ray to a triangle, so its
nearest and ordered ray queries do not take triangles. The closest hit is written in this benchmark from its documented
building blocks: ``ordered_intersects(ray)`` over a BVH of the triangles' boxes, with a callback that tests each leaf's
triangle (Möller–Trumbore) and stops the traversal at the first leaf box entered beyond the closest hit so far.
ArborX's own ray–triangle test, ``intersection()``, is not used, because it reports hits on triangles that a ray
passes outside of (see :doc:`../comparisons/kokkos`). Its maintainers are welcome to correct the closest hit, or how
ArborX is configured: open an issue or a pull request.

On Kokkos
---------

See the full comparison: :doc:`../comparisons/kokkos`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="kokkos-nearest-neighbor" data-contender="ArborX"></div>
   <div class="bench-comparison" data-benchmark="kokkos-radius" data-contender="ArborX"></div>
   <div class="bench-comparison" data-benchmark="kokkos-closest-hit" data-contender="ArborX"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-nearest-neighbor" data-contender="ArborX"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-radius" data-contender="ArborX"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-closest-hit" data-contender="ArborX"></div>
