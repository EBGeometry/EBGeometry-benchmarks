// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The libigl side (https://libigl.github.io): the distance to a triangle mesh with igl::AABB, and its signed distance
// by each sign method of igl::signed_distance. The only translation unit that includes libigl, header-only, with
// libigl's core only (MPL-2.0; nothing from igl::copyleft or its other optional modules), and Eigen from
// Submodules/eigen.
//
// The structures are const once built, and their queries are thread-safe: igl::AABB's squared_distance(), the
// pseudonormal test, WindingNumberAABB's winding_number() (with its default, exact method; only the approximate
// cached method writes to a shared cache) and the fast winding number's computeSolidAngle() are const and keep no
// state between calls. The CMake build defines IGL_PARALLEL_FOR_FORCE_SERIAL for this translation unit, so that
// igl::parallel_for, which libigl's batch queries and some of its builds use, never starts threads: the suite's own
// harness runs the queries, one point per call, on one thread and on every thread, as it runs every library's.

#include <igl/AABB.h>
#include <igl/WindingNumberAABB.h>
#include <igl/fast_winding_number.h>
#include <igl/per_edge_normals.h>
#include <igl/per_face_normals.h>
#include <igl/per_vertex_normals.h>
#include <igl/signed_distance.h>

#include <Eigen/Core>

#include <cmath>
#include <map>
#include <optional>
#include <tuple>

#include "../Common/Bench.hpp"
#include "LibiglSide.hpp"

#ifndef IGL_PARALLEL_FOR_FORCE_SERIAL
#error "libigl's translation unit must define IGL_PARALLEL_FOR_FORCE_SERIAL: no threads of its own in a query"
#endif

#ifndef LIBIGL_VERSION_STRING
#define LIBIGL_VERSION_STRING "unknown"
#endif

namespace {

using MatrixV = Eigen::MatrixXd;
using MatrixF = Eigen::MatrixXi;
using Point   = Eigen::RowVector3d;
using Tree    = igl::AABB<MatrixV, 3>;

// The triangles as a soup: three vertices per triangle, in file order.
void
soup(const std::vector<double>& a_xyz, MatrixV& a_V, MatrixF& a_F)
{
  const Eigen::Index n = Eigen::Index(a_xyz.size() / 9);
  a_V.resize(3 * n, 3);
  a_F.resize(n, 3);

  for (Eigen::Index v = 0; v < 3 * n; v++) {
    a_V.row(v) = Point(a_xyz[std::size_t(3 * v)], a_xyz[std::size_t(3 * v + 1)], a_xyz[std::size_t(3 * v + 2)]);
  }

  for (Eigen::Index t = 0; t < n; t++) {
    a_F.row(t) = Eigen::RowVector3i(int(3 * t), int(3 * t + 1), int(3 * t + 2));
  }
}

// The triangles welded: exact duplicate vertices merged, which the pseudonormals (vertex and edge normals) and the
// winding number's hierarchy (the boundaries of its patches) need. A triangle that welds onto a repeated vertex has
// no area, and is left out.
void
weld(const std::vector<double>& a_xyz, MatrixV& a_V, MatrixF& a_F)
{
  const std::size_t                                 n = a_xyz.size() / 9;
  std::map<std::tuple<double, double, double>, int> index;
  std::vector<double>                               points;
  std::vector<int>                                  faces;
  faces.reserve(3 * n);

  for (std::size_t t = 0; t < n; t++) {
    int f[3];

    for (std::size_t k = 0; k < 3; k++) {
      const std::size_t v = 3 * t + k;
      const auto        it =
        index.emplace(std::make_tuple(a_xyz[3 * v], a_xyz[3 * v + 1], a_xyz[3 * v + 2]), int(points.size() / 3));

      if (it.second) {
        points.insert(points.end(), {a_xyz[3 * v], a_xyz[3 * v + 1], a_xyz[3 * v + 2]});
      }

      f[k] = it.first->second;
    }

    if (f[0] != f[1] && f[1] != f[2] && f[0] != f[2]) {
      faces.insert(faces.end(), {f[0], f[1], f[2]});
    }
  }

  a_V = Eigen::Map<const Eigen::Matrix<double, Eigen::Dynamic, 3, Eigen::RowMajor>>(
    points.data(), Eigen::Index(points.size() / 3), 3);
  a_F = Eigen::Map<const Eigen::Matrix<int, Eigen::Dynamic, 3, Eigen::RowMajor>>(
    faces.data(), Eigen::Index(faces.size() / 3), 3);
}

// igl::AABB over the soup.
class Distance final : public LibiglSide::Mesh
{
public:
  explicit Distance(const std::vector<double>& a_xyz) : m_xyz(a_xyz)
  {}

  void
  build() override
  {
    // Converting the triangle list to libigl's (V, F) is part of the build.
    m_tree.reset();
    soup(m_xyz, m_V, m_F);
    m_tree.emplace();
    m_tree->init(m_V, m_F);
  }

  double
  distance(const double a_x, const double a_y, const double a_z) const override
  {
    int   i = -1;
    Point c;
    return std::sqrt(m_tree->squared_distance(m_V, m_F, Point(a_x, a_y, a_z), i, c));
  }

  double
  value(const double a_x, const double a_y, const double a_z) const override
  {
    return distance(a_x, a_y, a_z);
  }

private:
  const std::vector<double>& m_xyz;
  MatrixV                    m_V;
  MatrixF                    m_F;
  std::optional<Tree>        m_tree;
};

// igl::AABB over the welded mesh, and the sign as igl::signed_distance computes it, by one of its methods. The query
// computes what igl::signed_distance's per-point functions compute (the squared distance from the tree, and s), and
// returns the distance with the sign of s.
class SignedDistance final : public LibiglSide::Mesh
{
public:
  SignedDistance(const std::vector<double>& a_xyz, const LibiglSide::Sign a_sign) : m_xyz(a_xyz), m_sign(a_sign)
  {}

  void
  build() override
  {
    // Welding the triangles, the tree, and the structures of the sign method (as igl::signed_distance builds them)
    // are part of the build.
    m_tree.reset();
    m_hier.reset();
    m_fwn.reset();
    weld(m_xyz, m_V, m_F);
    m_tree.emplace();
    m_tree->init(m_V, m_F);

    switch (m_sign) {
    case LibiglSide::Sign::Pseudonormal: {
      // "Signed Distance Computation Using the Angle Weighted Pseudonormal" [Bærentzen & Aanæs 2005]
      igl::per_face_normals(m_V, m_F, m_FN);
      igl::per_vertex_normals(m_V, m_F, igl::PER_VERTEX_NORMALS_WEIGHTING_TYPE_ANGLE, m_FN, m_VN);
      igl::per_edge_normals(m_V, m_F, igl::PER_EDGE_NORMALS_WEIGHTING_TYPE_UNIFORM, m_FN, m_EN, m_E, m_EMAP);

      break;
    }
    case LibiglSide::Sign::WindingNumber: {
      m_hier.emplace();
      m_hier->set_mesh(m_V, m_F);
      m_hier->grow();

      break;
    }
    case LibiglSide::Sign::FastWindingNumber: {
      m_fwn.emplace();
      igl::fast_winding_number(m_V.cast<float>().eval(), m_F, ExpansionOrder, *m_fwn);

      break;
    }
    }
  }

  double
  distance(const double a_x, const double a_y, const double a_z) const override
  {
    double d = 0.0;
    double s = 0.0;
    query(Point(a_x, a_y, a_z), d, s);
    return s < 0.0 ? -d : d;
  }

  double
  value(const double a_x, const double a_y, const double a_z) const override
  {
    double d = 0.0;
    double s = 0.0;
    query(Point(a_x, a_y, a_z), d, s);
    return s * d;
  }

private:
  // igl::signed_distance's order of the fast winding number's expansion, and its accuracy scale.
  static constexpr int   ExpansionOrder = 2;
  static constexpr float AccuracyScale  = 2.0f;

  void
  query(const Point& a_q, double& a_d, double& a_s) const
  {
    double sqrd = 0.0;
    int    i    = -1;
    Point  c;

    switch (m_sign) {
    case LibiglSide::Sign::Pseudonormal: {
      Point n;
      igl::signed_distance_pseudonormal(*m_tree, m_V, m_F, m_FN, m_VN, m_EN, m_EMAP, a_q, a_s, sqrd, i, c, n);

      break;
    }
    case LibiglSide::Sign::WindingNumber: {
      igl::signed_distance_winding_number(*m_tree, m_V, m_F, *m_hier, a_q, a_s, sqrd, i, c);

      break;
    }
    case LibiglSide::Sign::FastWindingNumber: {
      // igl::signed_distance_fast_winding_number(q, ...)'s two steps, kept apart: it returns their product.
      sqrd           = m_tree->squared_distance(m_V, m_F, a_q, i, c);
      const double w = igl::fast_winding_number(*m_fwn, AccuracyScale, a_q.cast<float>().eval());
      a_s            = 1.0 - 2.0 * std::abs(w);

      break;
    }
    }

    a_d = std::sqrt(sqrd);
  }

  const std::vector<double>&                         m_xyz;
  LibiglSide::Sign                                   m_sign;
  MatrixV                                            m_V;
  MatrixF                                            m_F;
  std::optional<Tree>                                m_tree;
  MatrixV                                            m_FN, m_VN, m_EN;
  MatrixF                                            m_E;
  Eigen::VectorXi                                    m_EMAP;
  std::optional<igl::WindingNumberAABB<double, int>> m_hier;
  std::optional<igl::FastWindingNumberBVH>           m_fwn;
};

} // namespace

namespace LibiglSide {

std::unique_ptr<Mesh>
makeDistance(const std::vector<double>& a_xyz)
{
  return std::make_unique<Distance>(a_xyz);
}

std::unique_ptr<Mesh>
makeSignedDistance(const std::vector<double>& a_xyz, const Sign a_sign)
{
  return std::make_unique<SignedDistance>(a_xyz, a_sign);
}

std::vector<double>
signedDistances(const std::vector<double>& a_xyz, const std::vector<double>& a_points, const int a_threads)
{
  MatrixV V;
  MatrixF F;
  weld(a_xyz, V, F);

  Tree tree;
  tree.init(V, F);

  igl::WindingNumberAABB<double, int> hier;
  hier.set_mesh(V, F);
  hier.grow();

  const std::size_t   n = a_points.size() / 3;
  std::vector<double> out(n, 0.0);

  Bench::parallelChunks(n, a_threads, 256, [&](const std::size_t a_begin, const std::size_t a_count) {
    for (std::size_t k = a_begin; k < a_begin + a_count; k++) {
      const Point  q(a_points[3 * k], a_points[3 * k + 1], a_points[3 * k + 2]);
      int          i = -1;
      Point        c;
      const double d = std::sqrt(tree.squared_distance(V, F, q, i, c));
      const double w = hier.winding_number(q);
      out[k]         = w > 0.5 ? -d : d;
    }
  });

  return out;
}

std::string
version()
{
  return LIBIGL_VERSION_STRING;
}

std::string
eigenVersion()
{
  return std::to_string(EIGEN_MAJOR_VERSION) + "." + std::to_string(EIGEN_MINOR_VERSION) + "." +
         std::to_string(EIGEN_PATCH_VERSION);
}

} // namespace LibiglSide
