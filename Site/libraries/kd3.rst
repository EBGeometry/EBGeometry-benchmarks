kd3
===

`kd3 <https://github.com/KaruroChori/kd3>`__: a header-only C++23 k-d tree whose leaves are laid out for SIMD distance computations.

kd3 is the work of `KaruroChori <https://github.com/KaruroChori>`__ (AGPL-3.0): a k-d tree designed for SIMD from the start, a fine example of what a careful data layout buys. Thank you to its authors.

**Configurations.** Its k-d tree, built without OpenMP (on one thread, like the other libraries).

Nearest neighbors
-----------------

See the full comparison: :doc:`../comparisons/nearest-neighbor`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="nearest-neighbor" data-contender="kd3"></div>

