// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The libigl side of this benchmark (built with -DBENCHMARKS_LIBIGL=ON), behind a plain interface: libigl's headers
// and its Eigen (Submodules/eigen, not the one fcpw brings) reach LibiglSide.cpp only, and main.cpp, with the other
// libraries, is compiled exactly as without libigl. A query is one call into that translation unit.

#ifndef MESHSDF_LIBIGLSIDE_HPP
#define MESHSDF_LIBIGLSIDE_HPP

#include <memory>
#include <string>
#include <vector>

namespace LibiglSide {

// How the signed structure signs the distance: the methods of igl::signed_distance. SIGNED_DISTANCE_TYPE_DEFAULT is
// the winding number, and SIGNED_DISTANCE_TYPE_UNSIGNED is the unsigned structure (makeDistance()).
enum class Sign
{
  Pseudonormal,     // the angle-weighted pseudonormal of the closest feature [Bærentzen & Aanæs 2005]
  WindingNumber,    // the generalized winding number, by its hierarchy (WindingNumberAABB) [Jacobson et al. 2013]
  FastWindingNumber // the fast winding number of a triangle soup [Barill et al. 2018], order 2, accuracy scale 2
};

// One libigl structure over the mesh: three vertices per triangle, nine doubles, in file order.
class Mesh
{
public:
  virtual ~Mesh() = default;

  // Builds the structure from the triangles (anything left from a previous build is released first).
  virtual void
  build() = 0;

  // The distance to the surface: unsigned, or signed (negative inside) for a signed structure, whose sign is the
  // method's (inside where its s = 1 - 2w, or the pseudonormal's sign, is negative).
  virtual double
  distance(double a_x, double a_y, double a_z) const = 0;

  // The signed value libigl itself returns (igl::signed_distance's S): s times the distance. With a winding number s
  // is 1 - 2w, which is -1 or +1 only where w is 1 or 0, so its magnitude can differ from the distance. The same as
  // distance() for the unsigned and the pseudonormal structures.
  virtual double
  value(double a_x, double a_y, double a_z) const = 0;
};

// The closest point on the triangles: an igl::AABB<Eigen::MatrixXd, 3> over the triangles as a soup (three vertices
// per triangle), built with init(), queried with squared_distance().
std::unique_ptr<Mesh>
makeDistance(const std::vector<double>& a_xyz);

// The signed distance, as igl::signed_distance computes it: the triangles welded (exact duplicate vertices merged),
// an igl::AABB of them for the distance, and the sign by a_sign, from the structures igl::signed_distance builds for
// it.
std::unique_ptr<Mesh>
makeSignedDistance(const std::vector<double>& a_xyz, Sign a_sign);

// The referee of the signs on meshes that are open or intersect themselves: the signed distance of each point (three
// doubles per point), the distance from igl::AABB and the sign from the generalized winding number (WindingNumberAABB,
// whose evaluation is exact: no approximation), inside where it is above 1/2; 0 for a point on the surface. On every
// thread.
std::vector<double>
signedDistances(const std::vector<double>& a_xyz, const std::vector<double>& a_points, int a_threads);

// libigl's version (the release tag of Submodules/libigl), and Eigen's.
std::string
version();

std::string
eigenVersion();

} // namespace LibiglSide

#endif
