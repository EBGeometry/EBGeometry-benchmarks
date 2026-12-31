// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Benchmark: the distance from a point to a triangle mesh (the closest point on its surface, unsigned).
// EBGeometry's TriMeshSDF against fcpw (https://github.com/rohan-sawhney/fcpw) and TriangleMeshDistance
// (https://github.com/InteractiveComputerGraphics/TriangleMeshDistance).
//
// The same work for every library:
//   - One triangle list, read once by EBGeometry's reader (untimed); each library builds its own structure
//     from it (timed, including converting the triangles to the library's input format).
//   - Two query sets, drawn from a fixed random sequence: uniform in the mesh's box grown by half its size
//     ("box"), and near the surface, within 1% of the box's diagonal of a random point on a random
//     triangle ("shell"), where the structures do the most work.
//   - Queries run on one thread, then on every thread (static chunks; the structures are read-only).
// Precision groups: fcpw works in float, TriangleMeshDistance in double; EBGeometry runs in both, so
// that each group has its baseline. EBGeometry computes a signed distance (its purpose) and the others
// an unsigned one; the comparison is on the unsigned distance, which is checked against a double
// brute force over every triangle on a sample of each query set.
//
// With -DBENCHMARKS_CGAL=ON, CGAL (https://www.cgal.org) joins the double group: its AABB_tree (unsigned), and its
// AABB_tree with Side_of_triangle_mesh (signed, the way CGAL's users compute a signed distance), in CGALSide.cpp.
// With -DBENCHMARKS_LIBIGL=ON, libigl (https://libigl.github.io) joins it too: its igl::AABB (unsigned), and its
// signed distance by each sign method of igl::signed_distance, in LibiglSide.cpp.
//
// In a build with either, the program also compares every library's sign (inside or outside) with a referee's, on
// every query and on points very near the surface (untimed, printed): how often, and how near the surface, each
// library's sign differs from it. The referee is CGAL's exact inside test, Side_of_triangle_mesh, on a mesh that CGAL
// certifies closed and free of self-intersections, where inside and outside are defined; on any other mesh (open, or
// intersecting itself), it is libigl's generalized winding number, inside where it is above 1/2.

#ifndef BENCHMARK_MODELS_DIR
#define BENCHMARK_MODELS_DIR "../Submodules/common-3d-test-models/data"
#endif

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include <EBGeometry.hpp>

#include <fcpw/fcpw.h>
#include <tmd/TriangleMeshDistance.h>

#include "../Common/Bench.hpp"

#if defined(BENCHMARKS_WITH_CGAL)
#include "CGALSide.hpp"
#endif

#if defined(BENCHMARKS_WITH_LIBIGL)
#include "LibiglSide.hpp"
#endif

// The sign comparison needs a referee: CGAL's or libigl's.
#if defined(BENCHMARKS_WITH_CGAL) || defined(BENCHMARKS_WITH_LIBIGL)
#define MESHSDF_SIGNS 1
#endif

namespace {

constexpr uint64_t    QuerySeed     = 20261219ull;
constexpr std::size_t SampleSize    = 1000; // queries checked against the brute force, per query set
constexpr std::size_t Chunk         = 256;
constexpr std::size_t MaxLeafGroups = 4; // TriMeshSDF: groups of W triangles per leaf at most

const char* const Benchmark = "closest-point";

using Params = std::vector<std::pair<std::string, std::string>>;

struct D3
{
  double x, y, z;
};

D3
operator-(const D3& a, const D3& b)
{
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}

D3
operator+(const D3& a, const D3& b)
{
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}

D3
operator*(const double s, const D3& a)
{
  return {s * a.x, s * a.y, s * a.z};
}

double
dot(const D3& a, const D3& b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The mesh, as read once: three vertices per triangle, in double.
struct Mesh
{
  std::string     name;
  std::vector<D3> v; // 3 per triangle
  D3              lo{}, hi{};

  std::size_t
  size() const
  {
    return v.size() / 3;
  }

  double
  diagonal() const
  {
    const D3 d = hi - lo;
    return std::sqrt(dot(d, d));
  }
};

// The squared distance from p to triangle (a, b, c): Ericson, Real-Time Collision Detection, 5.1.5.
double
pointTriangle2(const D3& p, const D3& a, const D3& b, const D3& c)
{
  const D3     ab = b - a, ac = c - a, ap = p - a;
  const double d1 = dot(ab, ap), d2 = dot(ac, ap);

  auto dist2 = [&](const D3& q) {
    const D3 d = p - q;
    return dot(d, d);
  };

  if (d1 <= 0.0 && d2 <= 0.0) {
    return dist2(a);
  }

  const D3     bp = p - b;
  const double d3 = dot(ab, bp), d4 = dot(ac, bp);

  if (d3 >= 0.0 && d4 <= d3) {
    return dist2(b);
  }

  const double vc = d1 * d4 - d3 * d2;

  if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
    return dist2(a + (d1 / (d1 - d3)) * ab);
  }

  const D3     cp = p - c;
  const double d5 = dot(ab, cp), d6 = dot(ac, cp);

  if (d6 >= 0.0 && d5 <= d6) {
    return dist2(c);
  }

  const double vb = d5 * d2 - d1 * d6;

  if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
    return dist2(a + (d2 / (d2 - d6)) * ac);
  }

  const double va = d3 * d6 - d5 * d4;

  if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
    return dist2(b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b));
  }

  const double denom = 1.0 / (va + vb + vc);
  return dist2(a + (vb * denom) * ab + (vc * denom) * ac);
}

double
bruteForce(const Mesh& a_mesh, const D3& a_p)
{
  double best = std::numeric_limits<double>::infinity();

  for (std::size_t t = 0; t < a_mesh.size(); t++) {
    best = std::min(best, pointTriangle2(a_p, a_mesh.v[3 * t], a_mesh.v[3 * t + 1], a_mesh.v[3 * t + 2]));
  }

  return std::sqrt(best);
}

struct QuerySet
{
  std::string              name;
  std::vector<D3>          points;
  std::vector<std::size_t> sample;
  std::vector<double>      truth;
};

QuerySet
boxQueries(const Mesh& a_mesh, const std::size_t a_n)
{
  QuerySet   q{"closest-point-box", {}, {}, {}};
  Bench::Rng rng{QuerySeed};
  const D3   c = 0.5 * (a_mesh.lo + a_mesh.hi);
  const D3   h = 0.75 * (a_mesh.hi - a_mesh.lo);

  for (std::size_t i = 0; i < a_n; i++) {
    const double u = 2.0 * rng.uniform() - 1.0;
    const double v = 2.0 * rng.uniform() - 1.0;
    const double w = 2.0 * rng.uniform() - 1.0;
    q.points.push_back({c.x + u * h.x, c.y + v * h.y, c.z + w * h.z});
  }

  return q;
}

QuerySet
shellQueries(const Mesh& a_mesh, const std::size_t a_n)
{
  QuerySet     q{"closest-point-shell", {}, {}, {}};
  Bench::Rng   rng{QuerySeed + 1};
  const double band = 0.01 * a_mesh.diagonal();

  for (std::size_t i = 0; i < a_n; i++) {
    const std::size_t t = std::size_t(rng.uniform() * double(a_mesh.size()));
    double            u = rng.uniform();
    double            v = rng.uniform();

    if (u + v > 1.0) {
      u = 1.0 - u;
      v = 1.0 - v;
    }

    const D3 a = a_mesh.v[3 * t], b = a_mesh.v[3 * t + 1], c = a_mesh.v[3 * t + 2];
    const D3 p = a + u * (b - a) + v * (c - a);

    // An offset in a random direction, of a random length within the band.
    const double dx = rng.normal(), dy = rng.normal(), dz = rng.normal();
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double r   = band * rng.uniform() / (len > 0.0 ? len : 1.0);
    q.points.push_back({p.x + r * dx, p.y + r * dy, p.z + r * dz});
  }

  return q;
}

template <class T>
bool
agrees(const double a_got, const double a_truth, const double a_diag)
{
  const double tol = std::is_same_v<T, float> ? 1.0e-4 : 1.0e-9;
  return std::abs(a_got - a_truth) <= tol * a_truth + 1.0e-6 * a_diag;
}

// Runs one library over both query sets. Lib provides:
//   void build();
//   double distance(const D3& p) const;   -- unsigned distance to the surface
//   std::optional<std::size_t> memoryBytes() const;
template <class T, class Lib>
void
run(Lib&                         a_lib,
    const Mesh&                  a_mesh,
    const std::vector<QuerySet>& a_sets,
    const std::string&           a_contender,
    const std::string&           a_configuration,
    const Params&                a_params,
    const bool                   a_baseline,
    const Bench::Options&        a_opt,
    std::vector<Bench::Result>&  a_out)
{
  Bench::pin(a_opt.pinCpu);
  const Bench::Stats build = Bench::timeMs(a_opt.reps, [&]() { a_lib.build(); });
  Bench::pin(-1);

  for (const auto& q : a_sets) {
    const std::size_t n = q.points.size();

    Bench::Result r;
    r.benchmark     = Benchmark;
    r.input         = a_mesh.name;
    r.inputSize     = a_mesh.size();
    r.seed          = QuerySeed;
    r.query         = q.name;
    r.precision     = std::is_same_v<T, float> ? "float" : "double";
    r.unit          = "queries";
    r.queries       = n;
    r.contender     = a_contender;
    r.configuration = a_configuration;
    r.params        = a_params;
    r.baseline      = a_baseline;
    r.memoryBytes   = a_lib.memoryBytes();
    r.builds.push_back({1, build});

    std::vector<double> sinks(std::size_t(a_opt.threads), 0.0);

    auto queries = [&](const int a_threads) {
      Bench::parallelChunks(n, a_threads, Chunk, [&](std::size_t b, std::size_t m) {
        double s = 0.0;

        for (std::size_t i = b; i < b + m; i++) {
          s += a_lib.distance(q.points[i]);
        }

        sinks[(b / Chunk) % std::size_t(a_threads)] += s;
      });
    };

    Bench::pin(a_opt.pinCpu);
    r.rates.push_back({1, Bench::timeRate(a_opt.reps, n, [&]() { queries(1); })});
    Bench::pin(-1);
    r.rates.push_back({a_opt.threads, Bench::timeRate(a_opt.reps, n, [&]() { queries(a_opt.threads); })});

    Bench::Check c;
    c.reference = "brute-force";

    for (std::size_t s = 0; s < q.sample.size(); s++) {
      c.checked++;

      if (!agrees<T>(a_lib.distance(q.points[q.sample[s]]), q.truth[s], a_mesh.diagonal())) {
        c.mismatches++;
        c.unexplained++;
      }
    }

    r.checks.push_back(c);
    a_out.push_back(r);
  }
}

// ---------------------------------------------------------------------------------------------
// The libraries
// ---------------------------------------------------------------------------------------------

template <class T, std::size_t W>
struct EBGeometryMesh
{
  using SDF = EBGeometry::TriMeshSDF<T, 4, W>;

  const Mesh&                          mesh;
  std::vector<EBGeometry::Triangle<T>> triangles;
  std::optional<EBGeometry::Pool>      pool;
  std::optional<SDF>                   sdf;

  void
  build()
  {
    sdf.reset();
    pool.emplace(EBGeometry::hostMemoryResource());
    sdf.emplace(triangles, *pool, EBGeometry::BVH::Construction::SAH, MaxLeafGroups);
  }

  double
  distance(const D3& p) const
  {
    return double(std::abs(sdf->signedDistance(EBGeometry::Vec3T<T>(T(p.x), T(p.y), T(p.z)))));
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return pool->usedBytes();
  }
};

struct Fcpw
{
  const Mesh&                   mesh;
  std::optional<fcpw::Scene<3>> scene;

  void
  build()
  {
    // fcpw takes vertices and triangle indices: an unwelded soup, three vertices per triangle (the
    // closest point does not depend on vertices being shared). Building it is part of fcpw's build.
    scene.reset();
    std::vector<fcpw::Vector<3>> V;
    std::vector<fcpw::Vector3i>  F;
    V.reserve(mesh.v.size());
    F.reserve(mesh.size());

    for (std::size_t t = 0; t < mesh.size(); t++) {
      for (int k = 0; k < 3; k++) {
        const D3& p = mesh.v[3 * t + std::size_t(k)];
        V.emplace_back(float(p.x), float(p.y), float(p.z));
      }

      F.emplace_back(int(3 * t), int(3 * t + 1), int(3 * t + 2));
    }

    scene.emplace();
    scene->setObjectCount(1);
    scene->setObjectVertices(V, 0);
    scene->setObjectTriangles(F, 0);
    scene->build(fcpw::AggregateType::Bvh_SurfaceArea, true /* vectorized (Enoki) */);
  }

  double
  distance(const D3& p) const
  {
    fcpw::Interaction<3> it;
    scene->findClosestPoint(fcpw::Vector<3>(float(p.x), float(p.y), float(p.z)), it);
    return double(it.d);
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};

struct Tmd
{
  const Mesh&                              mesh;
  std::optional<tmd::TriangleMeshDistance> tree;

  void
  build()
  {
    tree.reset();
    std::vector<double> vertices;
    std::vector<int>    triangles;
    vertices.reserve(3 * mesh.v.size());
    triangles.reserve(mesh.v.size());

    for (std::size_t i = 0; i < mesh.v.size(); i++) {
      vertices.push_back(mesh.v[i].x);
      vertices.push_back(mesh.v[i].y);
      vertices.push_back(mesh.v[i].z);
      triangles.push_back(int(i));
    }

    tree.emplace(vertices.data(), mesh.v.size(), triangles.data(), mesh.size());
  }

  double
  distance(const D3& p) const
  {
    return tree->unsigned_distance(std::array<double, 3>{p.x, p.y, p.z}).distance;
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};

#if defined(MESHSDF_SIGNS)
// A CGAL structure (CGALSide.cpp) or a libigl one (LibiglSide.cpp), behind its plain interface; the comparison uses
// the unsigned distance.
template <class Interface>
struct Opaque
{
  std::unique_ptr<Interface> mesh;

  void
  build()
  {
    mesh->build();
  }

  double
  distance(const D3& p) const
  {
    return std::abs(mesh->distance(p.x, p.y, p.z));
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};

// TriangleMeshDistance over the mesh with its exact duplicate vertices merged, as its signed distance needs.
tmd::TriangleMeshDistance
weldedTmd(const Mesh& a_mesh)
{
  std::map<std::tuple<double, double, double>, int> index;
  std::vector<double>                               vertices;
  std::vector<int>                                  triangles;

  for (const auto& p : a_mesh.v) {
    const auto it = index.emplace(std::make_tuple(p.x, p.y, p.z), int(vertices.size() / 3));

    if (it.second) {
      vertices.insert(vertices.end(), {p.x, p.y, p.z});
    }

    triangles.push_back(it.first->second);
  }

  return tmd::TriangleMeshDistance(vertices.data(), vertices.size() / 3, triangles.data(), triangles.size() / 3);
}

// Points for the sign comparison only: very near the surface, where signs are hard. From a random point of a random
// triangle (inside it, on one of its edges, or at one of its vertices, a third each: where the sign of a pseudonormal
// changes), in a random direction, at a distance log-uniform from 1e-10 to 1e-3 of the box's diagonal.
std::vector<D3>
nearSurfacePoints(const Mesh& a_mesh, const std::size_t a_n)
{
  Bench::Rng      rng{QuerySeed + 2};
  std::vector<D3> out;
  out.reserve(a_n);

  for (std::size_t i = 0; i < a_n; i++) {
    const std::size_t t = std::size_t(rng.uniform() * double(a_mesh.size()));
    const D3          a = a_mesh.v[3 * t], b = a_mesh.v[3 * t + 1], c = a_mesh.v[3 * t + 2];
    double            u = rng.uniform();
    double            v = rng.uniform();

    if (i % 3 == 1) {
      v = 0.0; // on the edge a-b
    }
    else if (i % 3 == 2) {
      u = v = 0.0; // at the vertex a
    }
    else if (u + v > 1.0) {
      u = 1.0 - u;
      v = 1.0 - v;
    }

    const D3     p  = a + u * (b - a) + v * (c - a);
    const double dx = rng.normal(), dy = rng.normal(), dz = rng.normal();
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double r   = a_mesh.diagonal() * std::pow(10.0, -10.0 + 7.0 * rng.uniform()) / (len > 0.0 ? len : 1.0);
    out.push_back({p.x + r * dx, p.y + r * dy, p.z + r * dz});
  }

  return out;
}

// The sign comparison: each library's inside/outside answer against the referee's (CGAL's Side_of_triangle_mesh, or
// libigl's generalized winding number), on every query of both sets and on nearSurfacePoints(). A point the referee
// puts on the surface is not compared. Disagreements are counted by the point's distance from the surface, relative
// to the box's diagonal.
struct SignTally
{
  // Below 1e-9, 1e-8, 1e-7, 1e-6 and 1e-3 of the diagonal, and beyond.
  static constexpr int    Bands                = 6;
  static constexpr double BandEdges[Bands - 1] = {1.0e-9, 1.0e-8, 1.0e-7, 1.0e-6, 1.0e-3};

  std::string              name;
  std::size_t              compared = 0;
  std::size_t              differ   = 0;
  std::size_t              band[Bands]{};
  double                   farthest = 0.0; // the largest distance of a difference, of the diagonal
  std::vector<std::string> examples;
};

struct SignReferee
{
  std::vector<D3>     points;   // every query of both sets
  std::vector<double> distance; // the referee's signed distance of each (0: on the surface)
  std::size_t         onSurface = 0;
  double              diagonal  = 0.0;

  // a_inside(p): whether the library puts p inside (its sign), evaluated on a_threads threads.
  template <class Inside>
  SignTally
  tally(const std::string& a_name, Inside&& a_inside, const int a_threads) const
  {
    std::vector<char> inside(points.size(), 0);
    Bench::parallelChunks(points.size(), a_threads, Chunk, [&](std::size_t b, std::size_t m) {
      for (std::size_t i = b; i < b + m; i++) {
        inside[i] = a_inside(points[i]) ? 1 : 0;
      }
    });

    SignTally t;
    t.name = a_name;

    for (std::size_t i = 0; i < points.size(); i++) {
      if (distance[i] == 0.0) {
        continue;
      }

      t.compared++;

      if ((inside[i] != 0) != (distance[i] < 0.0)) {
        const double rel = std::abs(distance[i]) / diagonal;
        t.differ++;
        int b = 0;

        while (b < SignTally::Bands - 1 && rel >= SignTally::BandEdges[b]) {
          b++;
        }

        t.band[b]++;
        t.farthest = std::max(t.farthest, rel);

        if (t.examples.size() < 3) {
          char buf[160];
          std::snprintf(buf,
                        sizeof(buf),
                        "(%.9g, %.9g, %.9g), the referee's signed distance %.3g",
                        points[i].x,
                        points[i].y,
                        points[i].z,
                        distance[i]);
          t.examples.push_back(buf);
        }
      }
    }

    return t;
  }
};
#endif

template <class T>
std::vector<EBGeometry::Triangle<T>>
trianglesIn(const std::string& a_file)
{
  return EBGeometry::Parser::readIntoTriangles<T>(a_file);
}

} // namespace

int
main(int argc, char** argv)
{
  const Bench::Options opt  = Bench::parse(argc, argv);
  std::string          file = BENCHMARK_MODELS_DIR "/armadillo.obj";

  for (std::size_t i = 0; i < opt.rest.size(); i++) {
    if (opt.rest[i] == "--mesh" && i + 1 < opt.rest.size()) {
      file = opt.rest[++i];
    }
    else {
      std::printf("usage: MeshSDF [--mesh FILE] [options]\n  --mesh FILE    the mesh (default: armadillo)\n%s",
                  Bench::commonUsage());
      return opt.rest[i] == "--help" ? 0 : 1;
    }
  }

  // The mesh, read once by EBGeometry's reader, in float (fcpw's precision) and in double.
  const auto trisF = trianglesIn<float>(file);
  const auto trisD = trianglesIn<double>(file);

  Mesh mesh;
  mesh.name = file.substr(file.find_last_of("/\\") + 1);
  mesh.name = mesh.name.substr(0, mesh.name.find_last_of('.'));
  mesh.lo   = {+1e300, +1e300, +1e300};
  mesh.hi   = {-1e300, -1e300, -1e300};

  for (const auto& t : trisD) {
    for (const auto& p : t.getVertexPositions()) {
      const D3 d{p[0], p[1], p[2]};
      mesh.v.push_back(d);
      mesh.lo = {std::min(mesh.lo.x, d.x), std::min(mesh.lo.y, d.y), std::min(mesh.lo.z, d.z)};
      mesh.hi = {std::max(mesh.hi.x, d.x), std::max(mesh.hi.y, d.y), std::max(mesh.hi.z, d.z)};
    }
  }

  const std::size_t n = opt.quick ? 10000 : 200000;

  std::vector<QuerySet> sets = {boxQueries(mesh, n), shellQueries(mesh, n)};

  for (auto& q : sets) {
    const std::size_t m = std::min(SampleSize, q.points.size());

    for (std::size_t s = 0; s < m; s++) {
      q.sample.push_back(s * q.points.size() / m);
    }

    q.truth.resize(m);
    Bench::parallelChunks(m, opt.threads, 1, [&](std::size_t b, std::size_t k) {
      for (std::size_t s = b; s < b + k; s++) {
        q.truth[s] = bruteForce(mesh, q.points[q.sample[s]]);
      }
    });
  }

  std::string doubles = "TriangleMeshDistance";
#if defined(BENCHMARKS_WITH_CGAL)
  doubles += ", CGAL " + CGALSide::version();
#endif
#if defined(BENCHMARKS_WITH_LIBIGL)
  doubles += ", libigl " + LibiglSide::version() + " (Eigen " + LibiglSide::eigenVersion() + ")";
#endif
  std::printf("Closest point on a mesh: EBGeometry TriMeshSDF vs fcpw (float) and %s (double)\n", doubles.c_str());
  std::printf("  %s, %zu triangles; %zu queries per set (box, shell)\n", file.c_str(), mesh.size(), n);
  std::printf("  timing: one warm-up, then %d repetitions (median); 1 thread%s and %d threads\n",
              opt.reps,
              opt.pinCpu >= 0 ? (", pinned to CPU " + std::to_string(opt.pinCpu)).c_str() : "",
              opt.threads);

  std::vector<Bench::Result> results;

#if defined(MESHSDF_SIGNS)
  // CGAL's and libigl's input: the same triangles, nine doubles each (untimed, like the others' triangle lists).
  std::vector<double> xyz;
  xyz.reserve(3 * mesh.v.size());

  for (const auto& p : mesh.v) {
    xyz.insert(xyz.end(), {p.x, p.y, p.z});
  }

  // The referee of the signs. CGAL's Side_of_triangle_mesh where CGAL certifies the welded mesh closed and free of
  // self-intersections; otherwise libigl's generalized winding number; without libigl, no referee.
  enum class RefereeKind
  {
    None,
    CGAL,
    Libigl
  };

  RefereeKind refereeKind = RefereeKind::None;
  std::string certificate = "not certified (a build without CGAL)";
#if defined(BENCHMARKS_WITH_CGAL)
  const CGALSide::Certificate cert = CGALSide::certify(xyz);

  if (cert.closed && !cert.selfIntersecting) {
    refereeKind = RefereeKind::CGAL;
    certificate = "closed and free of self-intersections, by CGAL";
  }
  else {
    certificate = !cert.closed
                    ? (cert.selfIntersecting ? "not closed, and intersects itself, by CGAL" : "not closed, by CGAL")
                    : "closed, and intersects itself, by CGAL";
  }
#endif
#if defined(BENCHMARKS_WITH_LIBIGL)
  if (refereeKind == RefereeKind::None) {
    refereeKind = RefereeKind::Libigl;
  }
#endif

  // A mesh that encloses no volume (a sheet, such as a flat or zero-thickness model) has no inside or outside to
  // compare: its volume by the divergence theorem, against its box's, says so. No referee then.
  double volume = 0.0;

  for (std::size_t t = 0; t < mesh.size(); t++) {
    const D3& a = mesh.v[3 * t];
    const D3& b = mesh.v[3 * t + 1];
    const D3& c = mesh.v[3 * t + 2];

    volume += (a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
  }

  const D3   extent = mesh.hi - mesh.lo;
  const bool sheet  = std::abs(volume) <= 1.0e-6 * extent.x * extent.y * extent.z;

  if (sheet) {
    refereeKind = RefereeKind::None;
  }

  // The points: every query of both sets, and points very near the surface. The referee's signed distance of every
  // point (all threads, untimed). The float libraries are compared with the referee on the mesh and the points rounded
  // to float, which is what they are given, so that a difference is the library's, not the rounding's.
  std::vector<D3> signPoints;

  for (const auto& q : sets) {
    signPoints.insert(signPoints.end(), q.points.begin(), q.points.end());
  }

  const std::vector<D3> nearPoints = nearSurfacePoints(mesh, n);
  signPoints.insert(signPoints.end(), nearPoints.begin(), nearPoints.end());

  auto makeReferee = [&](const bool a_float) {
    auto rounded = [&](const double x) { return a_float ? double(float(x)) : x; };

    SignReferee r;
    r.diagonal = mesh.diagonal();

    if (refereeKind == RefereeKind::None) {
      return r;
    }

    std::vector<double> triangles;
    std::vector<double> flat;
    triangles.reserve(xyz.size());
    flat.reserve(3 * signPoints.size());

    for (const double x : xyz) {
      triangles.push_back(rounded(x));
    }

    for (const auto& p : signPoints) {
      r.points.push_back({rounded(p.x), rounded(p.y), rounded(p.z)});
      flat.insert(flat.end(), {rounded(p.x), rounded(p.y), rounded(p.z)});
    }

#if defined(BENCHMARKS_WITH_CGAL)
    if (refereeKind == RefereeKind::CGAL) {
      r.distance = CGALSide::signedDistances(triangles, flat, opt.threads);
    }
#endif
#if defined(BENCHMARKS_WITH_LIBIGL)
    if (refereeKind == RefereeKind::Libigl) {
      r.distance = LibiglSide::signedDistances(triangles, flat, opt.threads);
    }
#endif

    for (const double d : r.distance) {
      r.onSurface += d == 0.0 ? 1 : 0;
    }

    return r;
  };

  const SignReferee refereeD = makeReferee(false);
  const SignReferee refereeF = makeReferee(true);

  std::vector<SignTally> signs;
  const bool             referee_ok = !refereeD.distance.empty() && !refereeF.distance.empty();

  auto addSigns = [&](const std::string& a_name, const bool a_float, auto&& a_inside) {
    if (referee_ok) {
      signs.push_back((a_float ? refereeF : refereeD).tally(a_name, a_inside, opt.threads));
    }
  };
#endif

  constexpr std::size_t WF = EBGeometry::TriangleSoA::HostWidth<float>();
  constexpr std::size_t WD = EBGeometry::TriangleSoA::HostWidth<double>();

  const Params params4 = {{"K", "4"}, {"W", "4"}, {"construction", "SAH"}, {"max_leaf_groups", "4"}};

  {
    EBGeometryMesh<float, 4> lib{mesh, trisF, {}, {}};
    run<float>(lib, mesh, sets, "EBGeometry", "TriMeshSDF", params4, true, opt, results);
#if defined(MESHSDF_SIGNS)
    addSigns("EBGeometry TriMeshSDF, float", true, [&](const D3& p) {
      return lib.sdf->signedDistance(EBGeometry::Vec3T<float>(float(p.x), float(p.y), float(p.z))) < 0.0f;
    });
#endif
  }

  if constexpr (WF != 4) {
    EBGeometryMesh<float, WF> lib{mesh, trisF, {}, {}};
    run<float>(lib,
               mesh,
               sets,
               "EBGeometry",
               "TriMeshSDF, host SIMD width",
               {{"K", "4"}, {"W", std::to_string(WF)}, {"construction", "SAH"}, {"max_leaf_groups", "4"}},
               false,
               opt,
               results);
  }

  {
    Fcpw lib{mesh, {}};
    run<float>(lib,
               mesh,
               sets,
               "fcpw",
               "BVH, vectorized (Enoki)",
               {{"aggregate", "Bvh_SurfaceArea"}, {"simd_width", std::to_string(FCPW_SIMD_WIDTH)}},
               false,
               opt,
               results);
#if defined(MESHSDF_SIGNS)
    // fcpw's inside test, contains(): the parity of two axis-aligned rays' crossings.
    addSigns("fcpw contains(), float", true, [&](const D3& p) {
      return lib.scene->contains(fcpw::Vector<3>(float(p.x), float(p.y), float(p.z)));
    });
#endif
  }

  {
    EBGeometryMesh<double, 4> lib{mesh, trisD, {}, {}};
    run<double>(lib, mesh, sets, "EBGeometry", "TriMeshSDF", params4, true, opt, results);
#if defined(MESHSDF_SIGNS)
    addSigns("EBGeometry TriMeshSDF, double", false, [&](const D3& p) {
      return lib.sdf->signedDistance(EBGeometry::Vec3T<double>(p.x, p.y, p.z)) < 0.0;
    });
#endif
  }

  if constexpr (WD != 4) {
    EBGeometryMesh<double, WD> lib{mesh, trisD, {}, {}};
    run<double>(lib,
                mesh,
                sets,
                "EBGeometry",
                "TriMeshSDF, host SIMD width",
                {{"K", "4"}, {"W", std::to_string(WD)}, {"construction", "SAH"}, {"max_leaf_groups", "4"}},
                false,
                opt,
                results);
  }

  {
    Tmd lib{mesh, {}};
    run<double>(lib, mesh, sets, "TriangleMeshDistance", "BVH", {}, false, opt, results);
#if defined(MESHSDF_SIGNS)
    // TriangleMeshDistance's sign: the angle-weighted pseudonormal of the closest feature, which needs the vertices
    // shared between triangles (the timed structure above is built from the unwelded list, which its unsigned
    // distance does not mind): a structure of its own, from the welded mesh (untimed).
    if (referee_ok) {
      const tmd::TriangleMeshDistance welded = weldedTmd(mesh);
      addSigns("TriangleMeshDistance signed_distance(), double", false, [&](const D3& p) {
        return welded.signed_distance(std::array<double, 3>{p.x, p.y, p.z}).distance < 0.0;
      });
    }
#endif
  }

#if defined(BENCHMARKS_WITH_CGAL)
  {
    const Params epick = {{"kernel", "Epick"},
                          {"primitive", "AABB_triangle_primitive_3"},
                          {"distance_hints", "accelerate_distance_queries"}};
    const Params sc    = {{"kernel", "Simple_cartesian<double>"},
                          {"primitive", "AABB_triangle_primitive_3"},
                          {"distance_hints", "accelerate_distance_queries"}};
    const Params side  = {{"kernel", "Epick"},
                          {"primitive", "AABB_face_graph_triangle_primitive (Surface_mesh)"},
                          {"distance_hints", "accelerate_distance_queries"},
                          {"sign", "Side_of_triangle_mesh"}};

    Opaque<CGALSide::Mesh> a{CGALSide::makeDistance(xyz, CGALSide::Kernel::Epick)};
    run<double>(a, mesh, sets, "CGAL", "AABB_tree", epick, false, opt, results);

    Opaque<CGALSide::Mesh> b{CGALSide::makeDistance(xyz, CGALSide::Kernel::SimpleCartesian)};
    run<double>(b, mesh, sets, "CGAL", "AABB_tree, Simple_cartesian", sc, false, opt, results);

    Opaque<CGALSide::Mesh> c{CGALSide::makeSignedDistance(xyz)};
    run<double>(c, mesh, sets, "CGAL", "AABB_tree + Side_of_triangle_mesh", side, false, opt, results);

    // Where CGAL is not the referee, its sign is compared like the others', on a closed mesh only, which
    // Side_of_triangle_mesh requires.
    if (refereeKind != RefereeKind::CGAL && cert.closed) {
      addSigns("CGAL Side_of_triangle_mesh, double", false, [&](const D3& p) {
        return c.mesh->distance(p.x, p.y, p.z) < 0.0;
      });
    }

    if (a.mesh->degenerate() > 0) {
      std::printf("\nCGAL: %zu exactly degenerate triangles left out (no area: the distance does not change)\n",
                  a.mesh->degenerate());
    }
  }
#endif

#if defined(BENCHMARKS_WITH_LIBIGL)
  // libigl's signed values (s times the distance), against the distance, for the report below: how often their
  // magnitude differs from the distance by more than the distance check's tolerance.
  struct Magnitude
  {
    std::string name;
    std::size_t checked = 0;
    std::size_t differ  = 0;
    double      largest = 0.0; // the largest difference, of the distance
  };

  std::vector<Magnitude> magnitudes;

  {
    const Params common = {
      {"tree", "igl::AABB<MatrixXd, 3>"}, {"build", "init (median split, longest axis)"}, {"parallel_for", "serial"}};

    Params unsignedParams = common;
    unsignedParams.push_back({"input", "triangle soup"});
    unsignedParams.push_back({"sign", "none (SIGNED_DISTANCE_TYPE_UNSIGNED)"});

    Opaque<LibiglSide::Mesh> a{LibiglSide::makeDistance(xyz)};
    run<double>(a, mesh, sets, "libigl", "AABB", unsignedParams, false, opt, results);

    struct Method
    {
      LibiglSide::Sign sign;
      const char*      configuration;
      Params           params;
    };

    const std::vector<Method> methods = {
      {LibiglSide::Sign::Pseudonormal,
       "AABB + pseudonormal",
       {{"sign", "SIGNED_DISTANCE_TYPE_PSEUDONORMAL"},
        {"vertex_normals", "PER_VERTEX_NORMALS_WEIGHTING_TYPE_ANGLE"},
        {"edge_normals", "PER_EDGE_NORMALS_WEIGHTING_TYPE_UNIFORM"}}},
      {LibiglSide::Sign::WindingNumber,
       "AABB + winding number",
       {{"sign", "SIGNED_DISTANCE_TYPE_WINDING_NUMBER (the default)"},
        {"winding_number", "WindingNumberAABB, EXACT_WINDING_NUMBER_METHOD"}}},
      {LibiglSide::Sign::FastWindingNumber,
       "AABB + fast winding number",
       {{"sign", "SIGNED_DISTANCE_TYPE_FAST_WINDING_NUMBER"}, {"expansion_order", "2"}, {"accuracy_scale", "2"}}},
    };

    for (const auto& m : methods) {
      Params params = common;
      params.push_back({"input", "welded mesh"});
      params.insert(params.end(), m.params.begin(), m.params.end());

      Opaque<LibiglSide::Mesh> lib{LibiglSide::makeSignedDistance(xyz, m.sign)};
      run<double>(lib, mesh, sets, "libigl", m.configuration, params, false, opt, results);

      const std::string name = std::string("libigl ") + m.configuration + ", double";

      // The winding number refereeing the signs is not compared with itself.
      if (!(refereeKind == RefereeKind::Libigl && m.sign == LibiglSide::Sign::WindingNumber)) {
        addSigns(name, false, [&](const D3& p) { return lib.mesh->distance(p.x, p.y, p.z) < 0.0; });
      }

      Magnitude g;
      g.name                = name;
      g.checked             = signPoints.size();
      std::vector<double> e = std::vector<double>(signPoints.size(), 0.0);
      Bench::parallelChunks(signPoints.size(), opt.threads, Chunk, [&](std::size_t b, std::size_t k) {
        for (std::size_t i = b; i < b + k; i++) {
          const D3&    p = signPoints[i];
          const double d = std::abs(lib.mesh->distance(p.x, p.y, p.z));
          const double v = std::abs(lib.mesh->value(p.x, p.y, p.z));
          e[i]           = agrees<double>(v, d, mesh.diagonal()) ? 0.0 : std::abs(v - d) / d;
        }
      });

      for (const double x : e) {
        g.differ += x > 0.0 ? 1 : 0;
        g.largest = std::max(g.largest, x);
      }

      magnitudes.push_back(g);
    }
  }
#endif

  Bench::report(results, opt.threads);

#if defined(MESHSDF_SIGNS)
  std::string refereeName = "none";
#if defined(BENCHMARKS_WITH_CGAL)
  if (refereeKind == RefereeKind::CGAL) {
    refereeName = "CGAL " + CGALSide::version() + "'s Side_of_triangle_mesh (exact predicates)";
  }
#endif
#if defined(BENCHMARKS_WITH_LIBIGL)
  if (refereeKind == RefereeKind::Libigl) {
    refereeName = "libigl " + LibiglSide::version() + "'s generalized winding number (WindingNumberAABB, exact), " +
                  "inside above 1/2";
  }
#endif

  std::printf("\nSigns against %s, on %zu points: every query of both sets, and %zu within 1e-10 to 1e-3 of the box's "
              "diagonal from a triangle's interior, edge or vertex. The mesh: %s.\n",
              refereeName.c_str(),
              signPoints.size(),
              nearPoints.size(),
              certificate.c_str());

  if (sheet) {
    std::printf("  not compared: the mesh encloses no volume (a sheet), so its inside and outside mean nothing\n");
  }
  else if (!referee_ok) {
    std::printf("  not compared: the mesh is not certified closed and free of self-intersections, which "
                "Side_of_triangle_mesh needs, and libigl, the other referee, is not built\n");
  }
  else {
    std::printf("  %zu on the surface by the referee (%zu with the mesh and the points rounded to float, the float "
                "libraries' referee), not compared.\n  Differences by distance from the surface (of the box's "
                "diagonal):\n",
                refereeD.onSurface,
                refereeF.onSurface);
    std::printf("  %-48s %9s %7s %7s %7s %7s %7s %7s %7s %9s\n",
                "",
                "compared",
                "differ",
                "<1e-9",
                "<1e-8",
                "<1e-7",
                "<1e-6",
                "<1e-3",
                ">=1e-3",
                "farthest");

    for (const auto& t : signs) {
      std::printf("  %-48s %9zu %7zu %7zu %7zu %7zu %7zu %7zu %7zu %9.2g\n",
                  t.name.c_str(),
                  t.compared,
                  t.differ,
                  t.band[0],
                  t.band[1],
                  t.band[2],
                  t.band[3],
                  t.band[4],
                  t.band[5],
                  t.farthest);

      for (const auto& e : t.examples) {
        std::printf("      e.g. %s\n", e.c_str());
      }
    }
  }

#if defined(BENCHMARKS_WITH_LIBIGL)
  std::printf("\nlibigl's own signed values (igl::signed_distance's S = s times the distance; with a winding number, "
              "s = 1 - 2w), on the same points:\n  their magnitude against the distance, beyond the distance check's "
              "tolerance:\n");

  for (const auto& g : magnitudes) {
    std::printf("  %-48s %9zu checked %7zu differ   largest difference %.2g of the distance\n",
                g.name.c_str(),
                g.checked,
                g.differ,
                g.largest);
  }
#endif
#endif

  if (!opt.json.empty() && !Bench::write(opt.json, Benchmark, results)) {
    std::fprintf(stderr, "could not write %s\n", opt.json.c_str());
    return 1;
  }

  for (const auto& r : results) {
    if (r.status() == "fail") {
      std::printf("\nFAILED: answers that disagree with the brute force (see the table)\n");
      return 2;
    }
  }

  return 0;
}
