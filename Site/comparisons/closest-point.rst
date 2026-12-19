Closest point on a mesh
=======================

The distance from a point to a triangle mesh: the closest point on its surface. It is what a signed distance
function evaluates, and the query behind collision detection and boundary conditions.

**Libraries.** EBGeometry's ``TriMeshSDF``, in its default configuration (the baseline) and at the host's SIMD
width, against fcpw (its vectorized BVH) and TriangleMeshDistance.

**Inputs.** The armadillo of `common-3d-test-models <https://github.com/alecjacobson/common-3d-test-models>`__.
Two query sets: uniform in the mesh's box grown by half its size, and near the surface (within 1% of the box's
diagonal), where the structures do the most work.

**Precision groups.** fcpw works in float and TriangleMeshDistance in double; each is compared with EBGeometry in
its own precision.

**What differs.** EBGeometry computes the *signed* distance (which side of the surface the point is on), its
purpose; the others, and the comparison, use the unsigned distance. EBGeometry's time includes the sign.

**Checked.** The distances of 1,000 queries per set against a double-precision brute force over every triangle.

.. raw:: html

   <div class="bench-comparison" data-benchmark="closest-point"></div>
