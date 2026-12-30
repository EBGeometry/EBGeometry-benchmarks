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

**Signs.** CGAL's `Side_of_triangle_mesh` decides inside or outside with exact predicates. The program uses it as a
referee: on every query of both sets (untimed), it compares each library's sign with CGAL's and prints, per library,
how many differ, by the point's distance from the surface relative to the box's diagonal (below 1e-9, 1e-6, 1e-3,
and beyond), with a few examples. The libraries' signs: EBGeometry's `TriMeshSDF` in float and double, fcpw's
`contains()` (the parity of two axis-aligned rays' crossings) and TriangleMeshDistance's `signed_distance()`
(pseudonormals), the last from the welded mesh, which its sign needs (the timed structure is built from the unwelded
list). A point CGAL puts on the surface is not compared, and a mesh that is not closed after welding is not compared
at all (`Side_of_triangle_mesh` requires a closed mesh). The comparison is printed only, and is not part of the
results.
