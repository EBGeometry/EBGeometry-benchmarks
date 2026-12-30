// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The CGAL side (https://www.cgal.org), built with -DBENCHMARKS_CGAL=ON: an AABB_tree of the scene's triangles
// (AABB_triangle_primitive_3 over a vector of Triangle_3), traced with first_intersection(), in the kernel CGAL's users
// start from, Exact_predicates_inexact_constructions_kernel (Epick: exact predicates, double constructions), and in
// Simple_cartesian<double>, which the AABB tree's documentation names as its fastest. The only translation unit that
// includes CGAL, compiled with the flags CGAL's CMake configuration asks for (-frounding-math with GCC).
//
// CGAL computes in double: the scene's float triangles and rays convert to double exactly. The tree is const once
// built, and its queries are thread-safe (it guards its lazily built parts with a mutex when CGAL_HAS_THREADS is
// defined; it is built before the first query anyway).

#include <CGAL/AABB_traits_3.h>
#include <CGAL/AABB_tree.h>
#include <CGAL/AABB_triangle_primitive_3.h>
#include <CGAL/Exact_predicates_inexact_constructions_kernel.h>
#include <CGAL/Simple_cartesian.h>
#include <CGAL/version_macros.h>

#include <cmath>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <variant>

#include "Common.hpp"

#ifndef CGAL_HAS_THREADS
#error "CGAL is not configured for threads: its queries would not be thread-safe"
#endif

namespace {

template <class K>
class CGALAccel final : public Accel
{
public:
  using Point     = typename K::Point_3;
  using Triangle  = typename K::Triangle_3;
  using Iterator  = typename std::vector<Triangle>::const_iterator;
  using Primitive = CGAL::AABB_triangle_primitive_3<K, Iterator>;
  using Traits    = CGAL::AABB_traits_3<K, Primitive>;
  using Tree      = CGAL::AABB_tree<Traits>;

  CGALAccel(const Scene& a_scene, std::string a_kernel) : m_scene(a_scene), m_kernel(std::move(a_kernel))
  {}

  std::string
  name() const override
  {
    return "CGAL " + configuration();
  }

  std::string
  contender() const override
  {
    return "CGAL";
  }

  std::string
  configuration() const override
  {
    return std::is_same_v<K, CGAL::Exact_predicates_inexact_constructions_kernel> ? "AABB_tree"
                                                                                  : "AABB_tree, Simple_cartesian";
  }

  std::vector<std::pair<std::string, std::string>>
  params() const override
  {
    return {{"kernel", m_kernel}, {"primitive", "AABB_triangle_primitive_3"}, {"query", "first_intersection"}};
  }

  bool
  threadedBuild() const override
  {
    return false;
  }

  void
  build(bool) override
  {
    // Converting the triangle list to CGAL's triangles is part of the build. Exactly degenerate triangles (collinear
    // vertices), which CGAL's AABB tree must not be given, are left out: no ray crosses them.
    m_tree.reset();
    m_triangles.clear();
    m_prims.clear();
    m_triangles.reserve(m_scene.size());
    m_prims.reserve(m_scene.size());

    for (std::size_t t = 0; t < m_scene.size(); t++) {
      const float*   p = &m_scene.xyz[9 * t];
      const Triangle tri(Point(p[0], p[1], p[2]), Point(p[3], p[4], p[5]), Point(p[6], p[7], p[8]));

      if (!tri.is_degenerate()) {
        m_triangles.push_back(tri);
        m_prims.push_back(static_cast<uint32_t>(t));
      }
    }

    m_tree.emplace(m_triangles.begin(), m_triangles.end());
    m_tree->build();
  }

  void
  trace(const Ray3* a_rays, Hit* a_hits, std::size_t a_n) const override
  {
    using Ray = typename K::Ray_3;

    for (std::size_t i = 0; i < a_n; i++) {
      const Ray3& r = a_rays[i];
      const Point o(r.o[0], r.o[1], r.o[2]);
      const Ray   ray(o, typename K::Vector_3(r.d[0], r.d[1], r.d[2]));
      const auto  hit = m_tree->first_intersection(ray);

      if (!hit) {
        a_hits[i] = Hit{INFINITY, UINT32_MAX};
        continue;
      }

      // The crossing is a point, or a segment for a ray in a triangle's plane (its end nearer the origin first).
      double d2 = 0.0;

      if (const Point* p = std::get_if<Point>(&hit->first)) {
        d2 = CGAL::to_double(CGAL::squared_distance(o, *p));
      }
      else if (const auto* s = std::get_if<typename K::Segment_3>(&hit->first)) {
        d2 = std::min(CGAL::to_double(CGAL::squared_distance(o, s->source())),
                      CGAL::to_double(CGAL::squared_distance(o, s->target())));
      }

      a_hits[i] = Hit{float(std::sqrt(d2)), m_prims[std::size_t(hit->second - m_triangles.begin())]};
    }
  }

private:
  const Scene&          m_scene;
  std::string           m_kernel;
  std::vector<Triangle> m_triangles;
  std::vector<uint32_t> m_prims; // the scene's index of each triangle
  std::optional<Tree>   m_tree;
};

} // namespace

std::unique_ptr<Accel>
makeCGAL(const Scene& a_scene, const std::string& a_kernel)
{
  if (a_kernel == "Epick") {
    return std::make_unique<CGALAccel<CGAL::Exact_predicates_inexact_constructions_kernel>>(a_scene, a_kernel);
  }
  if (a_kernel == "Simple_cartesian") {
    return std::make_unique<CGALAccel<CGAL::Simple_cartesian<double>>>(a_scene, "Simple_cartesian<double>");
  }

  throw std::runtime_error("makeCGAL: unknown kernel " + a_kernel);
}

std::string
cgalVersion()
{
  return CGAL_VERSION_STR;
}
