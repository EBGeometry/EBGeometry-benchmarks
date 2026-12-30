On Kokkos
=========

EBGeometry and `ArborX <https://github.com/arborx/ArborX>`__, a performance-portable library for geometric search built
on `Kokkos <https://github.com/kokkos/kokkos>`__, on the CPU and on an NVIDIA GPU. ArborX runs through Kokkos's own
backends (Serial and OpenMP on the CPU, CUDA on the GPU), not through the suite's thread harness, so its results form
tasks of their own, each with an EBGeometry baseline measured in the same program, run and turn by turn. They are
built only on request (``-DBENCHMARKS_ARBORX=ON``; the GPU program with ``-DBENCHMARKS_CUDA=ON`` too).

**The same work.** The nearest-neighbor comparison's point clouds and queries (a uniform cube and a sphere's surface,
queries in Hilbert order), a radius search on the same clouds, and the closest-hit comparison's scene, camera frame
and random rays, in float and in double. Each library builds its own structure, as its documentation describes.

**On the CPU** each query runs on one thread (EBGeometry on the calling thread, ArborX on ``Kokkos::Serial``) and on
every hardware thread (EBGeometry through the suite's thread harness, ArborX on ``Kokkos::OpenMP`` with as many
threads). Both are compiled by the same C++ compiler, for the machine (ArborX needs C++20, EBGeometry C++17).
EBGeometry builds its structures on one thread; ArborX's build is timed on both backends.

**On the GPU** the same queries run on the same device, both libraries compiled by the same nvcc (ArborX through
Kokkos's ``nvcc_wrapper``), and each time is between two CUDA events around the operation, the inputs already on the
device. EBGeometry's triangle-mesh BVH is built on the host and copied to the device (*host build*), and also built
on the device.

**The libraries take turns:** every timed repetition runs each configuration once, from a rotating start.

**What differs.**

* ArborX has no closest-hit query for triangles. Its ray results come from a closest hit written in this benchmark
  from its ordered traversal (``ordered_intersects`` over the triangles' boxes, which visits leaves in the order the
  ray enters them, so the traversal stops at the first one beyond the closest hit found) and a Möller–Trumbore
  triangle test. ArborX's own ray–triangle test, ``intersection()``, is not used: it compares its edge functions with
  fixed epsilons, and reports hits on triangles that a ray passes outside of, by up to a large part of an edge for
  triangles small next to their distance from the ray's origin, in float and in double alike.
* ArborX's nearest query cannot leave the query point out, so it asks for k + 1 and the point itself is dropped (as
  for nanoflann and picoflann).
* ArborX's sphere test compares a distance with the radius, EBGeometry's a squared distance with the squared radius;
  a point within rounding of the radius may be counted by one and not the other.
* ArborX's default traversal sorts its queries first; with the queries already in Hilbert order, it also runs with
  sorting off. Its basic interface, which stores every result (values and offsets), is timed beside its callback.
* EBGeometry's closest hit also returns the normal; its time includes it.

**Checked.** Every answer against EBGeometry's default configuration's, on every query, and a sample against a
double-precision brute force. Accepted differences: two points at the same distance, a point at the radius, a ray
grazing a triangle's edge, and a ray passing just outside a sliver triangle that EBGeometry's widened test counts.

Nearest neighbors
-----------------

Every point's nearest other point and its 8 nearest.

.. raw:: html

   <div class="bench-comparison" data-benchmark="kokkos-nearest-neighbor"></div>

Radius search
-------------

Every point's other points within the radius at which a point has 32 neighbors on average, counted and their indices
summed (EBGeometry's ``forEachWithin()``; ArborX's ``intersects(Sphere)``).

.. raw:: html

   <div class="bench-comparison" data-benchmark="kokkos-radius"></div>

Closest-hit rays
----------------

Where each ray first hits the scene.

.. raw:: html

   <div class="bench-comparison" data-benchmark="kokkos-closest-hit"></div>

On the GPU
----------

The same three queries on an NVIDIA GPU.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-kokkos-nearest-neighbor"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-radius"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-closest-hit"></div>
