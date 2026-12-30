Closest point on a mesh
=======================

The distance from a point to a triangle mesh: the closest point on its surface. It is what a signed distance
function evaluates, and the query behind collision detection and boundary conditions.

**Libraries.** EBGeometry's ``TriMeshSDF``, in its default configuration (the baseline) and at the host's SIMD
width, against fcpw (its vectorized BVH), TriangleMeshDistance and, in builds with CGAL, CGAL's ``AABB_tree`` (in
its Epick and ``Simple_cartesian<double>`` kernels) and the ``AABB_tree`` with ``Side_of_triangle_mesh``, which is
how CGAL's users compute a signed distance: the distance from the tree, the sign from an exact inside test.

**Inputs.** The armadillo of `common-3d-test-models <https://github.com/alecjacobson/common-3d-test-models>`__.
Two query sets: uniform in the mesh's box grown by half its size, and near the surface (within 1% of the box's
diagonal), where the structures do the most work.

**Precision groups.** fcpw works in float, and TriangleMeshDistance and CGAL in double; each is compared with
EBGeometry in its own precision.

**What differs.** EBGeometry computes the *signed* distance (which side of the surface the point is on), its
purpose; the others, and the comparison, use the unsigned distance. EBGeometry's time includes the sign, and so does
CGAL's signed configuration's (its ``Side_of_triangle_mesh`` casts a ray from the point and counts its crossings,
with exact predicates). CGAL's signed configuration welds the triangles into a ``Surface_mesh`` first, which its
build time includes.

**Signs.** In builds with CGAL, the program also compares every library's sign (inside or outside) with CGAL's
``Side_of_triangle_mesh`` on every query, untimed, and prints how many differ and how near the surface they are:
EBGeometry's ``TriMeshSDF``, fcpw's ``contains()`` and TriangleMeshDistance's ``signed_distance()`` (from the welded
mesh, which its sign needs). This is not part of the results: it is how CGAL is being considered as the referee of a
later comparison of signs.

**Checked.** The distances of 1,000 queries per set against a double-precision brute force over every triangle.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point"></div>
