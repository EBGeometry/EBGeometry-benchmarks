// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The CGAL side of this benchmark (built with -DBENCHMARKS_CGAL=ON), behind a plain interface: CGAL's headers and the
// flags its CMake configuration asks for (-frounding-math with GCC) reach CGALSide.cpp only, and main.cpp, with the
// other libraries, is compiled exactly as without CGAL. A query is one call into that translation unit.

#ifndef MESHSDF_CGALSIDE_HPP
#define MESHSDF_CGALSIDE_HPP

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace CGALSide {

// The kernel CGAL computes in: Exact_predicates_inexact_constructions_kernel (exact predicates, double constructions:
// the kernel CGAL's mesh processing uses by default) or Simple_cartesian<double> (plain double, which the AABB tree's
// documentation names as its fastest kernel).
enum class Kernel
{
  Epick,
  SimpleCartesian
};

// One CGAL structure over the mesh: three vertices per triangle, nine doubles, in file order.
class Mesh
{
public:
  virtual ~Mesh() = default;

  // Builds the structure from the triangles (anything left from a previous build is released first).
  virtual void
  build() = 0;

  // The distance to the surface: unsigned, or signed (negative inside) for the signed structure.
  virtual double
  distance(double a_x, double a_y, double a_z) const = 0;

  // Exactly degenerate triangles (three collinear vertices), which CGAL's AABB tree must not be given and which are
  // left out (they have no area, so the distance does not change).
  virtual std::size_t
  degenerate() const = 0;
};

// The closest point on the triangles: an AABB_tree of AABB_triangle_primitive_3 over a vector of Triangle_3, with
// the k-d tree of hints that accelerate_distance_queries() builds (its default; built here as part of the build).
std::unique_ptr<Mesh>
makeDistance(const std::vector<double>& a_xyz, Kernel a_kernel);

// The signed distance, as CGAL's users compute it: the triangles welded into a Surface_mesh (exact duplicate vertices
// merged; oriented first with orient_polygon_soup if they are not a polygon mesh as they are), an AABB_tree of its faces (AABB_face_graph_triangle_primitive) for the distance, with the k-d tree of
// hints, and Side_of_triangle_mesh on the same tree for the sign (Epick: exact predicates). A point on the surface
// has distance 0.
std::unique_ptr<Mesh>
makeSignedDistance(const std::vector<double>& a_xyz);

// The signed distance of each point (three doubles per point), by makeSignedDistance()'s structure, on every thread:
// the referee of the sign comparison. Empty if the welded mesh is not closed, which Side_of_triangle_mesh requires.
std::vector<double>
signedDistances(const std::vector<double>& a_xyz, const std::vector<double>& a_points, int a_threads);

// What decides whether Side_of_triangle_mesh can referee the signs: whether the welded mesh is closed (its
// precondition) and whether it intersects itself (Polygon Mesh Processing's does_self_intersect()). On a closed mesh
// free of self-intersections, inside and outside are defined, and CGAL decides them with exact predicates.
struct Certificate
{
  bool closed           = false;
  bool selfIntersecting = false;
};

Certificate
certify(const std::vector<double>& a_xyz);

// CGAL's version, e.g. "6.2.1".
std::string
version();

} // namespace CGALSide

#endif
