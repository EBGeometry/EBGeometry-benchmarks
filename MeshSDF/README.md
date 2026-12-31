MeshSDF
=======

The distance from a point to a triangle mesh (the closest point on its surface): EBGeometry's
`TriMeshSDF` against [fcpw](https://github.com/rohan-sawhney/fcpw) and
[TriangleMeshDistance](https://github.com/InteractiveComputerGraphics/TriangleMeshDistance).

The same work for every library:

* One triangle list, read once by EBGeometry's reader; each library builds its own structure from it,
  converting it to its own input format as part of its build.
* Two query sets of 200,000 points each (10,000 with `--quick`), from a fixed random sequence:
  **closest-point-box**, uniform in the mesh's box grown by half its size, and **closest-point-shell**,
  within 1% of the box's diagonal of the surface, where the structures do the most work.
* Queries run on one thread, then on every thread; builds on one thread.

Precision groups: fcpw works in float, with its Enoki CPU vectorization (`FCPW_USE_ENOKI`) at the
instruction set's width (`FCPW_SIMD_WIDTH`: 16 with AVX-512, 8 with AVX2, 4 otherwise, chosen by the CMake
build); TriangleMeshDistance works in double, scalar. EBGeometry runs in both, with its default branching
factor and width (the baseline) and, where it differs, the host's SIMD width. EBGeometry computes a signed
distance, which is what it is for; the others, and the comparison, use the unsigned distance. Every
library's distances are checked against a double-precision brute force over every triangle, on 1,000
queries per set.

The default mesh is the armadillo of `common-3d-test-models` (99,976 triangles); `--mesh FILE` takes
another. Needs the `fcpw`, `TriangleMeshDistance` and `common-3d-test-models` submodules:

```bash
git -C .. submodule update --init Submodules/fcpw Submodules/common-3d-test-models Submodules/TriangleMeshDistance
git -C ../Submodules/fcpw submodule update --init deps/eigen   # Eigen only (skip GPU slang-rhi)
```

It is built with the others from the repository's top level (see the top-level `README.md`) and runs as
`build/bin/MeshSDF` (`--help` for the options).

CGAL
----

With `-DBENCHMARKS_CGAL=ON` (see the top-level `README.md`; it needs `Submodules/cgal`), [CGAL](https://www.cgal.org)
joins the double group, in `CGALSide.cpp`, the only translation unit that includes it (compiled with the flags CGAL's
CMake configuration asks for; a query is one call into it):

| Configuration | What it is |
|---|---|
| CGAL `AABB_tree` | an `AABB_tree` of `AABB_triangle_primitive_3` over a vector of `Triangle_3`, in `Exact_predicates_inexact_constructions_kernel` (Epick), with the k-d tree of hints that `accelerate_distance_queries()` builds; `squared_distance()` |
| CGAL `AABB_tree, Simple_cartesian` | the same in `Simple_cartesian<double>`, which the AABB tree's documentation names as its fastest kernel |
| CGAL `AABB_tree + Side_of_triangle_mesh` | the signed distance as CGAL's users compute it: the triangles welded into a `Surface_mesh` (exact duplicate vertices merged), an `AABB_tree` of its faces (`AABB_face_graph_triangle_primitive`) with the k-d tree of hints for the distance, and `Side_of_triangle_mesh` on the same tree for the sign, in Epick |

Each build converts the triangle list to CGAL's input (and, for the signed configuration, welds it into a
`Surface_mesh` with `polygon_soup_to_polygon_mesh`) and builds the tree and its k-d tree of hints, which CGAL would
otherwise build at the first query. A welded soup that is not a polygon mesh as it is (non-manifold, or oriented
inconsistently, which CGAL's `is_polygon_soup_a_polygon_mesh` tells, untimed, like EBGeometry's reader's checks of
the file) is oriented first, in the build, with `orient_polygon_soup`; the armadillo needs no orienting. The k-d tree takes one reference
point per triangle, CGAL's default; its documentation recommends a sparser set of reference points only for meshes
far larger than the armadillo. Exactly degenerate triangles, which CGAL's AABB tree must not be given, are left out
(the program says how many; the armadillo has none). The comparison uses the unsigned distance, checked against the
brute force like every other library's; the signed configuration's time includes the sign.

libigl
------

With `-DBENCHMARKS_LIBIGL=ON` (see the top-level `README.md`; it needs `Submodules/libigl` and `Submodules/eigen`),
[libigl](https://libigl.github.io) joins the double group, in `LibiglSide.cpp`, the only translation unit that
includes it. It is used header-only, with its core only (MPL-2.0), and with Eigen from `Submodules/eigen`, not the
Eigen that fcpw brings (Eigen's namespace is renamed in libigl's translation unit, so that the two versions never
meet in one program). The configurations are libigl's `igl::AABB<Eigen::MatrixXd, 3>` and the sign methods of
`igl::signed_distance` on it, each as `igl::signed_distance` builds it:

| Configuration | What it is |
|---|---|
| libigl `AABB` | an `igl::AABB` over the triangle list as a soup (three vertices per triangle), built with `init()`; `squared_distance()` (`SIGNED_DISTANCE_TYPE_UNSIGNED`) |
| libigl `AABB + pseudonormal` | the triangles welded (exact duplicate vertices merged), an `igl::AABB` of them, and the sign from the angle-weighted pseudonormal of the closest feature (`SIGNED_DISTANCE_TYPE_PSEUDONORMAL`: face normals, angle-weighted vertex normals, uniformly weighted edge normals) |
| libigl `AABB + winding number` | the same tree, and the sign from the generalized winding number, by its hierarchy `WindingNumberAABB` with its exact method (`SIGNED_DISTANCE_TYPE_WINDING_NUMBER`, which is also `SIGNED_DISTANCE_TYPE_DEFAULT`) |
| libigl `AABB + fast winding number` | the same tree, and the sign from the fast winding number of a triangle soup, in float, with `igl::signed_distance`'s expansion order (2) and accuracy scale (2) (`SIGNED_DISTANCE_TYPE_FAST_WINDING_NUMBER`) |

Each build converts the triangle list to libigl's `(V, F)` (welding it, for the signed configurations), builds the
tree and the sign method's structures; the signed configurations' time includes the sign. Each query is libigl's
per-point function (`squared_distance()`, `signed_distance_pseudonormal()`, `signed_distance_winding_number()`, and
for the fast winding number the two steps of `signed_distance_fast_winding_number()`), which the suite's harness
calls on one thread and on every thread; `IGL_PARALLEL_FOR_FORCE_SERIAL` is defined for libigl's translation unit, so
that `igl::parallel_for` starts no threads of its own (its builds are single-threaded too). The comparison uses the
distance, checked against the brute force like every other library's.

libigl's signed value (`igl::signed_distance`'s `S`) is `s` times the distance, where `s` is the pseudonormal's
sign, or `1 - 2w` for a winding number `w`: its magnitude is the distance only where `w` is 0 or 1. The benchmark
takes the distance and the sign of `s` apart (the sign: inside where `s` is negative), and the program prints, per
method, how often libigl's own value differs from the distance by more than the distance check's tolerance.

Signs
-----

In a build with CGAL or libigl, the program compares each library's sign (inside or outside) with a referee's, on
every query of both sets and on as many points very near the surface (within 1e-10 to 1e-3 of the box's diagonal of
a triangle's interior, edge or vertex), untimed, and prints, per library, how many differ, by the point's distance
from the surface relative to the box's diagonal (below 1e-9, 1e-8, 1e-7, 1e-6, 1e-3, and beyond), with a few
examples. The comparison is printed only, and is not part of the results.

* **The referee.** On a mesh that CGAL certifies closed and free of self-intersections (`is_closed()` and
  `does_self_intersect()` on the welded `Surface_mesh`), where inside and outside are defined, CGAL's
  `Side_of_triangle_mesh`, which decides them with exact predicates. On any other mesh (open, or intersecting
  itself), and in a build without CGAL, libigl's generalized winding number (`WindingNumberAABB`, exact: not the fast
  winding number), inside where it is above 1/2. A point the referee puts on the surface is not compared.
* **The libraries.** EBGeometry's `TriMeshSDF` in float and double, fcpw's `contains()` (the parity of two
  axis-aligned rays' crossings), TriangleMeshDistance's `signed_distance()` (pseudonormals; from the welded mesh, which
  its sign needs, as the timed structure is built from the unwelded list), libigl's three sign methods (but not the
  winding number when it is the referee), and CGAL's `Side_of_triangle_mesh` where it is not the referee, on a closed
  mesh (its precondition).
* The float libraries are compared with the referee on the mesh and the points rounded to float, which is what they
  are given.

Run it on a mesh with `--mesh FILE`; on `common-3d-test-models`' open or self-intersecting meshes (suzanne, horse,
cow, beast, stanford-bunny, teapot and others), the referee is libigl's.
