// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The CGAL side (https://www.cgal.org): k nearest neighbors with its Spatial_searching package. The only translation
// unit that includes CGAL.
//
// The k-d tree is built in build() (Kd_tree builds lazily on its first query otherwise, which would put the build
// in the queries' time); once built it is const, and concurrent queries are safe (each query is its own
// Orthogonal_k_neighbor_search object; the tree guards its lazy build with a mutex when CGAL_HAS_THREADS is
// defined). Simple_cartesian<T> is the kernel of the package's own examples; the search computes no geometry that
// exact predicates would change, only coordinate comparisons and distances.

#include <CGAL/Orthogonal_k_neighbor_search.h>
#include <CGAL/Search_traits_3.h>
#include <CGAL/Search_traits_adapter.h>
#include <CGAL/Simple_cartesian.h>
#include <CGAL/property_map.h>

#include <boost/iterator/counting_iterator.hpp>

#include <limits>
#include <optional>
#include <utility>

#include "CGALSide.hpp"

#ifndef CGAL_HAS_THREADS
#error "CGAL is not configured for threads: its queries would not be thread-safe"
#endif

namespace {

template <class T>
class CloudImpl final : public CGALSide::Cloud<T>
{
public:
  using K        = CGAL::Simple_cartesian<T>;
  using Point    = typename K::Point_3;
  using Map      = typename CGAL::Pointer_property_map<Point>::const_type;
  using Base     = CGAL::Search_traits_3<K>;
  using Traits   = CGAL::Search_traits_adapter<std::size_t, Map, Base>;
  using Search   = CGAL::Orthogonal_k_neighbor_search<Traits>;
  using Tree     = typename Search::Tree;
  using Distance = typename Search::Distance;

  explicit CloudImpl(const std::vector<T>& a_xyz) : m_xyz(a_xyz)
  {}

  void
  build() override
  {
    // CGAL's points, and the tree of their indices: both part of the build.
    m_tree.reset();
    m_points.clear();
    m_points.reserve(m_xyz.size() / 3);

    for (std::size_t i = 0; i < m_xyz.size() / 3; i++) {
      m_points.emplace_back(m_xyz[3 * i], m_xyz[3 * i + 1], m_xyz[3 * i + 2]);
    }

    const Map map = CGAL::make_property_map(std::as_const(m_points));
    m_tree.emplace(boost::counting_iterator<std::size_t>(0),
                   boost::counting_iterator<std::size_t>(m_points.size()),
                   typename Tree::Splitter(),
                   Traits(map));
    m_tree->build();
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const override
  {
    // The query point is in the tree: ask for one more and drop it.
    const Distance distance(CGAL::make_property_map(m_points));
    const Search   search(*m_tree, m_points[a_i], unsigned(a_k + 1), T(0), true, distance, true);
    std::size_t    j = 0;

    for (auto it = search.begin(); it != search.end() && j < a_k; ++it) {
      if (it->first != a_i) {
        a_d2[j++] = double(it->second);
      }
    }

    while (j < a_k) {
      a_d2[j++] = std::numeric_limits<double>::infinity();
    }
  }

private:
  const std::vector<T>& m_xyz;
  std::vector<Point>    m_points;
  std::optional<Tree>   m_tree;
};

} // namespace

namespace CGALSide {

template <class T>
std::unique_ptr<Cloud<T>>
makeCloud(const std::vector<T>& a_xyz)
{
  return std::make_unique<CloudImpl<T>>(a_xyz);
}

template std::unique_ptr<Cloud<float>>
makeCloud(const std::vector<float>&);
template std::unique_ptr<Cloud<double>>
makeCloud(const std::vector<double>&);

std::size_t
bucketSize()
{
  return CGAL::Sliding_midpoint<CGAL::Search_traits_3<CGAL::Simple_cartesian<double>>>().bucket_size();
}

} // namespace CGALSide
