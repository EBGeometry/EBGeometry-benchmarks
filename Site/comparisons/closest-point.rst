Closest point on a mesh
=======================

The distance from a point to a triangle mesh: the closest point on its surface. It is what a signed distance
function evaluates, and the query behind collision detection and boundary conditions.

**Libraries.** EBGeometry's ``TriMeshSDF``, in its default configuration (the baseline) and at the host's SIMD
width, against fcpw (its vectorized BVH), TriangleMeshDistance and, in builds with CGAL, CGAL's ``AABB_tree`` (in
its Epick and ``Simple_cartesian<double>`` kernels) and the ``AABB_tree`` with ``Side_of_triangle_mesh``, which is
how CGAL's users compute a signed distance: the distance from the tree, the sign from an exact inside test; and, in
builds with libigl, libigl's ``igl::AABB``, unsigned, and with each sign method of ``igl::signed_distance``
(pseudonormal, winding number, fast winding number).

**Inputs.** The armadillo of `common-3d-test-models <https://github.com/alecjacobson/common-3d-test-models>`__.
Two query sets: uniform in the mesh's box grown by half its size, and near the surface (within 1% of the box's
diagonal), where the structures do the most work.

**Precision groups.** fcpw works in float, and TriangleMeshDistance, CGAL and libigl in double; each is compared with
EBGeometry in its own precision.

**What differs.** EBGeometry computes the *signed* distance (which side of the surface the point is on), its
purpose; the others, and the comparison, use the unsigned distance. EBGeometry's time includes the sign, and so does
CGAL's signed configuration's (its ``Side_of_triangle_mesh`` casts a ray from the point and counts its crossings,
with exact predicates), and so do libigl's signed configurations'. CGAL's signed configuration welds the triangles
into a ``Surface_mesh`` first, and libigl's weld them too (its pseudonormals and its winding number's hierarchy need
the vertices shared), which their build times include. libigl's signed value is ``s`` times the distance, where a
winding number ``w`` gives ``s = 1 - 2w`` (so its magnitude is the distance only where ``w`` is 0 or 1): the
comparison takes the distance and the sign apart.

**Signs.** In builds with CGAL or libigl, the program also compares every library's sign (inside or outside) with a
referee's, untimed, on every query and on points very near the surface, and prints how many differ and how near the
surface they are: EBGeometry's ``TriMeshSDF``, fcpw's ``contains()``, TriangleMeshDistance's ``signed_distance()``
(from the welded mesh, which its sign needs), libigl's sign methods and CGAL's ``Side_of_triangle_mesh``. The
referee is CGAL's ``Side_of_triangle_mesh``, exact, on a mesh that CGAL certifies closed and free of
self-intersections, where inside and outside are defined; on any other mesh (open, or intersecting itself), it is
libigl's generalized winding number (exact, not the fast one), inside where it is above 1/2. This is not part of the
results: it is how the referees of a later comparison of signs are being considered.

**Checked.** The distances of 1,000 queries per set against a double-precision brute force over every triangle.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point"></div>
