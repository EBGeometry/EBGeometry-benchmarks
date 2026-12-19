tinybvh
=======

`tinybvh <https://github.com/jbikker/tinybvh>`__: a single-header ray-tracing library with many BVH builders and layouts, for CPUs and GPUs, with instancing and custom geometry.

tinybvh is the work of Jacco Bikker (MIT license): state-of-the-art BVH construction and traversal for ray tracing, on CPUs and GPUs, written with a teacher's care for clarity. Its wide CPU layouts set the pace for ray tracing here. Thank you to its authors.

**Configurations.** Its binary BVH, and its 4- and 8-wide CPU layouts (BVH4_CPU, BVH8_CPU), each built with its default builder; its threaded builds are reported too.

Closest-hit rays
----------------

See the full comparison: :doc:`../comparisons/closest-hit`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-hit" data-contender="tinybvh"></div>

