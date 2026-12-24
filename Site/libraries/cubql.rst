cuBQL
=====

`cuBQL <https://github.com/NVIDIA/cuBQL>`__ (CUDA BVH Build and Query Library): a mostly header-only CUDA library
for building BVHs on the GPU and querying them, with several builders, wide BVHs, and traversal templates that a
user fills in with the test for their own primitives.

cuBQL is NVIDIA's work, under the Apache-2.0 license: fast, general GPU BVH builders and a clean way to write a
query on top of them. Its Morton builders set the pace for GPU builds here. Thank you to its authors.

**Configurations.** Each of its builders over the same inputs: ``gpuBuilder`` with its default spatial-median
split, with SAH and with its edge-length heuristic, and its radix (Morton) and rebinning Morton builders, each at
its builders' own leaf size (``makeLeafThreshold`` 0, one primitive per leaf) and at a tuned leaf size, chosen by
timing its queries with every builder at leaf sizes from 0 to 64 when this benchmark was written: 32 for the point
clouds, and 4 for the mesh, the best compromise between its queries; and, for the nearest point, an 8-wide BVH built
by ``gpuBuilder``. Its queries: ``findClosest_exludeID()`` for the nearest other point, the closest point on
any triangle (``triangles::CPAT``), and the traversal templates below.

**Written here.** cuBQL has no ready-made function for two of the queries, so they are written in this benchmark from
its documented building blocks, following its own samples:

* the 8 nearest *other* points: the per-point lambda of ``findKNN()`` (``queries/pointData/knn.h``), with the query
  point skipped;
* the closest hit of a ray on a triangle mesh: ``shrinkingRayQuery::forEachPrim()`` with
  ``RayTriangleIntersection`` (its ``lineOfSight()`` is an any-hit query).

Its maintainers are welcome to correct either, or how cuBQL is configured: open an issue or a pull request.

On the GPU
----------

See the full comparison: :doc:`../comparisons/gpu`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-build" data-contender="cuBQL"></div>
   <div class="bench-comparison" data-benchmark="gpu-nearest-neighbor" data-contender="cuBQL"></div>
   <div class="bench-comparison" data-benchmark="gpu-closest-point" data-contender="cuBQL"></div>
   <div class="bench-comparison" data-benchmark="gpu-closest-hit" data-contender="cuBQL"></div>
