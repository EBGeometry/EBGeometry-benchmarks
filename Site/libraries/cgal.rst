CGAL
====

`CGAL <https://www.cgal.org>`__, the Computational Geometry Algorithms Library: a large C++ library of geometric
data structures and algorithms (triangulations, meshing, surface and polygon mesh processing, Boolean operations,
spatial searching and many more), built on kernels whose predicates can be exact, so that its answers are correct
whatever the input's rounding.

CGAL is developed by the CGAL Open Source Project, with GeometryFactory and many research groups; the packages used
here are the AABB tree by Pierre Alliez, Stéphane Tayeb and Camille Wormser, dD Spatial Searching by Hans Tangelder
and Andreas Fabri, Polygon Mesh Processing (``Side_of_triangle_mesh``) by Sébastien Loriot, Jane Tournois, Ilker O.
Yaz and their co-authors, and the Surface Mesh by Mario Botsch, Daniel Sieger, Philipp Moeller and Andreas Fabri.
CGAL is the reference for robust geometry: its exact predicates and its care with degenerate input make its answers
correct where rounding would decide them, and much of computational geometry is built on it. Thank you to its
authors.

**License.** The packages used here are under the GPL-3.0-or-later, or a commercial license from GeometryFactory
(its kernels are under the LGPL-3.0-or-later). The suite does not include CGAL's code: CGAL is a submodule, and
Boost's headers, which it needs, are downloaded at a pinned release when it is built (``-DBENCHMARKS_CGAL=ON``, off
by default). Everything is built on the machine that runs the benchmarks; the suite distributes no binaries.

**Configurations.** CGAL's kernels, recorded with every result:

* ``Exact_predicates_inexact_constructions_kernel`` (Epick: exact predicates, constructions in double), the kernel
  CGAL's mesh processing starts from;
* ``Simple_cartesian<double>``, which the AABB tree's documentation names as its fastest.

For meshes, an ``AABB_tree`` of the triangles (``AABB_triangle_primitive_3`` over a vector of ``Triangle_3``), with
the k-d tree of hints that ``accelerate_distance_queries()`` builds for distance queries (its default, built here as
part of the timed build), queried with ``squared_distance()``, and for rays with ``first_intersection()``. The
signed distance is computed as CGAL's users compute it: the triangles welded into a ``Surface_mesh``, an
``AABB_tree`` of its faces for the distance, and ``Side_of_triangle_mesh`` on the same tree for the sign, in Epick,
so that the sign comes from exact predicates (it requires a closed mesh). For points,
``Orthogonal_k_neighbor_search`` on its ``Kd_tree`` with the default splitter (``Sliding_midpoint``, buckets of 10), in
``Simple_cartesian<float>`` and ``<double>``, like the package's examples.

**Fairness.** CGAL is built for robustness and generality first: exact predicates (Epick), a binary tree with one
primitive per leaf, and generic primitives and kernels that the user chooses. It computes in double, also in the ray
comparison, whose input is float. CGAL's queries are thread-safe once its structures are built, and run through the
suite's own thread harness; its builds are single-threaded. Its code is compiled in translation units of its own,
with the flags its CMake configuration asks for (``-frounding-math`` with GCC). Its maintainers are welcome to
correct how CGAL is configured here: open an issue or a pull request.

Nearest neighbors
-----------------

See the full comparison: :doc:`../comparisons/nearest-neighbor`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="nearest-neighbor" data-contender="CGAL"></div>

Closest point on a mesh
-----------------------

See the full comparison: :doc:`../comparisons/closest-point`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point" data-contender="CGAL"></div>

Closest-hit rays
----------------

See the full comparison: :doc:`../comparisons/closest-hit`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-hit" data-contender="CGAL"></div>
