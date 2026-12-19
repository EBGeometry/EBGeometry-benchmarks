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

#ifndef BENCHMARK_MODELS_DIR
#define BENCHMARK_MODELS_DIR "../Submodules/common-3d-test-models/data"
#endif

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include <EBGeometry.hpp>

#include <fcpw/fcpw.h>
#include <tmd/TriangleMeshDistance.h>

#include "../Common/Bench.hpp"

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

  std::printf("Closest point on a mesh: EBGeometry TriMeshSDF vs fcpw (float) and TriangleMeshDistance (double)\n");
  std::printf("  %s, %zu triangles; %zu queries per set (box, shell)\n", file.c_str(), mesh.size(), n);
  std::printf("  timing: one warm-up, then %d repetitions (median); 1 thread%s and %d threads\n",
              opt.reps,
              opt.pinCpu >= 0 ? (", pinned to CPU " + std::to_string(opt.pinCpu)).c_str() : "",
              opt.threads);

  std::vector<Bench::Result> results;

  constexpr std::size_t WF = EBGeometry::TriangleSoA::HostWidth<float>();
  constexpr std::size_t WD = EBGeometry::TriangleSoA::HostWidth<double>();

  const Params params4 = {{"K", "4"}, {"W", "4"}, {"construction", "SAH"}, {"max_leaf_groups", "4"}};

  {
    EBGeometryMesh<float, 4> lib{mesh, trisF, {}, {}};
    run<float>(lib, mesh, sets, "EBGeometry", "TriMeshSDF", params4, true, opt, results);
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
  }

  {
    EBGeometryMesh<double, 4> lib{mesh, trisD, {}, {}};
    run<double>(lib, mesh, sets, "EBGeometry", "TriMeshSDF", params4, true, opt, results);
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
  }

  Bench::report(results, opt.threads);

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
