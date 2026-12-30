EBGeometry
==========

`EBGeometry <https://ebgeometry.github.io/EBGeometry/>`__: a header-only C++17 library, with no dependencies, for signed distances, BVHs, CSG and ray tracing on CPUs and GPUs (CUDA and HIP). It answers every query here about any solid it can describe: meshes, point and sphere clouds, analytic shapes, and their combinations through CSG, transforms and blends, with the same code on the host and on a device.

**Configurations.** Its default configuration in every task, the baseline the others are compared with (a BVH with branching factor 4 and SIMD width 4, as on a GPU), and the one tuned to the host's SIMD width where it differs. For nearest neighbors, also PointCloudHashGrid and the batch query.

Nearest neighbors
-----------------

See the full comparison: :doc:`../comparisons/nearest-neighbor`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="nearest-neighbor" data-contender="EBGeometry"></div>

Closest point on a mesh
-----------------------

See the full comparison: :doc:`../comparisons/closest-point`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point" data-contender="EBGeometry"></div>

Closest-hit rays
----------------

See the full comparison: :doc:`../comparisons/closest-hit`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-hit" data-contender="EBGeometry"></div>


On the GPU
----------

Its point BVH and hash grid built on the device, and its triangle-mesh BVH with each construction (built on the host
and copied to the device by the release measured), against cuBQL on the same GPU. See the full comparison:
:doc:`../comparisons/gpu`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="gpu-build" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="gpu-nearest-neighbor" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="gpu-closest-point" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="gpu-closest-hit" data-contender="EBGeometry"></div>

On Kokkos
---------

Its point BVH and hash grid and its triangle-mesh BVH against ArborX, on the CPU (one thread and every thread) and on
the GPU, in float and in double, with a radius search. See the full comparison: :doc:`../comparisons/kokkos`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="kokkos-nearest-neighbor" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="kokkos-radius" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="kokkos-closest-hit" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-nearest-neighbor" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-radius" data-contender="EBGeometry"></div>
   <div class="bench-comparison" data-benchmark="gpu-kokkos-closest-hit" data-contender="EBGeometry"></div>
