Nearest neighbors
=================

For every point of a cloud, its nearest other point, and its 8 nearest: the query behind particle methods,
point-cloud processing and meshing.

**Libraries.** EBGeometry's ``PointCloudBVH`` (the baseline) and ``PointCloudHashGrid``, against the k-d trees of
nanoflann, picoflann, kd3 and, in builds with CGAL, CGAL's ``Orthogonal_k_neighbor_search``. EBGeometry's batch query (``allNearestNeighbors()``, every point at once, on one
thread) is a configuration of its own.

**Inputs.** 500,000 points, uniform in a cube (they fill a volume) or on a sphere (they lie on a surface: locally
dense and globally hollow, the harder case for a uniform grid), in float and in double.

**The same work.** One query per point, in the same order for every library (along a Hilbert curve, so that
consecutive queries are near each other). A library that cannot leave the query point out of its answer asks
for one more neighbor and drops it. Builds run on one thread.

**Checked.** The squared distances of 500 points per input against a double-precision brute force.

.. raw:: html

   <div class="bench-comparison" data-benchmark="nearest-neighbor"></div>
