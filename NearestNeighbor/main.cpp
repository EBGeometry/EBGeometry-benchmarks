// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Benchmark: nearest neighbors in a point cloud. For every point of the cloud, its k nearest *other*
// points (k = 1 and k = 8): EBGeometry's PointCloudBVH and PointCloudHashGrid against nanoflann,
// picoflann and kd3, in float and in double.
//
// The same work for every library:
//   - The same points, drawn from a fixed random sequence (Bench::Rng), on two inputs: uniform in the
//     unit cube (points fill a volume) and on the unit sphere (points on a surface: locally dense,
//     globally hollow, the harder case for a uniform grid).
//   - One query per point, in the same order for every library: along a Hilbert curve, so that
//     consecutive queries are near each other (the order EBGeometry's own batch query uses). Computing
//     that order is not timed.
//   - Each query asks for the k nearest other points; the libraries that cannot exclude the query point
//     ask for k + 1 and drop it.
//   - Queries run on one thread, then on every thread (static chunks; the structures are read-only).
//   - Builds run on one thread (kd3 is compiled without OpenMP).
// EBGeometry's batch query (allNearestNeighbors(), one thread) is reported as a configuration of its own.
// With -DBENCHMARKS_CGAL=ON, CGAL's Spatial_searching k-d tree (https://www.cgal.org) joins, in CGALSide.cpp.
// Every library's squared distances are checked against a double-precision brute force on a sample.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

#include <EBGeometry.hpp>

#include <kd3/kd3.hpp>

#include "nanoflann.hpp"
#include "picoflann.h"

#include "../Common/Bench.hpp"

#if defined(BENCHMARKS_WITH_CGAL)
#include "CGALSide.hpp"
#endif

namespace {

constexpr uint64_t    PointSeed  = 123456789ull;
constexpr std::size_t SampleSize = 500; // points checked against the brute force, per input
constexpr std::size_t MaxK       = 8;
constexpr std::size_t Chunk      = 256; // queries per chunk of the multi-threaded runs
constexpr std::size_t NanoLeaf   = 10;  // nanoflann's leaf_max_size (its default)

const char* const Benchmark = "nearest-neighbor";

template <class T>
using Vec3 = EBGeometry::Vec3T<T>;

using Params = std::vector<std::pair<std::string, std::string>>;

// The inputs, in double; each precision converts them.
std::vector<Vec3<double>>
uniformCube(const std::size_t a_n)
{
  Bench::Rng                rng{PointSeed};
  std::vector<Vec3<double>> p(a_n);

  for (auto& x : p) {
    const double u = rng.uniform();
    const double v = rng.uniform();
    const double w = rng.uniform();
    x              = Vec3<double>(u, v, w);
  }

  return p;
}

std::vector<Vec3<double>>
sphereSurface(const std::size_t a_n)
{
  Bench::Rng                rng{PointSeed};
  std::vector<Vec3<double>> p(a_n);

  for (auto& x : p) {
    const double u   = rng.normal();
    const double v   = rng.normal();
    const double w   = rng.normal();
    const double len = std::sqrt(u * u + v * v + w * w);
    x                = (len > 0.0) ? Vec3<double>(u / len, v / len, w / len) : Vec3<double>(1.0, 0.0, 0.0);
  }

  return p;
}

// One input in one precision: the points, the query order, and the brute-force answers of a sample.
template <class T>
struct Workload
{
  std::string                 name;
  const std::vector<Vec3<T>>* points = nullptr;
  std::vector<uint32_t>       order;  // the query order (Hilbert)
  std::vector<std::size_t>    sample; // the checked points
  std::vector<double>         truth;  // their k nearest squared distances, SampleSize x MaxK
};

// The MaxK nearest other squared distances of point a_i, by brute force in double.
template <class T>
void
bruteForce(const std::vector<Vec3<T>>& a_p, const std::size_t a_i, double* a_out)
{
  for (std::size_t j = 0; j < MaxK; j++) {
    a_out[j] = std::numeric_limits<double>::infinity();
  }

  const double qx = double(a_p[a_i][0]);
  const double qy = double(a_p[a_i][1]);
  const double qz = double(a_p[a_i][2]);

  for (std::size_t i = 0; i < a_p.size(); i++) {
    if (i == a_i) {
      continue;
    }

    const double dx = double(a_p[i][0]) - qx;
    const double dy = double(a_p[i][1]) - qy;
    const double dz = double(a_p[i][2]) - qz;
    const double d2 = dx * dx + dy * dy + dz * dz;

    if (d2 < a_out[MaxK - 1]) {
      std::size_t j = MaxK - 1;

      while (j > 0 && a_out[j - 1] > d2) {
        a_out[j] = a_out[j - 1];
        j--;
      }

      a_out[j] = d2;
    }
  }
}

// A squared distance computed in T agrees with the double truth within T's rounding.
template <class T>
bool
agrees(const double a_got, const double a_truth)
{
  const double tol = std::is_same_v<T, float> ? 1.0e-4 : 1.0e-9;
  return std::abs(a_got - a_truth) <= tol * a_truth + 1.0e-12;
}

template <class T>
Bench::Result
resultFor(const Workload<T>& a_w, const std::size_t a_k)
{
  Bench::Result r;
  r.benchmark = Benchmark;
  r.input     = a_w.name;
  r.inputSize = a_w.points->size();
  r.seed      = PointSeed;
  r.query     = "nearest-k" + std::to_string(a_k);
  r.precision = std::is_same_v<T, float> ? "float" : "double";
  r.unit      = "queries";
  r.queries   = a_w.points->size();
  return r;
}

// Checks the k nearest squared distances that a_get(point, d2) gives for the sampled points.
template <class T, class Get>
Bench::Check
check(const Workload<T>& a_w, const std::size_t a_k, Get&& a_get)
{
  Bench::Check c;
  c.reference = "brute-force";

  for (std::size_t s = 0; s < a_w.sample.size(); s++) {
    double d2[MaxK];
    a_get(a_w.sample[s], d2);
    bool ok = true;

    for (std::size_t j = 0; j < a_k; j++) {
      ok = ok && agrees<T>(d2[j], a_w.truth[s * MaxK + j]);
    }

    c.checked++;

    if (!ok) {
      c.mismatches++;
      c.unexplained++;
    }
  }

  return c;
}

// Runs one library over a workload, for k = 1 and k = MaxK. Lib provides:
//   void build();                                               -- (re)builds the structure
//   void knn(uint32_t point, std::size_t k, double* d2) const;  -- k nearest other squared distances
//   std::optional<std::size_t> memoryBytes() const;
template <class T, class Lib>
void
run(Lib&                        a_lib,
    const Workload<T>&          a_w,
    const std::string&          a_contender,
    const std::string&          a_configuration,
    const Params&               a_params,
    const bool                  a_baseline,
    const Bench::Options&       a_opt,
    std::vector<Bench::Result>& a_out)
{
  const std::size_t n = a_w.points->size();

  Bench::pin(a_opt.pinCpu);
  const Bench::Stats build = Bench::timeMs(a_opt.reps, [&]() { a_lib.build(); });
  Bench::pin(-1);

  for (const std::size_t k : {std::size_t(1), MaxK}) {
    Bench::Result r = resultFor(a_w, k);
    r.contender     = a_contender;
    r.configuration = a_configuration;
    r.params        = a_params;
    r.baseline      = a_baseline;
    r.memoryBytes   = a_lib.memoryBytes();
    r.builds.push_back({1, build});

    // A sink the compiler cannot drop: the sum of every answer's last distance, per chunk owner.
    std::vector<double> sinks(std::size_t(a_opt.threads), 0.0);

    auto queries = [&](const int a_threads) {
      Bench::parallelChunks(n, a_threads, Chunk, [&](std::size_t b, std::size_t m) {
        double d2[MaxK];
        double s = 0.0;

        for (std::size_t i = b; i < b + m; i++) {
          a_lib.knn(a_w.order[i], k, d2);
          s += d2[k - 1];
        }

        sinks[(b / Chunk) % std::size_t(a_threads)] += s;
      });
    };

    Bench::pin(a_opt.pinCpu);
    r.rates.push_back({1, Bench::timeRate(a_opt.reps, n, [&]() { queries(1); })});
    Bench::pin(-1);
    r.rates.push_back({a_opt.threads, Bench::timeRate(a_opt.reps, n, [&]() { queries(a_opt.threads); })});

    r.checks.push_back(check(a_w, k, [&](std::size_t i, double* d2) { a_lib.knn(uint32_t(i), k, d2); }));
    a_out.push_back(r);
  }
}

// ---------------------------------------------------------------------------------------------
// The libraries
// ---------------------------------------------------------------------------------------------

template <class T>
struct EBGeometryBVH
{
  const std::vector<Vec3<T>>&                 points;
  std::optional<EBGeometry::Pool>             pool;
  std::optional<EBGeometry::PointCloudBVH<T>> bvh;

  void
  build()
  {
    bvh.reset();
    pool.emplace(EBGeometry::hostMemoryResource());
    bvh.emplace(*pool, points);
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const
  {
    EBGeometry::PointCloud::Hit<T> hits[MaxK];
    bvh->nearestNeighbors(a_i, a_k, hits);

    for (std::size_t j = 0; j < a_k; j++) {
      a_d2[j] = double(hits[j].distanceSquared);
    }
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return pool->usedBytes();
  }
};

template <class T>
struct EBGeometryGrid
{
  const std::vector<Vec3<T>>&                      points;
  std::optional<EBGeometry::Pool>                  pool;
  std::optional<EBGeometry::PointCloudHashGrid<T>> grid;

  void
  build()
  {
    grid.reset();
    pool.emplace(EBGeometry::hostMemoryResource());
    grid.emplace(EBGeometry::PointCloudHashGrid<T>::build(*pool, points));
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const
  {
    EBGeometry::PointCloud::Hit<T> hits[MaxK];
    grid->nearestNeighbors(a_i, a_k, hits);

    for (std::size_t j = 0; j < a_k; j++) {
      a_d2[j] = double(hits[j].distanceSquared);
    }
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return pool->usedBytes();
  }
};

template <class T>
struct NanoCloud
{
  const std::vector<Vec3<T>>& pts;

  std::size_t
  kdtree_get_point_count() const
  {
    return pts.size();
  }

  T
  kdtree_get_pt(const std::size_t a_idx, const std::size_t a_dim) const
  {
    return pts[a_idx][a_dim];
  }

  template <class BBOX>
  bool
  kdtree_get_bbox(BBOX&) const
  {
    return false;
  }
};

template <class T>
struct Nanoflann
{
  using Tree = nanoflann::KDTreeSingleIndexAdaptor<nanoflann::L2_Simple_Adaptor<T, NanoCloud<T>>, NanoCloud<T>, 3>;

  NanoCloud<T>        cloud;
  std::optional<Tree> tree;

  void
  build()
  {
    tree.reset();
    tree.emplace(3, cloud, nanoflann::KDTreeSingleIndexAdaptorParams(NanoLeaf));
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const
  {
    std::size_t                idx[MaxK + 1];
    T                          d2[MaxK + 1];
    nanoflann::KNNResultSet<T> rs(a_k + 1);
    rs.init(idx, d2);
    const T q[3] = {cloud.pts[a_i][0], cloud.pts[a_i][1], cloud.pts[a_i][2]};
    tree->findNeighbors(rs, q);

    std::size_t j = 0;

    for (std::size_t m = 0; m <= a_k && j < a_k; m++) {
      if (idx[m] != a_i) {
        a_d2[j++] = double(d2[m]);
      }
    }
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};

template <class T>
struct PicoAdapter
{
  T
  operator()(const Vec3<T>& a_p, int a_dim) const
  {
    return a_p[a_dim];
  }
};

template <class T>
struct Picoflann
{
  const std::vector<Vec3<T>>&               points;
  picoflann::KdTreeIndex<3, PicoAdapter<T>> tree;

  void
  build()
  {
    tree.build(points);
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const
  {
    // picoflann's search is const, but its searchKnn() wrapper is not: the const radiusSearch() with no
    // radius (a negative one) and at most k + 1 results runs the same search.
    const auto  res = tree.radiusSearch(points, points[a_i], -1.0, true, int(a_k + 1));
    std::size_t j   = 0;

    for (const auto& pr : res) {
      if (pr.first != a_i && j < a_k) {
        a_d2[j++] = pr.second;
      }
    }
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};

template <class T>
struct Kd3
{
  using Tree = kd3::KdTree<kd3::limits<T, 3, T, std::uint32_t>>;

  const std::vector<Vec3<T>>& points;
  std::optional<Tree>         tree;

  void
  build()
  {
    // kd3 builds from its own array of {coordinates, payload}, which it sorts in place: building that
    // array is part of its build.
    tree.reset();
    std::vector<typename Tree::FatPoint> fat(points.size());

    for (std::size_t i = 0; i < points.size(); i++) {
      fat[i] = typename Tree::FatPoint{{points[i][0], points[i][1], points[i][2]}, uint32_t(i)};
    }

    auto t = Tree::build(fat);

    if (!t) {
      std::fprintf(stderr, "kd3: the build failed\n");
      std::exit(1);
    }

    tree.emplace(std::move(*t));
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const
  {
    typename Tree::KnnResult     buf[MaxK + 1];
    const typename Tree::point_t q   = {points[a_i][0], points[a_i][1], points[a_i][2]};
    const auto                   res = tree->query_knn(q, std::span<typename Tree::KnnResult>(buf, a_k + 1));
    std::size_t                  j   = 0;

    if (res) {
      for (const auto& kr : *res) {
        if (kr.payload_id != a_i && j < a_k) {
          a_d2[j++] = double(kr.dist_sq);
        }
      }
    }

    while (j < a_k) {
      a_d2[j++] = std::numeric_limits<double>::infinity();
    }
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};

#if defined(BENCHMARKS_WITH_CGAL)
// CGAL's k-d tree (CGALSide.cpp), from the same points as three coordinates each (untimed, like the others' input).
template <class T>
struct Cgal
{
  std::vector<T>                      xyz;
  std::unique_ptr<CGALSide::Cloud<T>> cloud;

  void
  build()
  {
    cloud->build();
  }

  void
  knn(const uint32_t a_i, const std::size_t a_k, double* a_d2) const
  {
    cloud->knn(a_i, a_k, a_d2);
  }

  std::optional<std::size_t>
  memoryBytes() const
  {
    return std::nullopt;
  }
};
#endif

// EBGeometry's batch query of every point's neighbors, on one thread: a configuration of its own.
template <class T>
void
runBatch(const Workload<T>& a_w, const Bench::Options& a_opt, std::vector<Bench::Result>& a_out)
{
  EBGeometry::Pool                   pool(EBGeometry::hostMemoryResource());
  const EBGeometry::PointCloudBVH<T> bvh(pool, *a_w.points);
  const std::size_t                  n = a_w.points->size();

  for (const std::size_t k : {std::size_t(1), MaxK}) {
    std::vector<EBGeometry::PointCloud::Hit<T>> graph;

    Bench::Result r = resultFor(a_w, k);
    r.contender     = "EBGeometry";
    r.configuration = "PointCloudBVH, batch";
    r.params        = {{"K", "4"}, {"W", "4"}, {"query", "allNearestNeighbors"}};
    r.memoryBytes   = pool.usedBytes();

    Bench::pin(a_opt.pinCpu);
    r.rates.push_back({1, Bench::timeRate(a_opt.reps, n, [&]() { graph = bvh.allNearestNeighbors(k); })});
    Bench::pin(-1);

    r.checks.push_back(check(a_w, k, [&](std::size_t i, double* d2) {
      for (std::size_t j = 0; j < k; j++) {
        d2[j] = double(graph[i * k + j].distanceSquared);
      }
    }));
    a_out.push_back(r);
  }
}

template <class T>
void
runInput(const std::string&               a_name,
         const std::vector<Vec3<double>>& a_points,
         const Bench::Options&            a_opt,
         std::vector<Bench::Result>&      a_out)
{
  std::vector<Vec3<T>> points(a_points.size());

  for (std::size_t i = 0; i < points.size(); i++) {
    points[i] = Vec3<T>(T(a_points[i][0]), T(a_points[i][1]), T(a_points[i][2]));
  }

  Workload<T> w;
  w.name   = a_name;
  w.points = &points;
  w.order  = EBGeometry::SFC::order<EBGeometry::SFC::Hilbert>(points);

  const std::size_t stride = points.size() / SampleSize;

  for (std::size_t s = 0; s < SampleSize; s++) {
    w.sample.push_back(s * stride);
  }

  w.truth.resize(SampleSize * MaxK);
  Bench::parallelChunks(SampleSize, a_opt.threads, 1, [&](std::size_t b, std::size_t m) {
    for (std::size_t s = b; s < b + m; s++) {
      bruteForce(points, w.sample[s], &w.truth[s * MaxK]);
    }
  });

  std::printf("  %s, %s: running", a_name.c_str(), std::is_same_v<T, float> ? "float" : "double");
  std::fflush(stdout);

  {
    EBGeometryBVH<T> lib{points, {}, {}};
    run(lib, w, "EBGeometry", "PointCloudBVH", {{"K", "4"}, {"W", "4"}}, true, a_opt, a_out);
  }
  {
    EBGeometryGrid<T> lib{points, {}, {}};
    run(lib, w, "EBGeometry", "PointCloudHashGrid", {{"target_per_cell", "1"}}, false, a_opt, a_out);
  }

  runBatch(w, a_opt, a_out);

  {
    Nanoflann<T> lib{NanoCloud<T>{points}, {}};
    run(lib, w, "nanoflann", "KD-tree", {{"leaf_max_size", std::to_string(NanoLeaf)}}, false, a_opt, a_out);
  }
  {
    Picoflann<T> lib{points, {}};
    run(lib, w, "picoflann", "KD-tree", {}, false, a_opt, a_out);
  }
  {
    Kd3<T> lib{points, {}};
    run(lib, w, "kd3", "KD-tree", {}, false, a_opt, a_out);
  }

#if defined(BENCHMARKS_WITH_CGAL)
  {
    Cgal<T> lib;
    lib.xyz.reserve(3 * points.size());

    for (const auto& p : points) {
      lib.xyz.insert(lib.xyz.end(), {p[0], p[1], p[2]});
    }

    lib.cloud = CGALSide::makeCloud(lib.xyz);
    run(lib,
        w,
        "CGAL",
        "KD-tree",
        {{"kernel", std::string("Simple_cartesian<") + (std::is_same_v<T, float> ? "float" : "double") + ">"},
         {"splitter", "Sliding_midpoint"},
         {"bucket_size", std::to_string(CGALSide::bucketSize())},
         {"query", "Orthogonal_k_neighbor_search"}},
        false,
        a_opt,
        a_out);
  }
#endif

  std::printf(", done\n");
}

} // namespace

int
main(int argc, char** argv)
{
  const Bench::Options opt = Bench::parse(argc, argv);

  if (!opt.rest.empty()) {
    std::printf("usage: NearestNeighbor [options]\n%s", Bench::commonUsage());
    return opt.rest.front() == "--help" ? 0 : 1;
  }

  const std::size_t n = opt.quick ? 50000 : 500000;

  std::printf("Nearest neighbors: EBGeometry PointCloudBVH and PointCloudHashGrid vs nanoflann, picoflann, kd3\n");
  std::printf(
    "  %zu points per input; every point's k nearest other points, k = 1 and %zu, in Hilbert order\n", n, MaxK);
  std::printf("  timing: one warm-up, then %d repetitions (median); 1 thread%s and %d threads\n",
              opt.reps,
              opt.pinCpu >= 0 ? (", pinned to CPU " + std::to_string(opt.pinCpu)).c_str() : "",
              opt.threads);

  std::vector<Bench::Result> results;

  const std::vector<Vec3<double>> cube   = uniformCube(n);
  const std::vector<Vec3<double>> sphere = sphereSurface(n);

  runInput<float>("uniform-cube", cube, opt, results);
  runInput<double>("uniform-cube", cube, opt, results);
  runInput<float>("sphere-surface", sphere, opt, results);
  runInput<double>("sphere-surface", sphere, opt, results);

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
