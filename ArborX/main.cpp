// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// ArborX (on Kokkos) and EBGeometry on the same queries, in float and in double:
//
//   - every point's 1 and 8 nearest other points, queries in Hilbert order (NearestNeighbor's inputs and queries);
//   - every point's other points within a radius, counted and their indices summed (the same clouds; the radius is
//     the one at which a point has 32 neighbors on average at the cloud's density);
//   - closest-hit rays on a triangle mesh, a camera frame and as many random rays (RayTracing's scene and rays).
//
// Built twice (ArborX/CMakeLists.txt): ArborX, on the CPU, at 1 thread (EBGeometry on the calling thread, ArborX on
// Kokkos::Serial) and at every thread (EBGeometry through the suite's thread harness, ArborX on Kokkos::OpenMP); and
// ArborXGPU, on an NVIDIA GPU (both through the same nvcc, ArborX on Kokkos::Cuda). The libraries take turns: every
// timed repetition runs each configuration once, from a rotating start. Every configuration's answers are checked
// against EBGeometry's default configuration's on every query, and against a double-precision brute force on a
// sample, before its time is shown.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../Common/Bench.hpp"
#include "Sides.hpp"

namespace {

using namespace Kx;

#ifdef BENCHMARKS_ARBORX_GPU
constexpr bool OnGpu   = true;
const char*    Program = "ArborXGPU";
#else
constexpr bool OnGpu   = false;
const char*    Program = "ArborX";
#endif

constexpr uint64_t PointSeed = 123456789ull; // NearestNeighbor
constexpr uint64_t RaySeed   = 20261120ull;  // RayTracing
constexpr double   Neighbors = 32.0;         // the radius query's expected neighbors at the cloud's density

struct Options
{
  Bench::Options common;
  std::string    scene  = BENCHMARK_MODELS_DIR "/armadillo.obj";
  bool           warn   = false;
  std::string    camera = "outside";
  int            width  = 0;
  int            height = 0;
  std::string    only; // points, rays, or empty for both
};

Options g_opt;

std::string
task(const std::string& a_name)
{
  return (OnGpu ? "gpu-kokkos-" : "kokkos-") + a_name;
}

// The thread counts every query runs at: 1 and the run's on the CPU, the device (0) on the GPU.
std::vector<int>
threadCounts()
{
  if (OnGpu) {
    return {0};
  }

  return g_opt.common.threads > 1 ? std::vector<int>{1, g_opt.common.threads} : std::vector<int>{1};
}

// ---------------------------------------------------------------------------------------------
// Taking turns
// ---------------------------------------------------------------------------------------------

struct Turn
{
  std::function<double()> run; // milliseconds
  std::vector<double>     ms;
};

// A warm-up of each, then a_reps rounds, each running every one once from a rotating start. At 1 thread on the CPU
// the calling thread is pinned if --pin-cpu asks; otherwise its affinity is left alone (resetting it to every CPU
// would override the OpenMP runtime's binding of the thread that also runs Kokkos::OpenMP's work).
void
alternate(std::vector<Turn>& a_turns, const int a_reps, const int a_threads)
{
  const bool pinned = a_threads == 1 && g_opt.common.pinCpu >= 0;

  if (pinned) {
    Bench::pin(g_opt.common.pinCpu);
  }

  for (auto& t : a_turns) {
    t.run();
  }

  for (int r = 0; r < a_reps; r++) {
    for (std::size_t j = 0; j < a_turns.size(); j++) {
      Turn& t = a_turns[(j + std::size_t(r)) % a_turns.size()];
      t.ms.push_back(t.run());
    }
  }

  if (pinned) {
    Bench::pin(-1);
  }
}

Bench::Stats
rates(const std::vector<double>& a_ms, const std::size_t a_items)
{
  std::vector<double> r;

  for (const double ms : a_ms) {
    r.push_back(double(a_items) / (ms * 1.0e-3));
  }

  return Bench::stats(r);
}

// One configuration of one library.
template <class Solver>
struct Contender
{
  std::string                                      library;
  std::string                                      configuration;
  std::vector<std::pair<std::string, std::string>> params;
  bool                                             baseline = false;
  std::unique_ptr<Solver>                          solver;
  std::vector<int>                                 buildThreads; // the thread counts its build is timed at
  std::vector<Bench::Build>                        builds;
};

// Every contender's builds, taking turns per thread count; the structure each keeps is its last build.
template <class Solver>
void
timeBuilds(std::vector<Contender<Solver>>& a_cs)
{
  std::set<int> counts;

  for (auto& c : a_cs) {
    counts.insert(c.buildThreads.begin(), c.buildThreads.end());
  }

  // Descending: the last build, the one queried, is a library's single-threaded (or device) one where it has one.
  for (auto it = counts.rbegin(); it != counts.rend(); ++it) {
    const int         threads = *it;
    std::vector<Turn> turns;
    std::vector<int>  who;

    for (std::size_t i = 0; i < a_cs.size(); i++) {
      const auto& b = a_cs[i].buildThreads;

      if (std::find(b.begin(), b.end(), threads) != b.end()) {
        Solver* s = a_cs[i].solver.get();
        turns.push_back(Turn{[s, threads]() { return s->build(threads); }, {}});
        who.push_back(int(i));
      }
    }

    alternate(turns, g_opt.common.reps, threads);

    for (std::size_t j = 0; j < turns.size(); j++) {
      a_cs[who[j]].builds.push_back({threads, Bench::stats(turns[j].ms)});
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Inputs
// ---------------------------------------------------------------------------------------------

// NearestNeighbor's clouds, in double.
std::vector<double>
cloud(const std::string& a_name, const std::size_t a_n)
{
  Bench::Rng          rng{PointSeed};
  std::vector<double> x(3 * a_n);

  for (std::size_t i = 0; i < a_n; i++) {
    double u, v, w;

    if (a_name == "uniform-cube") {
      u = rng.uniform();
      v = rng.uniform();
      w = rng.uniform();
    }
    else {
      const double a   = rng.normal();
      const double b   = rng.normal();
      const double c   = rng.normal();
      const double len = std::sqrt(a * a + b * b + c * c);
      u                = len > 0.0 ? a / len : 1.0;
      v                = len > 0.0 ? b / len : 0.0;
      w                = len > 0.0 ? c / len : 0.0;
    }

    x[3 * i]     = u;
    x[3 * i + 1] = v;
    x[3 * i + 2] = w;
  }

  return x;
}

// The radius at which a point has Neighbors others on average: in the unit cube's volume, or on the unit sphere.
double
radiusOf(const std::string& a_name, const std::size_t a_n)
{
  if (a_name == "uniform-cube") {
    return std::cbrt(3.0 * Neighbors / (4.0 * M_PI * double(a_n)));
  }

  return std::sqrt(4.0 * Neighbors / double(a_n));
}

std::vector<std::size_t>
sampleOf(const std::size_t a_n, const std::size_t a_m)
{
  std::vector<std::size_t> s;
  const std::size_t        m = std::min(a_n, a_m);

  for (std::size_t i = 0; i < m; i++) {
    s.push_back(i * (a_n / m));
  }

  return s;
}

double
dist2(const double* a, const double* b)
{
  const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
  return x * x + y * y + z * z;
}

Bench::Result
resultOf(const std::string& a_task,
         const std::string& a_input,
         const std::size_t  a_size,
         const uint64_t     a_seed,
         const std::string& a_query,
         const std::size_t  a_queries,
         const std::string& a_unit,
         const std::string& a_prec)
{
  Bench::Result r;
  r.benchmark = task(a_task);
  r.input     = a_input;
  r.inputSize = a_size;
  r.seed      = a_seed;
  r.query     = a_query;
  r.queries   = a_queries;
  r.unit      = a_unit;
  r.precision = a_prec;
  r.device    = OnGpu ? "gpu" : "cpu";
  return r;
}

template <class Solver>
void
describe(Bench::Result& a_r, const Contender<Solver>& a_c)
{
  a_r.contender     = a_c.library;
  a_r.configuration = a_c.configuration;
  a_r.params        = a_c.params;
  a_r.baseline      = a_c.baseline;
  a_r.builds        = a_c.builds;
  a_r.memoryBytes   = a_c.solver->bytes();
}

// ---------------------------------------------------------------------------------------------
// Points: nearest neighbors and radius search
// ---------------------------------------------------------------------------------------------

template <class T>
std::vector<Contender<PointSolver>>
pointContenders(const PointsIn<T>& a_in, const bool a_radius)
{
  std::vector<Contender<PointSolver>> cs;
  const std::vector<int>              ebgBuild = {OnGpu ? 0 : 1};
  const std::vector<int>              axBuild  = threadCounts();

  cs.push_back({"EBGeometry",
                "PointCloudBVH",
                {{"K", "4"}, {"W", "4"}, {"target_leaf_size", "64"}},
                true,
                EBG::points(a_in, "PointCloudBVH", 0),
                ebgBuild,
                {}});
  cs.push_back({"EBGeometry",
                "PointCloudHashGrid",
                {{"target_per_cell", "1"}},
                false,
                EBG::points(a_in, "PointCloudHashGrid", 0),
                ebgBuild,
                {}});

  if (a_radius) {
    cs.push_back({"EBGeometry",
                  "PointCloudHashGrid, cell = radius",
                  {{"cell_size", "radius"}},
                  false,
                  EBG::points(a_in, "PointCloudHashGrid-cell=r", 0),
                  ebgBuild,
                  {}});
  }

  const std::vector<std::pair<std::string, std::string>> bvh = {{"construction", "Morton64 (default)"}};

  cs.push_back({"ArborX",
                "BVH, callback",
                {bvh[0], {"predicate_sorting", "on (default)"}},
                false,
                AX::points(a_in, "callback"),
                axBuild,
                {}});
  cs.push_back({"ArborX",
                "BVH, callback, unsorted",
                {bvh[0], {"predicate_sorting", "off"}},
                false,
                AX::points(a_in, "callback-nosort"),
                axBuild,
                {}});
  cs.push_back({"ArborX",
                "BVH, values and offsets",
                {bvh[0], {"predicate_sorting", "on (default)"}},
                false,
                AX::points(a_in, "crs"),
                axBuild,
                {}});
  return cs;
}

// The brute-force k nearest other squared distances of the sampled points.
std::map<std::size_t, std::vector<double>>
bruteNearest(const std::vector<double>& a_x, const std::set<std::size_t>& a_qs, const int a_k)
{
  const std::size_t                n = a_x.size() / 3;
  const std::vector<std::size_t>   qv(a_qs.begin(), a_qs.end());
  std::vector<std::vector<double>> t(qv.size());

  Bench::parallelChunks(qv.size(), g_opt.common.threads, 4, [&](const std::size_t b, const std::size_t m) {
    std::vector<double> d;

    for (std::size_t s = b; s < b + m; s++) {
      d.clear();

      for (std::size_t p = 0; p < n; p++) {
        if (p != qv[s]) {
          d.push_back(dist2(&a_x[3 * qv[s]], &a_x[3 * p]));
        }
      }

      std::partial_sort(d.begin(), d.begin() + a_k, d.end());
      t[s].assign(d.begin(), d.begin() + a_k);
    }
  });

  std::map<std::size_t, std::vector<double>> out;

  for (std::size_t s = 0; s < qv.size(); s++) {
    out[qv[s]] = std::move(t[s]);
  }

  return out;
}

// The brute-force radius answer of the sampled points: the points surely within, and those within rounding of the
// radius (either answer is right for them).
struct BallTruth
{
  uint32_t              count = 0;
  uint64_t              sum   = 0;
  std::vector<uint32_t> ambiguous;
};

std::map<std::size_t, BallTruth>
bruteWithin(const std::vector<double>& a_x, const std::set<std::size_t>& a_qs, const double a_r, const double a_tol)
{
  const std::size_t              n = a_x.size() / 3;
  const std::vector<std::size_t> qv(a_qs.begin(), a_qs.end());
  std::vector<BallTruth>         t(qv.size());

  Bench::parallelChunks(qv.size(), g_opt.common.threads, 4, [&](const std::size_t b, const std::size_t m) {
    for (std::size_t s = b; s < b + m; s++) {
      for (std::size_t p = 0; p < n; p++) {
        if (p == qv[s]) {
          continue;
        }

        const double d = std::sqrt(dist2(&a_x[3 * qv[s]], &a_x[3 * p]));

        if (d <= a_r - a_tol) {
          t[s].count++;
          t[s].sum += p;
        }
        else if (d <= a_r + a_tol) {
          t[s].ambiguous.push_back(uint32_t(p));
        }
      }
    }
  });

  std::map<std::size_t, BallTruth> out;

  for (std::size_t s = 0; s < qv.size(); s++) {
    out[qv[s]] = std::move(t[s]);
  }

  return out;
}

template <class T>
void
pointInput(const std::string& a_name, std::vector<Bench::Result>& a_out)
{
  const bool                  isFloat = std::is_same_v<T, float>;
  const std::string           prec    = isFloat ? "float" : "double";
  const std::size_t           n       = g_opt.common.quick ? 50000 : 500000;
  const std::vector<double>   xd      = cloud(a_name, n);
  const std::vector<T>        xt(xd.begin(), xd.end());
  const std::vector<double>   x(xt.begin(), xt.end()); // the points as the libraries see them, for the references
  const std::vector<uint32_t> order  = EBG::hilbertOrder<T>(xt.data(), uint32_t(n));
  const T                     radius = T(radiusOf(a_name, n));
  const PointsIn<T>           in{xt.data(), uint32_t(n), order.data(), radius};
  const std::vector<int>      counts = threadCounts();

  std::printf("  %s, %s: %zu points, radius %.4g\n", a_name.c_str(), prec.c_str(), n, double(radius));
  std::fflush(stdout);

  // Nearest neighbors.
  {
    auto cs = pointContenders(in, false);
    timeBuilds(cs);

    for (const int k : {1, MaxK}) {
      std::vector<std::vector<Bench::Rate>> rateOf(cs.size());

      for (const int threads : counts) {
        std::vector<Turn> turns;

        for (auto& c : cs) {
          PointSolver* s = c.solver.get();
          turns.push_back(Turn{[s, threads, k]() { return s->nearest(threads, k); }, {}});
        }

        alternate(turns, g_opt.common.reps, threads);

        for (std::size_t i = 0; i < cs.size(); i++) {
          rateOf[i].push_back({threads, rates(turns[i].ms, n)});
        }
      }

      std::vector<std::vector<Nb>> answers;

      for (auto& c : cs) {
        answers.push_back(c.solver->fetchNearest(k));
      }

      const double rel  = isFloat ? 2e-5 : 1e-12;
      auto         near = [&](double a, double b) { return std::abs(a - b) <= rel * std::max(a, b) + 1e-30; };
      auto         same = [&](const std::vector<Nb>& a, const std::vector<Nb>& b, std::size_t q) {
        for (int j = 0; j < k; j++) {
          if (!near(a[q * k + j].d2, b[q * k + j].d2)) {
            return false;
          }
        }
        return true;
      };

      std::set<std::size_t> qs;

      for (const auto s : sampleOf(n, g_opt.common.quick ? 200 : 500)) {
        qs.insert(s);
      }

      for (std::size_t i = 1; i < cs.size(); i++) {
        for (std::size_t q = 0; q < n && qs.size() < 3000; q++) {
          if (!same(answers[i], answers[0], q)) {
            qs.insert(q);
          }
        }
      }

      const auto truth = bruteNearest(x, qs, k);
      auto       right = [&](const std::vector<Nb>& a, std::size_t q) {
        const auto& t = truth.at(q);
        for (int j = 0; j < k; j++) {
          const Nb& h = a[q * k + j];
          if (h.id == UINT32_MAX || h.id == q || !near(h.d2, t[j]) || !near(dist2(&x[3 * q], &x[3 * h.id]), t[j])) {
            return false;
          }
        }
        return true;
      };

      for (std::size_t i = 0; i < cs.size(); i++) {
        Bench::Result r =
          resultOf("nearest-neighbor", a_name, n, PointSeed, "nearest-k" + std::to_string(k), n, "queries", prec);
        describe(r, cs[i]);
        r.rates = rateOf[i];

        Bench::Check brute{"brute-force"};

        for (const auto q : sampleOf(n, g_opt.common.quick ? 200 : 500)) {
          brute.checked++;

          if (!right(answers[i], q)) {
            brute.mismatches++;
            brute.unexplained++;
          }
        }

        r.checks.push_back(brute);

        if (i != 0) {
          Bench::Check vs{cs[0].library + " " + cs[0].configuration};

          for (std::size_t q = 0; q < n; q++) {
            vs.checked++;

            if (same(answers[i], answers[0], q)) {
              continue;
            }

            vs.mismatches++;

            if (truth.count(q) && right(answers[i], q) && right(answers[0], q)) {
              vs.explained["rounding"]++;
            }
            else {
              vs.unexplained++;
            }
          }

          r.checks.push_back(vs);
        }

        a_out.push_back(r);
      }
    }
  }

  // Radius search.
  {
    auto cs = pointContenders(in, true);
    timeBuilds(cs);
    std::vector<std::vector<Bench::Rate>> rateOf(cs.size());

    for (const int threads : counts) {
      std::vector<Turn> turns;

      for (auto& c : cs) {
        PointSolver* s = c.solver.get();
        turns.push_back(Turn{[s, threads]() { return s->within(threads); }, {}});
      }

      alternate(turns, g_opt.common.reps, threads);

      for (std::size_t i = 0; i < cs.size(); i++) {
        rateOf[i].push_back({threads, rates(turns[i].ms, n)});
      }
    }

    std::vector<std::vector<Ball>> answers;

    for (auto& c : cs) {
      answers.push_back(c.solver->fetchWithin());
    }

    auto same = [](const Ball& a, const Ball& b) { return a.count == b.count && a.idSum == b.idSum; };

    std::set<std::size_t> qs;

    for (const auto s : sampleOf(n, g_opt.common.quick ? 200 : 500)) {
      qs.insert(s);
    }

    for (std::size_t i = 1; i < cs.size(); i++) {
      for (std::size_t q = 0; q < n && qs.size() < 5000; q++) {
        if (!same(answers[i][q], answers[0][q])) {
          qs.insert(q);
        }
      }
    }

    // A point within rounding of the radius may be counted by one test and not by another (ArborX compares the
    // distance with the radius, EBGeometry the squared distance with the squared radius).
    const double tol   = (isFloat ? 32.0 * 1.2e-7 : 32.0 * 2.3e-16);
    const auto   truth = bruteWithin(x, qs, double(radius), tol);

    // 0 wrong, 1 right, 2 right with a point within rounding of the radius decided either way, -1 not checked.
    auto judge = [&](const Ball& a, std::size_t q) -> int {
      const BallTruth&  t = truth.at(q);
      const std::size_t m = t.ambiguous.size();

      if (m > 20) {
        return -1;
      }

      for (uint32_t mask = 0; mask < (1u << m); mask++) {
        uint32_t c = t.count;
        uint64_t s = t.sum;

        for (std::size_t b = 0; b < m; b++) {
          if (mask & (1u << b)) {
            c++;
            s += t.ambiguous[b];
          }
        }

        if (c == a.count && s == a.idSum) {
          return m == 0 ? 1 : 2;
        }
      }

      return 0;
    };

    for (std::size_t i = 0; i < cs.size(); i++) {
      Bench::Result r = resultOf("radius", a_name, n, PointSeed, "within-r32", n, "queries", prec);
      describe(r, cs[i]);
      r.params.push_back({"radius", Bench::number(double(radius))});
      r.rates = rateOf[i];

      Bench::Check brute{"brute-force"};

      for (const auto q : sampleOf(n, g_opt.common.quick ? 200 : 500)) {
        brute.checked++;

        if (judge(answers[i][q], q) == 0) {
          brute.mismatches++;
          brute.unexplained++;
        }
      }

      r.checks.push_back(brute);

      if (i != 0) {
        Bench::Check vs{cs[0].library + " " + cs[0].configuration};

        for (std::size_t q = 0; q < n; q++) {
          vs.checked++;

          if (same(answers[i][q], answers[0][q])) {
            continue;
          }

          vs.mismatches++;

          if (truth.count(q) && judge(answers[i][q], q) > 0 && judge(answers[0][q], q) > 0) {
            vs.explained["at the radius"]++;
          }
          else {
            vs.unexplained++;
          }
        }

        r.checks.push_back(vs);
      }

      a_out.push_back(r);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Rays (RayTracing's scene, rays and checks)
// ---------------------------------------------------------------------------------------------

struct D3
{
  double x, y, z;
};
D3
operator+(D3 a, D3 b)
{
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}
D3
operator-(D3 a, D3 b)
{
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
D3
operator*(double s, D3 a)
{
  return {s * a.x, s * a.y, s * a.z};
}
double
dot(D3 a, D3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
D3
cross(D3 a, D3 b)
{
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
D3
normalize(D3 a)
{
  return (1.0 / std::sqrt(dot(a, a))) * a;
}

void
push(std::vector<double>& a_r, D3 o, D3 d)
{
  d = normalize(d);

  for (const double v : {o.x, o.y, o.z, d.x, d.y, d.z}) {
    a_r.push_back(v);
  }
}

// RayTracing's camera frame and random rays, in double.
std::vector<double>
cameraRays(const double* a_lo, const double* a_hi)
{
  const D3 lo{a_lo[0], a_lo[1], a_lo[2]};
  const D3 hi{a_hi[0], a_hi[1], a_hi[2]};
  const D3 c   = 0.5 * (lo + hi);
  const D3 ext = hi - lo;
  D3       eye, target;
  double   fovY;

  if (g_opt.camera == "inside") {
    const bool   alongX = ext.x >= ext.z;
    const D3     axis   = alongX ? D3{1, 0, 0} : D3{0, 0, 1};
    const double len    = alongX ? ext.x : ext.z;
    eye                 = D3{c.x, lo.y + 0.25 * ext.y, c.z} - (0.35 * len) * axis;
    target              = D3{c.x, lo.y + 0.35 * ext.y, c.z} + (0.35 * len) * axis;
    fovY                = 60.0;
  }
  else {
    const double r = 0.5 * std::sqrt(dot(ext, ext));
    fovY           = 40.0;
    const double d = 0.7 * r / std::tan(0.5 * fovY * M_PI / 180.0);
    eye            = c + d * normalize(D3{0.35, 0.25, 1.0});
    target         = c;
  }

  const D3     fwd    = normalize(target - eye);
  const D3     right  = normalize(cross(fwd, D3{0, 1, 0}));
  const D3     up     = cross(right, fwd);
  const double tanY   = std::tan(0.5 * fovY * M_PI / 180.0);
  const double aspect = double(g_opt.width) / double(g_opt.height);

  std::vector<double> rays;

  for (int j = 0; j < g_opt.height; j++) {
    for (int i = 0; i < g_opt.width; i++) {
      const double px = (2.0 * (i + 0.5) / g_opt.width - 1.0) * tanY * aspect;
      const double py = (1.0 - 2.0 * (j + 0.5) / g_opt.height) * tanY;
      push(rays, eye, fwd + px * right + py * up);
    }
  }

  return rays;
}

std::vector<double>
randomRays(const double* a_lo, const double* a_hi, const std::size_t a_n)
{
  Bench::Rng          rng{RaySeed};
  std::vector<double> rays;

  for (std::size_t i = 0; i < a_n; i++) {
    const D3 o{a_lo[0] + rng.uniform() * (a_hi[0] - a_lo[0]),
               a_lo[1] + rng.uniform() * (a_hi[1] - a_lo[1]),
               a_lo[2] + rng.uniform() * (a_hi[2] - a_lo[2])};

    const double z   = 2.0 * rng.uniform() - 1.0;
    const double phi = 2.0 * M_PI * rng.uniform();
    const double rho = std::sqrt(std::max(0.0, 1.0 - z * z));

    push(rays, o, D3{rho * std::cos(phi), rho * std::sin(phi), z});
  }

  return rays;
}

// The GPU suite's brute force (GPU/main.cu): every crossing of a ray with the triangles, with its margin, the
// distance from the ray to the triangle's nearest edge (positive when it passes inside).
double g_graze = 0.0;

double
segmentDistance(const D3& p0, const D3& p1, const D3& q0, const D3& q1)
{
  const D3     d1  = p1 - p0;
  const D3     d2  = q1 - q0;
  const D3     r   = p0 - q0;
  const double a   = dot(d1, d1);
  const double e   = dot(d2, d2);
  const double f   = dot(d2, r);
  const double c   = dot(d1, r);
  const double b   = dot(d1, d2);
  const double den = a * e - b * b;
  double       s   = den > 0.0 ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0.0;
  double       t   = (b * s + f) / e;

  if (t < 0.0) {
    t = 0.0;
    s = std::clamp(-c / a, 0.0, 1.0);
  }
  else if (t > 1.0) {
    t = 1.0;
    s = std::clamp((b - c) / a, 0.0, 1.0);
  }

  const D3 x = (p0 + s * d1) - (q0 + t * d2);
  return std::sqrt(dot(x, x));
}

struct Crossing
{
  double t;
  double margin;
};

std::vector<Crossing>
bruteRay(const std::vector<double>& a_tri, const D3& o, const D3& d, const double a_far)
{
  std::vector<Crossing> out;
  const std::size_t     nt = a_tri.size() / 9;

  for (std::size_t i = 0; i < nt; i++) {
    const double* v = &a_tri[9 * i];
    const D3      a{v[0], v[1], v[2]};
    const D3      e1  = D3{v[3], v[4], v[5]} - a;
    const D3      e2  = D3{v[6], v[7], v[8]} - a;
    const D3      pv  = cross(d, e2);
    const double  det = dot(e1, pv);

    if (det == 0.0) {
      continue;
    }

    const double inv    = 1.0 / det;
    const D3     s      = o - a;
    const double u      = dot(s, pv) * inv;
    const D3     qv     = cross(s, e1);
    const double vv     = dot(d, qv) * inv;
    const double w      = 1.0 - u - vv;
    const double t      = dot(e2, qv) * inv;
    const bool   inside = u >= 0.0 && vv >= 0.0 && w >= 0.0 && t > 0.0;

    if (!inside && (u < -0.05 || vv < -0.05 || w < -0.05 || t <= -g_graze)) {
      continue;
    }

    const D3     far = o + a_far * d;
    const D3     b   = a + e1;
    const D3     c   = a + e2;
    const double m =
      std::min(segmentDistance(o, far, a, b), std::min(segmentDistance(o, far, b, c), segmentDistance(o, far, c, a)));

    if (!inside && m > g_graze) {
      continue;
    }

    out.push_back(Crossing{t, inside ? m : -m});
  }

  return out;
}

enum class Verdict
{
  Exact,
  Graze,
  Wrong
};

// Exact (the nearest clear crossing, or a miss where there is none), a graze (it matches a grazing crossing or skips
// one, and every crossing it skips is a graze), or wrong.
Verdict
judge(const std::vector<Crossing>& a_x, const double a_t, const double a_tol, const double a_rel)
{
  const Crossing* clear = nullptr;

  for (const auto& x : a_x) {
    if (x.margin >= g_graze && x.t >= 0.0 && (!clear || x.t < clear->t)) {
      clear = &x;
    }
  }

  auto near = [&](double a, double b) { return std::abs(a - b) <= a_tol + a_rel * std::abs(a); };

  if (!std::isfinite(a_t)) {
    return clear ? Verdict::Wrong : (a_x.empty() ? Verdict::Exact : Verdict::Graze);
  }

  bool matched = false;

  for (const auto& x : a_x) {
    if (near(x.t, a_t)) {
      matched = true;
    }
    else if (x.t < a_t && x.margin >= g_graze) {
      return Verdict::Wrong;
    }
  }

  if (!matched) {
    return Verdict::Wrong;
  }

  return (clear && near(clear->t, a_t)) ? Verdict::Exact : Verdict::Graze;
}

template <class T>
void
rayScene(std::vector<Bench::Result>& a_out)
{
  const bool        isFloat = std::is_same_v<T, float>;
  const std::string prec    = isFloat ? "float" : "double";
  std::string       name    = g_opt.scene;

  if (name.find_last_of('/') != std::string::npos) {
    name = name.substr(name.find_last_of('/') + 1);
  }

  if (name.find('.') != std::string::npos) {
    name = name.substr(0, name.find('.'));
  }

  // The triangles as both libraries see them: read once by EBGeometry's reader, in this precision.
  const std::vector<T>      tt = EBG::readMesh<T>(g_opt.scene, g_opt.warn);
  const std::vector<double> tri(tt.begin(), tt.end());
  const std::size_t         nt = tri.size() / 9;

  double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};

  for (std::size_t i = 0; i < tri.size(); i++) {
    lo[i % 3] = std::min(lo[i % 3], tri[i]);
    hi[i % 3] = std::max(hi[i % 3], tri[i]);
  }

  const double diag = std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                (hi[2] - lo[2]) * (hi[2] - lo[2]));
  g_graze           = (isFloat ? 4e-6 : 1e-12) * diag;
  const double tol  = (isFloat ? 1e-6 : 1e-12) * diag;
  const double rel  = isFloat ? 1e-4 : 1e-9;

  const std::vector<double> cam = cameraRays(lo, hi);
  const std::vector<double> rnd = randomRays(lo, hi, cam.size() / 6);
  const std::vector<T>      camT(cam.begin(), cam.end());
  const std::vector<T>      rndT(rnd.begin(), rnd.end());
  // The rays as both libraries see them, for the references.
  const std::vector<std::vector<double>> raysD      = {std::vector<double>(camT.begin(), camT.end()),
                                                       std::vector<double>(rndT.begin(), rndT.end())};
  const char* const                      setName[2] = {"coherent", "incoherent"};

  MeshIn<T> in;
  in.tri      = tt.data();
  in.n        = uint32_t(nt);
  in.rays     = {camT.data(), rndT.data()};
  in.rayCount = {camT.size() / 6, rndT.size() / 6};

  std::printf("  %s, %s: %zu triangles, %zu rays per set\n", name.c_str(), prec.c_str(), nt, in.rayCount[0]);
  std::fflush(stdout);

  std::vector<Contender<RaySolver>> cs;
  const std::vector<int>            ebgBuild = {OnGpu ? 0 : 1};

  for (const auto& c : EBG::rayConfigs()) {
    cs.push_back(
      {"EBGeometry",
       c == "SAH" ? "TriMeshSDF" : "TriMeshSDF, device build",
       {{"K", "4"}, {"W", "4"}, {"max_leaf_groups", "4"}, {"construction", c == "SAH" ? "SAH" : "Morton (device)"}},
       c == "SAH",
       EBG::rays(in, c, 0),
       ebgBuild,
       {}});
  }

  cs.push_back({"ArborX",
                "BVH, closest hit written here",
                {{"construction", "Morton64 (default)"}, {"predicate_sorting", "on (default)"}},
                false,
                AX::rays(in, "ordered-mt"),
                threadCounts(),
                {}});
  cs.push_back({"ArborX",
                "BVH, closest hit written here, unsorted",
                {{"construction", "Morton64 (default)"}, {"predicate_sorting", "off"}},
                false,
                AX::rays(in, "ordered-mt-nosort"),
                threadCounts(),
                {}});

  timeBuilds(cs);

  for (auto& c : cs) {
    if (c.solver->where() == "host") {
      c.configuration += " (host build)";

      for (auto& b : c.builds) {
        b.threads = 1;
      }
    }
  }

  for (int set = 0; set < 2; set++) {
    const std::size_t                     nr = in.rayCount[set];
    std::vector<std::vector<Bench::Rate>> rateOf(cs.size());

    for (const int threads : threadCounts()) {
      std::vector<Turn> turns;

      for (auto& c : cs) {
        RaySolver* s = c.solver.get();
        turns.push_back(Turn{[s, threads, set]() { return s->trace(threads, set); }, {}});
      }

      alternate(turns, g_opt.common.reps, threads);

      for (std::size_t i = 0; i < cs.size(); i++) {
        rateOf[i].push_back({threads, rates(turns[i].ms, nr)});
      }
    }

    std::vector<std::vector<Hit>> answers;

    for (auto& c : cs) {
      answers.push_back(c.solver->fetch(set));
    }

    auto same = [&](const Hit& a, const Hit& b) {
      if (std::isfinite(a.t) != std::isfinite(b.t)) {
        return false;
      }
      return !std::isfinite(a.t) || std::abs(a.t - b.t) <= rel * a.t + tol;
    };

    const auto            sample = sampleOf(nr, g_opt.common.quick ? 500 : 2000);
    std::set<std::size_t> qs(sample.begin(), sample.end());

    for (std::size_t i = 1; i < cs.size(); i++) {
      for (std::size_t s = 0; s < nr && qs.size() < 7000; s++) {
        if (!same(answers[i][s], answers[0][s])) {
          qs.insert(s);
        }
      }
    }

    const std::vector<std::size_t>     qv(qs.begin(), qs.end());
    std::vector<std::vector<Crossing>> xs(qv.size());
    const std::vector<double>&         ray = raysD[set];

    Bench::parallelChunks(qv.size(), g_opt.common.threads, 1, [&](const std::size_t b, const std::size_t m) {
      for (std::size_t s = b; s < b + m; s++) {
        const double* r = &ray[6 * qv[s]];
        xs[s]           = bruteRay(tri, D3{r[0], r[1], r[2]}, D3{r[3], r[4], r[5]}, 4.0 * diag);
      }
    });

    std::map<std::size_t, std::size_t> slot;

    for (std::size_t s = 0; s < qv.size(); s++) {
      slot[qv[s]] = s;
    }

    // A sliver: a triangle whose height is under 1e-3 of its longest edge. EBGeometry widens its triangle test by the
    // rounding error of the crossing, scaled by the longest edges, so a ray passing outside a sliver can count as
    // crossing it (RayTracing's "hit outside a sliver triangle" class).
    auto sliver = [&](const Hit& a_h) {
      if (!std::isfinite(a_h.t) || a_h.id >= nt) {
        return false;
      }
      const double* v = &tri[9 * std::size_t(a_h.id)];
      const D3      a{v[0], v[1], v[2]}, b{v[3], v[4], v[5]}, c{v[6], v[7], v[8]};
      const D3      nn = cross(b - a, c - a);
      const double  e2 = std::max(dot(b - a, b - a), std::max(dot(c - b, c - b), dot(a - c, a - c)));
      return std::sqrt(dot(nn, nn)) / e2 < 1e-3;
    };

    for (std::size_t i = 0; i < cs.size(); i++) {
      Bench::Result r = resultOf(
        "closest-hit", name, nt, set == 0 ? 0 : RaySeed, std::string("closest-hit-") + setName[set], nr, "rays", prec);
      describe(r, cs[i]);
      r.rates = rateOf[i];

      Bench::Check brute{"brute-force"};

      for (const auto s : sample) {
        brute.checked++;
        const Verdict v = judge(xs[slot.at(s)], answers[i][s].t, tol, rel);

        if (v == Verdict::Exact) {
          continue;
        }

        brute.mismatches++;

        if (v == Verdict::Graze) {
          brute.explained["graze"]++;
        }
        else if (sliver(answers[i][s])) {
          brute.explained["sliver"]++;
        }
        else {
          brute.unexplained++;
        }
      }

      r.checks.push_back(brute);

      if (i != 0) {
        Bench::Check vs{cs[0].library + " " + cs[0].configuration};

        for (std::size_t s = 0; s < nr; s++) {
          vs.checked++;

          if (same(answers[i][s], answers[0][s])) {
            continue;
          }

          vs.mismatches++;
          const auto it = slot.find(s);

          if (it == slot.end()) {
            vs.unexplained++;
            continue;
          }

          const Verdict va = judge(xs[it->second], answers[i][s].t, tol, rel);
          const Verdict vb = judge(xs[it->second], answers[0][s].t, tol, rel);

          if (va != Verdict::Wrong && vb != Verdict::Wrong) {
            vs.explained["graze"]++;
          }
          else if ((va != Verdict::Wrong || sliver(answers[i][s])) && (vb != Verdict::Wrong || sliver(answers[0][s]))) {
            vs.explained["sliver"]++;
          }
          else {
            vs.unexplained++;
          }
        }

        r.checks.push_back(vs);
      }

      a_out.push_back(r);
    }
  }
}

void
usage()
{
  std::printf(
    "usage: %s [--scene FILE] [--warn] [--camera outside|inside] [--width W] [--height H] "
    "[--only points|rays] [options]\n"
    "  ArborX (on Kokkos) and EBGeometry: nearest neighbors, radius search and closest-hit rays, in float\n"
    "  and double. --scene: the mesh to trace (default: the armadillo); --warn loads a mesh with defects.\n%s",
    Program,
    Bench::commonUsage());
}

} // namespace

int
main(int argc, char** argv)
{
  g_opt.common = Bench::parse(argc, argv);

  for (std::size_t i = 0; i < g_opt.common.rest.size(); i++) {
    const std::string& a    = g_opt.common.rest[i];
    auto               next = [&]() -> std::string {
      if (i + 1 >= g_opt.common.rest.size()) {
        usage();
        std::exit(1);
      }
      return g_opt.common.rest[++i];
    };

    if (a == "--scene") {
      g_opt.scene = next();
    }
    else if (a == "--warn") {
      g_opt.warn = true;
    }
    else if (a == "--camera") {
      g_opt.camera = next();
    }
    else if (a == "--width") {
      g_opt.width = std::stoi(next());
    }
    else if (a == "--height") {
      g_opt.height = std::stoi(next());
    }
    else if (a == "--only") {
      g_opt.only = next();
    }
    else {
      usage();
      return a == "--help" || a == "-h" ? 0 : 1;
    }
  }

  if (g_opt.width <= 0 || g_opt.height <= 0) {
    g_opt.width  = g_opt.common.quick ? 640 : 1920;
    g_opt.height = g_opt.common.quick ? 360 : 1080;
  }

  if (!OnGpu && (std::getenv("OMP_PROC_BIND") || std::getenv("OMP_PLACES"))) {
    std::printf("%s: warning: OMP_PROC_BIND or OMP_PLACES is set. The OpenMP runtime then binds the calling thread,\n"
                "  and EBGeometry's threads, which it starts, inherit that binding: unset both for a fair run.\n",
                Program);
  }

  AX::initialize(argc, argv, g_opt.common.threads);

  std::printf("%s: %s; %s; float and double; %d timed repetitions after one warm-up%s\n",
              Program,
              AX::version().c_str(),
              OnGpu ? EBG::deviceName().c_str() : (std::to_string(g_opt.common.threads) + " threads").c_str(),
              g_opt.common.reps,
              g_opt.common.quick ? "; quick: small sizes, measures nothing" : "");

  std::vector<Bench::Result> results;

  if (g_opt.only.empty() || g_opt.only == "points") {
    for (const std::string input : {"uniform-cube", "sphere-surface"}) {
      pointInput<float>(input, results);
      pointInput<double>(input, results);
    }
  }

  if (g_opt.only.empty() || g_opt.only == "rays") {
    rayScene<float>(results);
    rayScene<double>(results);
  }

  AX::finalize();

  Bench::report(results, OnGpu ? 0 : g_opt.common.threads);

  if (!g_opt.common.json.empty() && !Bench::write(g_opt.common.json, Program, results)) {
    std::fprintf(stderr, "%s: cannot write %s\n", Program, g_opt.common.json.c_str());
    return 1;
  }

  for (const auto& r : results) {
    if (r.status() == "fail") {
      return 2;
    }
  }

  return 0;
}
