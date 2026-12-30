// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The CGAL side of this benchmark (built with -DBENCHMARKS_CGAL=ON), behind a plain interface: CGAL's headers and the
// flags its CMake configuration asks for (-frounding-math with GCC) reach CGALSide.cpp only, and main.cpp, with the
// other libraries, is compiled exactly as without CGAL. A query is one call into that translation unit.

#ifndef NEARESTNEIGHBOR_CGALSIDE_HPP
#define NEARESTNEIGHBOR_CGALSIDE_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace CGALSide {

// CGAL's Spatial_searching k-d tree over a point cloud: Orthogonal_k_neighbor_search on a Kd_tree with its default
// splitter (Sliding_midpoint, buckets of 10 points), in Simple_cartesian<T>, the points referred to by their index
// (Search_traits_adapter).
template <class T>
class Cloud
{
public:
  virtual ~Cloud() = default;

  // Builds the tree over the points (three per point, x y z); anything left from a previous build is released.
  virtual void
  build() = 0;

  // The squared distances of point a_i's a_k nearest other points, nearest first.
  virtual void
  knn(uint32_t a_i, std::size_t a_k, double* a_d2) const = 0;
};

// a_xyz must outlive the cloud.
template <class T>
std::unique_ptr<Cloud<T>>
makeCloud(const std::vector<T>& a_xyz);

// The splitter's bucket size: the parameter that selects code.
std::size_t
bucketSize();

} // namespace CGALSide

#endif
