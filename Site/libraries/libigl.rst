libigl
======

`libigl <https://libigl.github.io>`__: a simple C++ geometry processing library, header-only (or a static library),
built on Eigen, with a large collection of functions for meshes: discrete differential geometry, parameterization,
deformation, remeshing, and the distances, signs and rays that these benchmarks measure.

libigl is a group endeavor led by Alec Jacobson and Daniele Panozzo, with many contributors (see its `website
<https://libigl.github.io>`__). Its generalized winding number (Jacobson, Kavan and Sorkine-Hornung) and fast winding
number (Barill, Dickson, Schmidt, Levin and Jacobson) made inside and outside well defined, and computable, for meshes
that are open or intersect themselves, and it is widely used in geometry processing research and teaching. It is
built on `Eigen <https://eigen.tuxfamily.org>`__, by Gaël Guennebaud, Benoît Jacob and its other authors. Thank you
to their authors.

**License.** libigl's core is under the MPL-2.0 (the fast winding number's code, from SideFX, under the MIT license;
the ray-triangle test of Tomas Möller and Ben Trumbore in the public domain), and so is Eigen (one of its headers
used here under the Apache-2.0); both are compatible with the suite's GPL-3.0-or-later. Only libigl's core is used:
nothing from its ``igl::copyleft`` modules (its mesh Booleans, through CGAL, among them) or its other optional
modules. libigl and Eigen are submodules, built on request (``-DBENCHMARKS_LIBIGL=ON``, off by default); the suite
contains none of their code.

**Configurations.** libigl's ``igl::AABB``, a binary tree with one triangle per leaf, built by median splits of the
triangles' barycenters along the longest axis (``init()``, its builder), recorded with every result:

* for the closest point, ``igl::AABB<Eigen::MatrixXd, 3>`` over the triangles, queried with ``squared_distance()``;
* for the signed distance, the same over the welded triangles, with each sign method of ``igl::signed_distance``,
  built as ``igl::signed_distance`` builds it: the angle-weighted **pseudonormal** of the closest feature; the
  generalized **winding number**, by its hierarchy ``WindingNumberAABB`` (its exact method; the default sign method);
  and the **fast winding number**, with ``igl::signed_distance``'s expansion order and accuracy scale (2 and 2);
* for rays, ``igl::AABB<Eigen::MatrixXf, 3>``, traced with ``intersect_ray()``, which returns the first hit.

**Fairness.** libigl is used as its users call it: its per-point functions, one query per call, through the suite's
own thread harness, on one thread and on every thread. Its structures are const once built and its queries keep no
state, so they are thread-safe; ``IGL_PARALLEL_FOR_FORCE_SERIAL`` is defined for its code, so that
``igl::parallel_for`` (which its batch queries and some of its builds use) starts no threads of its own, and its
builds are single-threaded, like the other libraries' here. It computes in double for distances, the precision of its
default matrices, and holds the float triangles for rays, with its triangle test in double. Its signed value is the
sign method's ``s`` times the distance, where a winding number ``w`` gives ``s = 1 - 2w``: the benchmark takes the
distance and the sign apart, and the distance is checked like every other library's. Its code is compiled in
translation units of its own, with the same flags as the others', and with its own Eigen (whose namespace is renamed
there, so that it never meets the Eigen that fcpw brings). Its maintainers are welcome to correct how libigl is
configured here: open an issue or a pull request.

Closest point on a mesh
-----------------------

See the full comparison: :doc:`../comparisons/closest-point`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point" data-contender="libigl"></div>

Closest-hit rays
----------------

See the full comparison: :doc:`../comparisons/closest-hit`.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-hit" data-contender="libigl"></div>
