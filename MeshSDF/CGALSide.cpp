// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The CGAL side (https://www.cgal.org): the distance to a triangle mesh with CGAL's AABB_tree, and the sign with
// Side_of_triangle_mesh from its Polygon Mesh Processing package. The only translation unit that includes CGAL.
//
// Both structures are const once built, and their queries are thread-safe: the AABB tree and Side_of_triangle_mesh
// guard their lazily built parts (the tree, its k-d tree of hints) with a mutex when CGAL_HAS_THREADS is defined, and
// everything here is built before the first query anyway.

#include <CGAL/AABB_face_graph_triangle_primitive.h>
#include <CGAL/AABB_traits_3.h>
#include <CGAL/AABB_tree.h>
#include <CGAL/AABB_triangle_primitive_3.h>
#include <CGAL/Exact_predicates_inexact_constructions_kernel.h>
#include <CGAL/Polygon_mesh_processing/orient_polygon_soup.h>
#include <CGAL/Polygon_mesh_processing/polygon_soup_to_polygon_mesh.h>
#include <CGAL/Polygon_mesh_processing/self_intersections.h>
#include <CGAL/Side_of_triangle_mesh.h>
#include <CGAL/Simple_cartesian.h>
#include <CGAL/Surface_mesh.h>
#include <CGAL/boost/graph/helpers.h>
#include <CGAL/version_macros.h>

#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <tuple>

#include "../Common/Bench.hpp"
#include "CGALSide.hpp"

#ifndef CGAL_HAS_THREADS
#error "CGAL is not configured for threads: its queries would not be thread-safe"
#endif

namespace {

using Epick = CGAL::Exact_predicates_inexact_constructions_kernel;
using SC    = CGAL::Simple_cartesian<double>;

template <class K>
typename K::Point_3
vertex(const std::vector<double>& a_xyz, const std::size_t a_i)
{
  return typename K::Point_3(a_xyz[3 * a_i], a_xyz[3 * a_i + 1], a_xyz[3 * a_i + 2]);
}

// AABB_tree over a vector of triangles.
template <class K>
class Distance final : public CGALSide::Mesh
{
public:
  using Triangle  = typename K::Triangle_3;
  using Iterator  = typename std::vector<Triangle>::const_iterator;
  using Primitive = CGAL::AABB_triangle_primitive_3<K, Iterator>;
  using Traits    = CGAL::AABB_traits_3<K, Primitive>;
  using Tree      = CGAL::AABB_tree<Traits>;

  explicit Distance(const std::vector<double>& a_xyz) : m_xyz(a_xyz)
  {}

  void
  build() override
  {
    // Converting the triangle list to CGAL's triangles is part of the build.
    m_tree.reset();
    m_triangles.clear();
    m_triangles.reserve(m_xyz.size() / 9);
    m_degenerate = 0;

    for (std::size_t t = 0; t < m_xyz.size() / 9; t++) {
      const Triangle tri(vertex<K>(m_xyz, 3 * t), vertex<K>(m_xyz, 3 * t + 1), vertex<K>(m_xyz, 3 * t + 2));

      if (tri.is_degenerate()) {
        m_degenerate++;
        continue;
      }

      m_triangles.push_back(tri);
    }

    m_tree.emplace(m_triangles.begin(), m_triangles.end());
    m_tree->build();
    m_tree->accelerate_distance_queries();
  }

  double
  distance(const double a_x, const double a_y, const double a_z) const override
  {
    return std::sqrt(CGAL::to_double(m_tree->squared_distance(typename K::Point_3(a_x, a_y, a_z))));
  }

  std::size_t
  degenerate() const override
  {
    return m_degenerate;
  }

private:
  const std::vector<double>& m_xyz;
  std::vector<Triangle>      m_triangles;
  std::optional<Tree>        m_tree;
  std::size_t                m_degenerate = 0;
};

using SurfaceMesh = CGAL::Surface_mesh<Epick::Point_3>;

// The triangles as a polygon soup: exact duplicate vertices merged, exactly degenerate triangles left out.
struct Soup
{
  std::vector<Epick::Point_3>             points;
  std::vector<std::array<std::size_t, 3>> faces;
  std::size_t                             degenerate = 0;
};

Soup
weld(const std::vector<double>& a_xyz)
{
  const std::size_t                                         n = a_xyz.size() / 9;
  Soup                                                      soup;
  std::map<std::tuple<double, double, double>, std::size_t> index;
  soup.faces.reserve(n);

  for (std::size_t t = 0; t < n; t++) {
    std::array<std::size_t, 3> f{};

    for (std::size_t k = 0; k < 3; k++) {
      const std::size_t v = 3 * t + k;
      const auto        it =
        index.emplace(std::make_tuple(a_xyz[3 * v], a_xyz[3 * v + 1], a_xyz[3 * v + 2]), soup.points.size());

      if (it.second) {
        soup.points.push_back(vertex<Epick>(a_xyz, v));
      }

      f[k] = it.first->second;
    }

    const auto& p = soup.points;

    if (f[0] == f[1] || f[1] == f[2] || f[0] == f[2] || CGAL::collinear(p[f[0]], p[f[1]], p[f[2]])) {
      soup.degenerate++;
      continue;
    }

    soup.faces.push_back(f);
  }

  return soup;
}

// AABB_tree of a Surface_mesh's faces, and Side_of_triangle_mesh on the same tree.
class SignedDistance final : public CGALSide::Mesh
{
public:
  using Primitive = CGAL::AABB_face_graph_triangle_primitive<SurfaceMesh>;
  using Traits    = CGAL::AABB_traits_3<Epick, Primitive>;
  using Tree      = CGAL::AABB_tree<Traits>;
  using Side      = CGAL::Side_of_triangle_mesh<SurfaceMesh, Epick, CGAL::Default, Tree>;

  // Whether the welded soup is a polygon mesh as it is, or must first be oriented (orient_polygon_soup duplicates the
  // vertices of a non-manifold or inconsistently oriented soup) for polygon_soup_to_polygon_mesh to take it, is a
  // property of the input: checked here, once and untimed, as EBGeometry's reader checks the file untimed.
  explicit SignedDistance(const std::vector<double>& a_xyz) : m_xyz(a_xyz)
  {
    m_orient = !CGAL::Polygon_mesh_processing::is_polygon_soup_a_polygon_mesh(weld(a_xyz).faces);
  }

  void
  build() override
  {
    // Welding the triangles into a Surface_mesh (and orienting them, if they must be) is part of the build.
    m_side.reset();
    m_tree.reset();
    m_mesh.clear();

    Soup soup    = weld(m_xyz);
    m_degenerate = soup.degenerate;

    if (m_orient) {
      CGAL::Polygon_mesh_processing::orient_polygon_soup(soup.points, soup.faces);
    }

    CGAL::Polygon_mesh_processing::polygon_soup_to_polygon_mesh(soup.points, soup.faces, m_mesh);

    m_tree.emplace(faces(m_mesh).first, faces(m_mesh).second, m_mesh);
    m_tree->build();
    m_tree->accelerate_distance_queries();
    m_side.emplace(*m_tree);
  }

  double
  distance(const double a_x, const double a_y, const double a_z) const override
  {
    const Epick::Point_3     p(a_x, a_y, a_z);
    const double             d    = std::sqrt(CGAL::to_double(m_tree->squared_distance(p)));
    const CGAL::Bounded_side side = (*m_side)(p);

    return side == CGAL::ON_BOUNDED_SIDE ? -d : (side == CGAL::ON_BOUNDARY ? 0.0 : d);
  }

  std::size_t
  degenerate() const override
  {
    return m_degenerate;
  }

  // Whether the built mesh is closed, which Side_of_triangle_mesh requires.
  bool
  closed() const
  {
    return CGAL::is_closed(m_mesh);
  }

  // Whether the built mesh intersects itself (exact predicates).
  bool
  selfIntersecting() const
  {
    return CGAL::Polygon_mesh_processing::does_self_intersect(m_mesh);
  }

private:
  const std::vector<double>& m_xyz;
  bool                       m_orient = false;
  SurfaceMesh                m_mesh;
  std::optional<Tree>        m_tree;
  std::optional<Side>        m_side;
  std::size_t                m_degenerate = 0;
};

} // namespace

namespace CGALSide {

std::unique_ptr<Mesh>
makeDistance(const std::vector<double>& a_xyz, const Kernel a_kernel)
{
  if (a_kernel == Kernel::Epick) {
    return std::make_unique<Distance<Epick>>(a_xyz);
  }

  return std::make_unique<Distance<SC>>(a_xyz);
}

std::unique_ptr<Mesh>
makeSignedDistance(const std::vector<double>& a_xyz)
{
  return std::make_unique<SignedDistance>(a_xyz);
}

std::vector<double>
signedDistances(const std::vector<double>& a_xyz, const std::vector<double>& a_points, const int a_threads)
{
  SignedDistance sdf(a_xyz);
  sdf.build();

  if (!sdf.closed()) {
    return {};
  }

  const std::size_t   n = a_points.size() / 3;
  std::vector<double> out(n, 0.0);

  Bench::parallelChunks(n, a_threads, 256, [&](const std::size_t a_begin, const std::size_t a_count) {
    for (std::size_t i = a_begin; i < a_begin + a_count; i++) {
      out[i] = sdf.distance(a_points[3 * i], a_points[3 * i + 1], a_points[3 * i + 2]);
    }
  });

  return out;
}

Certificate
certify(const std::vector<double>& a_xyz)
{
  SignedDistance sdf(a_xyz);
  sdf.build();

  Certificate c;
  c.closed           = sdf.closed();
  c.selfIntersecting = sdf.selfIntersecting();
  return c;
}

std::string
version()
{
  return CGAL_VERSION_STR;
}

} // namespace CGALSide
