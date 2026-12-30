// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The libigl side (https://libigl.github.io), built with -DBENCHMARKS_LIBIGL=ON: an igl::AABB<Eigen::MatrixXf, 3> of
// the scene's triangles (a soup, in the scene's order), built with init() and traced with intersect_ray(), which
// returns the first hit. The only translation unit that includes libigl, header-only, with libigl's core only
// (MPL-2.0), and Eigen from Submodules/eigen.
//
// The tree holds the scene's float triangles; libigl tests a ray against a triangle in double (Möller and Trumbore's
// test, intersect_triangle1, on the vertices and the ray converted to double) and returns its t in the tree's float.
// The tree is const once built, and intersect_ray() is a const recursion that keeps no state between calls, so it is
// thread-safe; IGL_PARALLEL_FOR_FORCE_SERIAL (defined by the CMake build) keeps igl::parallel_for from starting
// threads of its own, and the suite's harness runs the rays on one thread and on every thread.

#include <igl/AABB.h>
#include <igl/Hit.h>

#include <Eigen/Core>

#include <cmath>
#include <optional>

#include "Common.hpp"

#ifndef IGL_PARALLEL_FOR_FORCE_SERIAL
#error "libigl's translation unit must define IGL_PARALLEL_FOR_FORCE_SERIAL: no threads of its own in a query"
#endif

#ifndef LIBIGL_VERSION_STRING
#define LIBIGL_VERSION_STRING "unknown"
#endif

namespace {

class LibiglAccel final : public Accel
{
public:
  using MatrixV = Eigen::MatrixXf;
  using MatrixF = Eigen::MatrixXi;
  using Tree    = igl::AABB<MatrixV, 3>;
  using Row     = Tree::RowVectorDIMS;

  explicit LibiglAccel(const Scene& a_scene) : m_scene(a_scene)
  {}

  std::string
  name() const override
  {
    return "libigl " + configuration();
  }

  std::string
  contender() const override
  {
    return "libigl";
  }

  std::string
  configuration() const override
  {
    return "AABB";
  }

  std::vector<std::pair<std::string, std::string>>
  params() const override
  {
    return {{"tree", "igl::AABB<MatrixXf, 3>"},
            {"build", "init (median split, longest axis)"},
            {"query", "intersect_ray (first hit)"},
            {"triangle_test", "intersect_triangle1 (double)"},
            {"parallel_for", "serial"}};
  }

  bool
  threadedBuild() const override
  {
    return false;
  }

  void
  build(bool) override
  {
    // Converting the triangle list to libigl's (V, F) is part of the build: a soup, three vertices per triangle, so
    // that a hit's face is the scene's triangle.
    m_tree.reset();
    const Eigen::Index n = Eigen::Index(m_scene.size());
    m_V.resize(3 * n, 3);
    m_F.resize(n, 3);

    for (Eigen::Index v = 0; v < 3 * n; v++) {
      const float* p = &m_scene.xyz[std::size_t(3 * v)];
      m_V.row(v)     = Row(p[0], p[1], p[2]);
    }

    for (Eigen::Index t = 0; t < n; t++) {
      m_F.row(t) = Eigen::RowVector3i(int(3 * t), int(3 * t + 1), int(3 * t + 2));
    }

    m_tree.emplace();
    m_tree->init(m_V, m_F);
  }

  void
  trace(const Ray3* a_rays, Hit* a_hits, std::size_t a_n) const override
  {
    for (std::size_t i = 0; i < a_n; i++) {
      const Ray3&     r = a_rays[i];
      igl::Hit<float> hit{};

      if (m_tree->intersect_ray(m_V, m_F, Row(r.o[0], r.o[1], r.o[2]), Row(r.d[0], r.d[1], r.d[2]), hit)) {
        a_hits[i] = Hit{hit.t, uint32_t(hit.id)};
      }
      else {
        a_hits[i] = Hit{INFINITY, UINT32_MAX};
      }
    }
  }

private:
  const Scene&        m_scene;
  MatrixV             m_V;
  MatrixF             m_F;
  std::optional<Tree> m_tree;
};

} // namespace

std::unique_ptr<Accel>
makeLibigl(const Scene& a_scene)
{
  return std::make_unique<LibiglAccel>(a_scene);
}

std::string
libiglVersion()
{
  return LIBIGL_VERSION_STRING;
}
