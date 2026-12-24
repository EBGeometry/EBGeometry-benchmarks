On the GPU
==========

EBGeometry and `cuBQL <https://github.com/NVIDIA/cuBQL>`__ on the same NVIDIA GPU: both are header-only CUDA
libraries, so they are compiled by the same CUDA compiler with the same flags, run on the same device and in the
same precision (float), and their results are compared within one run, as on the CPU (see
:doc:`../about/comparisons`). Each result names the GPU, its driver and the CUDA toolkit. A GPU result is never
compared with a CPU one.

**Every tree.** On a GPU the build of a tree matters as much as its queries, and a quicker build usually gives a
tree that is slower to query. So every builder each library offers is timed, and every query is timed on every
tree: cuBQL's spatial-median (its default), radix (Morton), rebinning Morton, SAH and edge-length builders, each at
its builders' own leaf size and at a tuned one, and an 8-wide BVH; EBGeometry's point BVH and hash grid, built on
the device, and its triangle-mesh BVH built with each of its constructions.

**The same work.** The CPU benchmarks' inputs and queries: the point clouds of the nearest-neighbor comparison,
the armadillo and the query points of the closest-point comparison, and the camera and random rays of the
closest-hit comparison. Each time is between two CUDA events around the operation, with the device synchronized
before and after, the inputs already on the device; the libraries take turns, repetition by repetition.

**What differs.**

* cuBQL takes boxes: its build times include the kernel that makes each primitive's box, which the caller would
  otherwise write.
* EBGeometry's triangle-mesh BVH is built on the host by the release measured here, and copied to the device; its
  build time includes the copy, and its builds are marked *host build*.
* cuBQL's default memory resource keeps freed device memory for its next build, so its repeated builds allocate
  almost nothing; EBGeometry's build into a fresh pool allocates every time, and its ``rebuild()``, into the arrays
  of a BVH or grid built before, allocates nothing. Both of EBGeometry's are timed.
* EBGeometry's closest point also returns the sign of the distance and the surface normal there, and its closest
  hit the normal: their times include it.
* cuBQL has no closest-hit triangle query and no nearest-neighbor search that leaves the query point out for more
  than one neighbor; both are written here from its documented building blocks (see :doc:`../libraries/cubql`).

**Checked.** Every answer against EBGeometry's default configuration's, and a sample against a double-precision
brute force, as on the CPU; a ray grazing a triangle's edge, which one float test counts and another does not, is
an accepted difference.

Builds
------

The time to build each library's tree over each input, in primitives per second (higher is better). The checks of
a build are those of a query on its tree.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-build"></div>

Nearest neighbors
-----------------

Every point's nearest other point and its 8 nearest, on every tree.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-nearest-neighbor"></div>

Closest point on a mesh
-----------------------

The closest point on the armadillo to each query point, on every tree.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-closest-point"></div>

Closest-hit rays
----------------

Where each ray first hits the armadillo, on every tree.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-closest-hit"></div>
