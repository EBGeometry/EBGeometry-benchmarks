// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// GPU: EBGeometry and cuBQL on the same NVIDIA GPU, through the same CUDA compiler, in float, on the CPU
// benchmarks' inputs.
//
//   - builds: every builder each library offers, over the nearest-neighbor point clouds and the armadillo;
//   - queries, timed on every tree each library builds: every point's 1 and 8 nearest other points (as
//     NearestNeighbor), the closest point on the mesh (as MeshSDF), and closest-hit rays (as RayTracing).
//
// Each library runs at its defaults and at its tuned leaf size (see GPU/README.md). The libraries take turns:
// every timed repetition runs each configuration once, starting from a rotating position. Each time is between two
// CUDA events around the operation, the device synchronized before and after; the inputs are already on the device.
// A configuration's answers are checked against the baseline's (EBGeometry's default) on every query, and against
// a double-precision brute force on a sample, before its time is shown.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../Common/Bench.hpp"
#include "Sides.hpp"

namespace {

using namespace Gpu;

// ---------------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------------

constexpr uint64_t PointSeed = 123456789ull; // NearestNeighbor
constexpr uint64_t QuerySeed = 20261219ull;  // MeshSDF
constexpr uint64_t RaySeed   = 20261120ull;  // RayTracing

// cuBQL's builders, and the leaf sizes it is run at: 0, its builders' own choice (one primitive per leaf), and the
// makeLeafThreshold its queries of that task ran fastest with on the GPU this benchmark was written on (see
// GPU/README.md). --cubql-point-leaves and --cubql-mesh-leaves change them, to explore.
const std::vector<std::string> CuBQLBuilders    = {"spatial-median", "radix", "rebin-morton", "sah", "elh"};
std::vector<int>               CuBQLPointLeaves = {0, 32};
std::vector<int>               CuBQLMeshLeaves  = {0, 4};

// EBGeometry's TriMeshSDF constructions, and its leaves: at most 4 groups of 4 triangles (MeshSDF's and the
// readers' default).
const std::vector<std::string> EBGConstructions = {
  "SAH", "MidpointSplit", "CentroidSplit", "ClusterSAH", "Morton", "Nested", "Hilbert"};
constexpr int EBGMaxLeafGroups = 4;

struct Options
{
  Bench::Options common;
  std::string    mesh = BENCHMARK_MODELS_DIR "/armadillo.obj";
  std::string    only; // build-and-nn, mesh, or empty for both
};

Options g_opt;

// ---------------------------------------------------------------------------------------------
// Double-precision geometry for the references
// ---------------------------------------------------------------------------------------------

struct D3
{
  double x, y, z;
};

D3
d3(const P3& p)
{
  return {p.x, p.y, p.z};
}

D3
operator-(D3 a, D3 b)
{
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}

D3
operator+(D3 a, D3 b)
{
  return {a.x + b.x, a.y + b.y, a.z + b.z};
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

// ---------------------------------------------------------------------------------------------
// Inputs: the CPU benchmarks' own
// ---------------------------------------------------------------------------------------------

std::vector<P3>
uniformCube(const std::size_t a_n)
{
  Bench::Rng      rng{PointSeed};
  std::vector<P3> p(a_n);

  for (auto& x : p) {
    const double u = rng.uniform();
    const double v = rng.uniform();
    const double w = rng.uniform();
    x              = P3{float(u), float(v), float(w)};
  }

  return p;
}

std::vector<P3>
sphereSurface(const std::size_t a_n)
{
  Bench::Rng      rng{PointSeed};
  std::vector<P3> p(a_n);

  for (auto& x : p) {
    const double u   = rng.normal();
    const double v   = rng.normal();
    const double w   = rng.normal();
    const double len = std::sqrt(u * u + v * v + w * w);
    x                = len > 0.0 ? P3{float(u / len), float(v / len), float(w / len)} : P3{1.f, 0.f, 0.f};
  }

  return p;
}

struct Box
{
  D3 lo{1e300, 1e300, 1e300};
  D3 hi{-1e300, -1e300, -1e300};

  double
  diagonal() const
  {
    const D3 d = hi - lo;
    return std::sqrt(dot(d, d));
  }
};

Box
boxOf(const std::vector<Tri9>& a_triangles)
{
  Box b;

  for (const auto& t : a_triangles) {
    for (const P3* p : {&t.a, &t.b, &t.c}) {
      b.lo = {std::min(b.lo.x, double(p->x)), std::min(b.lo.y, double(p->y)), std::min(b.lo.z, double(p->z))};
      b.hi = {std::max(b.hi.x, double(p->x)), std::max(b.hi.y, double(p->y)), std::max(b.hi.z, double(p->z))};
    }
  }

  return b;
}

// MeshSDF's query sets: uniform in the box grown by half its size, and within 1% of the diagonal of the surface.
std::vector<P3>
boxQueries(const Box& a_box, const std::size_t a_n)
{
  Bench::Rng      rng{QuerySeed};
  const D3        c = 0.5 * (a_box.lo + a_box.hi);
  const D3        h = 0.75 * (a_box.hi - a_box.lo);
  std::vector<P3> q;

  for (std::size_t i = 0; i < a_n; i++) {
    const double u = 2.0 * rng.uniform() - 1.0;
    const double v = 2.0 * rng.uniform() - 1.0;
    const double w = 2.0 * rng.uniform() - 1.0;
    q.push_back(P3{float(c.x + u * h.x), float(c.y + v * h.y), float(c.z + w * h.z)});
  }

  return q;
}

std::vector<P3>
shellQueries(const std::vector<Tri9>& a_triangles, const Box& a_box, const std::size_t a_n)
{
  Bench::Rng      rng{QuerySeed + 1};
  const double    band = 0.01 * a_box.diagonal();
  std::vector<P3> q;

  for (std::size_t i = 0; i < a_n; i++) {
    const std::size_t k = std::size_t(rng.uniform() * double(a_triangles.size()));
    double            u = rng.uniform();
    double            v = rng.uniform();

    if (u + v > 1.0) {
      u = 1.0 - u;
      v = 1.0 - v;
    }

    const D3     a   = d3(a_triangles[k].a);
    const D3     b   = d3(a_triangles[k].b);
    const D3     c   = d3(a_triangles[k].c);
    const D3     p   = a + u * (b - a) + v * (c - a);
    const double dx  = rng.normal();
    const double dy  = rng.normal();
    const double dz  = rng.normal();
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double r   = band * rng.uniform() / (len > 0.0 ? len : 1.0);
    q.push_back(P3{float(p.x + r * dx), float(p.y + r * dy), float(p.z + r * dz)});
  }

  return q;
}

Ray6
makeRay(const D3 a_o, D3 a_d)
{
  a_d = normalize(a_d);
  return Ray6{P3{float(a_o.x), float(a_o.y), float(a_o.z)}, P3{float(a_d.x), float(a_d.y), float(a_d.z)}};
}

// RayTracing's "outside" pinhole camera, row by row.
std::vector<Ray6>
cameraRays(const Box& a_box, const int a_width, const int a_height)
{
  const D3          c      = 0.5 * (a_box.lo + a_box.hi);
  const D3          ext    = a_box.hi - a_box.lo;
  const double      r      = 0.5 * std::sqrt(dot(ext, ext));
  const double      fovY   = 40.0;
  const double      d      = 0.7 * r / std::tan(0.5 * fovY * M_PI / 180.0);
  const D3          eye    = c + d * normalize(D3{0.35, 0.25, 1.0});
  const D3          fwd    = normalize(c - eye);
  const D3          right  = normalize(cross(fwd, D3{0, 1, 0}));
  const D3          up     = cross(right, fwd);
  const double      tanY   = std::tan(0.5 * fovY * M_PI / 180.0);
  const double      aspect = double(a_width) / double(a_height);
  std::vector<Ray6> rays;
  rays.reserve(std::size_t(a_width) * std::size_t(a_height));

  for (int j = 0; j < a_height; j++) {
    for (int i = 0; i < a_width; i++) {
      const double px = (2.0 * (i + 0.5) / a_width - 1.0) * tanY * aspect;
      const double py = (1.0 - 2.0 * (j + 0.5) / a_height) * tanY;
      rays.push_back(makeRay(eye, fwd + px * right + py * up));
    }
  }

  return rays;
}

// RayTracing's incoherent rays: origins uniform in the box, directions uniform on the sphere.
std::vector<Ray6>
randomRays(const Box& a_box, const std::size_t a_n)
{
  Bench::Rng        rng{RaySeed};
  std::vector<Ray6> rays(a_n);

  for (auto& r : rays) {
    const D3     o{a_box.lo.x + rng.uniform() * (a_box.hi.x - a_box.lo.x),
               a_box.lo.y + rng.uniform() * (a_box.hi.y - a_box.lo.y),
               a_box.lo.z + rng.uniform() * (a_box.hi.z - a_box.lo.z)};
    const double z   = 2.0 * rng.uniform() - 1.0;
    const double phi = 2.0 * M_PI * rng.uniform();
    const double rho = std::sqrt(std::max(0.0, 1.0 - z * z));
    r                = makeRay(o, D3{rho * std::cos(phi), rho * std::sin(phi), z});
  }

  return rays;
}

std::vector<std::size_t>
sampleOf(const std::size_t a_n, const std::size_t a_m, const uint64_t a_seed)
{
  Bench::Rng               rng{a_seed};
  std::vector<std::size_t> s;

  for (std::size_t i = 0; i < std::min(a_n, a_m); i++) {
    s.push_back(std::size_t(rng.uniform() * double(a_n)));
  }

  return s;
}

// ---------------------------------------------------------------------------------------------
// Brute-force references, in double
// ---------------------------------------------------------------------------------------------

// The k nearest other squared distances of point i.
std::vector<double>
bruteNeighbors(const std::vector<P3>& a_points, const std::size_t a_i, const std::size_t a_k)
{
  std::vector<double> best(a_k, std::numeric_limits<double>::infinity());
  const D3            q = d3(a_points[a_i]);

  for (std::size_t j = 0; j < a_points.size(); j++) {
    if (j == a_i) {
      continue;
    }

    const D3     d  = d3(a_points[j]) - q;
    const double d2 = dot(d, d);

    if (d2 < best[a_k - 1]) {
      std::size_t s = a_k - 1;

      while (s > 0 && best[s - 1] > d2) {
        best[s] = best[s - 1];
        s--;
      }

      best[s] = d2;
    }
  }

  return best;
}

// Ericson, Real-Time Collision Detection 5.1.5, as MeshSDF.
double
pointTriangle2(const D3& p, const D3& a, const D3& b, const D3& c)
{
  const D3     ab    = b - a;
  const D3     ac    = c - a;
  const D3     ap    = p - a;
  const double d1    = dot(ab, ap);
  const double d2    = dot(ac, ap);
  auto         dist2 = [&](const D3& q) {
    const D3 d = p - q;
    return dot(d, d);
  };

  if (d1 <= 0.0 && d2 <= 0.0) {
    return dist2(a);
  }

  const D3     bp  = p - b;
  const double d3_ = dot(ab, bp);
  const double d4  = dot(ac, bp);

  if (d3_ >= 0.0 && d4 <= d3_) {
    return dist2(b);
  }

  const double vc = d1 * d4 - d3_ * d2;

  if (vc <= 0.0 && d1 >= 0.0 && d3_ <= 0.0) {
    return dist2(a + (d1 / (d1 - d3_)) * ab);
  }

  const D3     cp = p - c;
  const double d5 = dot(ab, cp);
  const double d6 = dot(ac, cp);

  if (d6 >= 0.0 && d5 <= d6) {
    return dist2(c);
  }

  const double vb = d5 * d2 - d1 * d6;

  if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
    return dist2(a + (d2 / (d2 - d6)) * ac);
  }

  const double va = d3_ * d6 - d5 * d4;

  if (va <= 0.0 && (d4 - d3_) >= 0.0 && (d5 - d6) >= 0.0) {
    return dist2(b + ((d4 - d3_) / ((d4 - d3_) + (d5 - d6))) * (c - b));
  }

  const double denom = 1.0 / (va + vb + vc);
  return dist2(a + (vb * denom) * ab + (vc * denom) * ac);
}

double
bruteDistance(const std::vector<Tri9>& a_triangles, const P3& a_p)
{
  double   best = std::numeric_limits<double>::infinity();
  const D3 q    = d3(a_p);

  for (const auto& t : a_triangles) {
    best = std::min(best, pointTriangle2(q, d3(t.a), d3(t.b), d3(t.c)));
  }

  return std::sqrt(best);
}

// A ray's crossing of a triangle: its t, and its margin, the distance from the ray to the triangle's nearest edge
// (positive when the ray passes inside, negative outside). A crossing within the graze distance of an edge (a ray
// through an edge, a vertex or a silhouette) may be counted by one float test and not by another: both libraries
// see the same float ray, and a float test can move a crossing by several units in the last place.
double g_graze = 0.0; // set from the mesh: 4e-6 of its diagonal

// The distance between the segments [p0, p1] and [q0, q1] (Ericson 5.1.9).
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
bruteRay(const std::vector<Tri9>& a_triangles, const Ray6& a_ray, const double a_far)
{
  std::vector<Crossing> out;
  const D3              o = d3(a_ray.o);
  const D3              d = d3(a_ray.d);

  for (const auto& tri : a_triangles) {
    const D3     a   = d3(tri.a);
    const D3     e1  = d3(tri.b) - a;
    const D3     e2  = d3(tri.c) - a;
    const D3     pv  = cross(d, e2);
    const double det = dot(e1, pv);

    if (det == 0.0) {
      continue;
    }

    const double inv    = 1.0 / det;
    const D3     s      = o - a;
    const double u      = dot(s, pv) * inv;
    const D3     qv     = cross(s, e1);
    const double v      = dot(d, qv) * inv;
    const double w      = 1.0 - u - v;
    const double t      = dot(e2, qv) * inv;
    const bool   inside = u >= 0.0 && v >= 0.0 && w >= 0.0 && t > 0.0;

    // A cheap rejection of triangles far from the ray, then the exact distance to their edges.
    if (!inside && (u < -0.05 || v < -0.05 || w < -0.05 || t <= -g_graze)) {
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

// How a closest hit (t, or a miss) compares with the crossings: exact (the nearest clear crossing, or a miss where
// there is none), a graze (it matches a grazing crossing, or skips one, and every crossing it skips is a graze), or
// wrong.
enum class RayVerdict
{
  Exact,
  Graze,
  Wrong
};

RayVerdict
judge(const std::vector<Crossing>& a_crossings, const float a_t, const double a_tolerance)
{
  const Crossing* clear = nullptr;

  for (const auto& x : a_crossings) {
    if (x.margin >= g_graze && x.t >= 0.0 && (!clear || x.t < clear->t)) {
      clear = &x;
    }
  }

  auto near = [&](double a, double b) { return std::abs(a - b) <= a_tolerance + 1e-4 * std::abs(a); };

  if (!std::isfinite(a_t)) {
    return clear ? RayVerdict::Wrong : (a_crossings.empty() ? RayVerdict::Exact : RayVerdict::Graze);
  }

  bool matched = false;

  for (const auto& x : a_crossings) {
    if (near(x.t, double(a_t))) {
      matched = true;
    }
    else if (x.t < double(a_t) && x.margin >= g_graze) {
      return RayVerdict::Wrong;
    }
  }

  if (!matched) {
    return RayVerdict::Wrong;
  }

  return (clear && near(clear->t, double(a_t))) ? RayVerdict::Exact : RayVerdict::Graze;
}

// ---------------------------------------------------------------------------------------------
// Timing: every configuration in turn
// ---------------------------------------------------------------------------------------------

struct Contender
{
  std::string             contender;
  std::string             configuration;
  std::function<double()> run; // milliseconds
  std::vector<double>     ms;
};

void
alternate(std::vector<Contender>& a_cs, const int a_reps)
{
  for (auto& c : a_cs) {
    c.run(); // the warm-up
  }

  for (int r = 0; r < a_reps; r++) {
    for (std::size_t j = 0; j < a_cs.size(); j++) {
      Contender& c = a_cs[(j + std::size_t(r)) % a_cs.size()];
      c.ms.push_back(c.run());
    }
  }
}

// Items per second, from milliseconds per call.
Bench::Stats
rates(const std::vector<double>& a_ms, const std::size_t a_items)
{
  std::vector<double> r;

  for (const double ms : a_ms) {
    r.push_back(double(a_items) / (ms * 1.0e-3));
  }

  return Bench::stats(r);
}

Bench::Result
resultOf(const std::string& a_benchmark,
         const std::string& a_input,
         const std::size_t  a_size,
         const uint64_t     a_seed,
         const std::string& a_query,
         const std::size_t  a_queries,
         const std::string& a_unit)
{
  Bench::Result r;
  r.benchmark = a_benchmark;
  r.input     = a_input;
  r.inputSize = a_size;
  r.seed      = a_seed;
  r.query     = a_query;
  r.queries   = a_queries;
  r.unit      = a_unit;
  r.precision = "float";
  r.device    = "gpu";
  return r;
}

// ---------------------------------------------------------------------------------------------
// The trees
// ---------------------------------------------------------------------------------------------

// One tree of one library: its configuration's name, the parameters that select code, and whether it is the
// baseline (EBGeometry's default).
struct Tree
{
  std::string                                      contender;
  std::string                                      configuration;
  std::vector<std::pair<std::string, std::string>> params;
  bool                                             baseline = false;
  std::string                                      builder;
  int                                              leaf = 0;
};

std::string
cubqlName(const std::string& a_builder, const int a_leaf)
{
  return a_builder + (a_leaf == 0 ? "" : ", leaf " + std::to_string(a_leaf));
}

std::vector<Tree>
pointTrees()
{
  std::vector<Tree> t;
  t.push_back(
    Tree{"EBGeometry", "PointCloudBVH", {{"K", "4"}, {"W", "4"}, {"targetLeafSize", "64"}}, true, "PointCloudBVH", 0});
  t.push_back(Tree{"EBGeometry", "PointCloudHashGrid", {{"targetPerCell", "1"}}, false, "PointCloudHashGrid", 0});

  for (const auto& b : CuBQLBuilders) {
    for (const int leaf : CuBQLPointLeaves) {
      t.push_back(Tree{
        "cuBQL", cubqlName(b, leaf), {{"builder", b}, {"makeLeafThreshold", std::to_string(leaf)}}, false, b, leaf});
    }
  }

  t.push_back(Tree{
    "cuBQL", "wide8", {{"builder", "spatial-median"}, {"width", "8"}, {"makeLeafThreshold", "0"}}, false, "wide8", 0});
  return t;
}

std::vector<Tree>
meshTrees()
{
  std::vector<Tree> t;

  for (const auto& c : EBGConstructions) {
    t.push_back(Tree{"EBGeometry",
                     "TriMeshSDF " + c,
                     {{"construction", c},
                      {"K", "4"},
                      {"W", "4"},
                      {"maxLeafGroups", std::to_string(EBGMaxLeafGroups)},
                      {"built", "host"}},
                     c == "SAH",
                     c,
                     EBGMaxLeafGroups});
  }

  // TriMeshSDF::build(): a Morton tree built on the device, with the same leaves.
  t.push_back(Tree{"EBGeometry",
                   "TriMeshSDF build()",
                   {{"construction", "Morton"},
                    {"K", "4"},
                    {"W", "4"},
                    {"maxLeafGroups", std::to_string(EBGMaxLeafGroups)},
                    {"built", "device"}},
                   false,
                   "Device",
                   EBGMaxLeafGroups});

  for (const auto& b : CuBQLBuilders) {
    for (const int leaf : CuBQLMeshLeaves) {
      t.push_back(Tree{
        "cuBQL", cubqlName(b, leaf), {{"builder", b}, {"makeLeafThreshold", std::to_string(leaf)}}, false, b, leaf});
    }
  }

  return t;
}

// ---------------------------------------------------------------------------------------------
// Point clouds: builds and nearest neighbors
// ---------------------------------------------------------------------------------------------

bool
closeSquared(const double a, const double b)
{
  if (!std::isfinite(a) || !std::isfinite(b)) {
    return a == b;
  }

  return std::abs(a - b) <= 1e-5 * std::max(a, b) + 1e-12;
}

void
pointClouds(std::vector<Bench::Result>& a_out)
{
  const std::size_t n    = g_opt.common.quick ? 50000 : 500000;
  const int         reps = g_opt.common.reps;

  for (const std::string input : {"uniform-cube", "sphere-surface"}) {
    const std::vector<P3> points = input == "uniform-cube" ? uniformCube(n) : sphereSurface(n);
    std::printf("=== %s: %zu points\n", input.c_str(), n);

    DeviceArray devicePoints;
    upload(devicePoints, points);
    DeviceArray order;
    upload(order, EBG::hilbertOrder(points));

    const std::vector<Tree>                     trees = pointTrees();
    std::vector<std::unique_ptr<CuBQL::Points>> cq(trees.size());
    std::vector<std::unique_ptr<EBG::Points>>   eb(trees.size());

    for (std::size_t i = 0; i < trees.size(); i++) {
      if (trees[i].contender == "cuBQL") {
        cq[i].reset(new CuBQL::Points(devicePoints.as<P3>(), uint32_t(n)));
      }
      else {
        eb[i].reset(new EBG::Points(devicePoints.as<P3>(), uint32_t(n)));
      }
    }

    // The builds, in turn. EBGeometry's rebuild() into a built structure's arrays is timed too.
    std::vector<Contender> builds;
    std::vector<BuildInfo> info(trees.size() + 2);

    for (std::size_t i = 0; i < trees.size(); i++) {
      const Tree t = trees[i];

      if (t.contender == "cuBQL") {
        CuBQL::Points* p = cq[i].get();
        builds.push_back(
          {t.contender, t.configuration, [p, t, i, &info]() { return (info[i] = p->build(t.builder, t.leaf)).ms; }});
      }
      else {
        EBG::Points* p = eb[i].get();
        builds.push_back(
          {t.contender, t.configuration, [p, t, i, &info]() { return (info[i] = p->build(t.builder)).ms; }});
      }
    }

    EBG::Points       rebuildBVH(devicePoints.as<P3>(), uint32_t(n));
    EBG::Points       rebuildGrid(devicePoints.as<P3>(), uint32_t(n));
    const std::size_t iBVH  = trees.size();
    const std::size_t iGrid = trees.size() + 1;
    builds.push_back({"EBGeometry", "PointCloudBVH rebuild()", [&]() {
                        return (info[iBVH] = rebuildBVH.build("PointCloudBVH-rebuild")).ms;
                      }});
    builds.push_back({"EBGeometry", "PointCloudHashGrid rebuild()", [&]() {
                        return (info[iGrid] = rebuildGrid.build("PointCloudHashGrid-rebuild")).ms;
                      }});

    alternate(builds, reps);

    // The queries on every tree, in turn; then the checks.
    const auto                       sample = sampleOf(n, g_opt.common.quick ? 100 : 500, 11);
    std::vector<std::vector<double>> truth;

    for (const auto s : sample) {
      truth.push_back(bruteNeighbors(points, s, 8));
    }

    std::map<std::size_t, Bench::Check> buildChecks; // per tree, from its k = 1 answers

    for (const int k : {1, 8}) {
      std::vector<Contender>   qs;
      std::vector<std::size_t> idx;

      for (std::size_t i = 0; i < trees.size(); i++) {
        if (k == 8 && trees[i].builder == "wide8") {
          continue; // cuBQL's k-nearest search takes a binary BVH
        }

        idx.push_back(i);

        if (trees[i].contender == "cuBQL") {
          CuBQL::Points* p = cq[i].get();
          qs.push_back({trees[i].contender, trees[i].configuration, [p, &order, k]() {
                          return p->neighbors(order.as<uint32_t>(), k);
                        }});
        }
        else {
          EBG::Points* p = eb[i].get();
          qs.push_back({trees[i].contender, trees[i].configuration, [p, &order, k]() {
                          return p->neighbors(order.as<uint32_t>(), k);
                        }});
        }
      }

      alternate(qs, reps);

      std::vector<std::vector<NbOut>> answers;

      for (const std::size_t i : idx) {
        answers.push_back(trees[i].contender == "cuBQL" ? cq[i]->fetch(k) : eb[i]->fetch(k));
      }

      const std::vector<NbOut>& base = answers[0]; // the baseline is the first tree

      for (std::size_t j = 0; j < idx.size(); j++) {
        const Tree&   t = trees[idx[j]];
        Bench::Result r =
          resultOf("gpu-nearest-neighbor", input, n, PointSeed, "nearest-k" + std::to_string(k), n, "queries");
        r.contender     = t.contender;
        r.configuration = t.configuration;
        r.params        = t.params;
        r.baseline      = t.baseline;
        r.rates.push_back({0, rates(qs[j].ms, n)});
        r.memoryBytes = info[idx[j]].bytes;

        Bench::Check brute{"brute-force"};

        for (std::size_t s = 0; s < sample.size(); s++) {
          for (int q = 0; q < k; q++) {
            const double got  = answers[j][sample[s] * std::size_t(k) + std::size_t(q)].d2;
            const double want = truth[s][std::size_t(q)];
            const bool   bad  = std::abs(got - want) > 1e-4 * want + 1e-12;
            brute.checked++;
            brute.mismatches += bad ? 1 : 0;
            brute.unexplained += bad ? 1 : 0;
          }
        }

        r.checks.push_back(brute);

        if (!t.baseline) {
          Bench::Check vs{trees[0].contender + " " + trees[0].configuration};

          for (std::size_t q = 0; q < base.size(); q++) {
            const bool bad = !closeSquared(answers[j][q].d2, base[q].d2); // the same distance at another index agrees
            vs.checked++;
            vs.mismatches += bad ? 1 : 0;
            vs.unexplained += bad ? 1 : 0;
          }

          r.checks.push_back(vs);
        }

        if (k == 1) {
          buildChecks[idx[j]] = brute;
        }

        a_out.push_back(r);
      }
    }

    // The build results, with the checks of the k = 1 queries on each tree (a rebuild makes the same tree as the
    // build it repeats).
    for (std::size_t i = 0; i < builds.size(); i++) {
      const bool    rebuild = i >= trees.size();
      const Tree&   t       = rebuild ? trees[i == iBVH ? 0 : 1] : trees[i];
      Bench::Result r       = resultOf("gpu-build", input, n, PointSeed, "build", n, "points");
      r.contender           = builds[i].contender;
      r.configuration       = builds[i].configuration;
      r.params              = t.params;
      r.baseline            = !rebuild && t.baseline;

      if (rebuild) {
        r.params.push_back({"rebuild", "true"});
      }

      const Bench::Stats ms = Bench::stats(builds[i].ms);
      r.builds.push_back({0, ms});
      r.rates.push_back({0, rates(builds[i].ms, n)});
      r.memoryBytes = info[i].bytes;
      r.checks.push_back(buildChecks[rebuild ? (i == iBVH ? 0 : 1) : i]);
      a_out.push_back(r);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// The mesh: builds, closest points, closest hits
// ---------------------------------------------------------------------------------------------

void
mesh(std::vector<Bench::Result>& a_out)
{
  const std::vector<Tri9> triangles = EBG::readMesh(g_opt.mesh);
  const Box               box       = boxOf(triangles);
  const double            diagonal  = box.diagonal();
  const std::size_t       nt        = triangles.size();
  const int               reps      = g_opt.common.reps;
  const std::string       input     = "armadillo";
  g_graze                           = 4e-6 * diagonal;

  std::printf("=== %s: %zu triangles\n", input.c_str(), nt);

  DeviceArray deviceTriangles;
  upload(deviceTriangles, triangles);

  const std::vector<Tree>                   trees = meshTrees();
  std::vector<std::unique_ptr<CuBQL::Mesh>> cq(trees.size());
  std::vector<std::unique_ptr<EBG::Mesh>>   eb(trees.size());
  std::vector<BuildInfo>                    info(trees.size());
  std::vector<Contender>                    builds;

  for (std::size_t i = 0; i < trees.size(); i++) {
    const Tree t = trees[i];

    if (t.contender == "cuBQL") {
      cq[i].reset(new CuBQL::Mesh(deviceTriangles.as<Tri9>(), uint32_t(nt)));
      CuBQL::Mesh* p = cq[i].get();
      builds.push_back(
        {t.contender, t.configuration, [p, t, i, &info]() { return (info[i] = p->build(t.builder, t.leaf)).ms; }});
    }
    else {
      eb[i].reset(new EBG::Mesh());
      EBG::Mesh* p = eb[i].get();
      builds.push_back(
        {t.contender, t.configuration, [p, t, i, &info]() { return (info[i] = p->build(t.builder, t.leaf)).ms; }});
    }
  }

  alternate(builds, reps);

  const std::size_t                   base = 0; // EBGeometry SAH: the first tree
  std::map<std::size_t, Bench::Check> buildChecks;

  // Closest points.
  const std::size_t nq = g_opt.common.quick ? 10000 : 200000;

  for (const std::string set : {"box", "shell"}) {
    const std::vector<P3> q = set == "box" ? boxQueries(box, nq) : shellQueries(triangles, box, nq);
    DeviceArray           deviceQueries;
    upload(deviceQueries, q);

    std::vector<Contender> qs;

    for (std::size_t i = 0; i < trees.size(); i++) {
      if (trees[i].contender == "cuBQL") {
        CuBQL::Mesh* p = cq[i].get();
        qs.push_back({trees[i].contender, trees[i].configuration, [p, &deviceQueries, nq]() {
                        return p->closest(deviceQueries.as<P3>(), uint32_t(nq));
                      }});
      }
      else {
        EBG::Mesh* p = eb[i].get();
        qs.push_back({trees[i].contender, trees[i].configuration, [p, &deviceQueries, nq]() {
                        return p->closest(deviceQueries.as<P3>(), uint32_t(nq));
                      }});
      }
    }

    alternate(qs, reps);

    std::vector<std::vector<CPOut>> answers;

    for (std::size_t i = 0; i < trees.size(); i++) {
      answers.push_back(trees[i].contender == "cuBQL" ? cq[i]->fetchClosest() : eb[i]->fetchClosest());
    }

    auto agree = [&](double a, double b) { return std::abs(a - b) <= 1e-4 * std::max(a, b) + 1e-6 * diagonal; };

    // The sample, and every query any configuration disagrees with the baseline on (up to a bound).
    auto                  sample = sampleOf(nq, g_opt.common.quick ? 200 : 1000, 13);
    std::set<std::size_t> extra;

    for (std::size_t i = 0; i < trees.size(); i++) {
      for (std::size_t s = 0; s < nq && extra.size() < 2000; s++) {
        if (!agree(answers[i][s].dist, answers[base][s].dist)) {
          extra.insert(s);
        }
      }
    }

    sample.insert(sample.end(), extra.begin(), extra.end());
    std::vector<double> truth(sample.size());
    Bench::parallelChunks(
      sample.size(), int(std::thread::hardware_concurrency()), 16, [&](std::size_t b, std::size_t m) {
        for (std::size_t s = b; s < b + m; s++) {
          truth[s] = bruteDistance(triangles, q[sample[s]]);
        }
      });

    for (std::size_t i = 0; i < trees.size(); i++) {
      const Tree&   t = trees[i];
      Bench::Result r = resultOf("gpu-closest-point", input, nt, QuerySeed, "closest-point-" + set, nq, "queries");
      r.contender     = t.contender;
      r.configuration = t.configuration;
      r.params        = t.params;
      r.baseline      = t.baseline;
      r.rates.push_back({0, rates(qs[i].ms, nq)});
      r.memoryBytes = info[i].bytes;

      Bench::Check brute{"brute-force"};

      for (std::size_t s = 0; s < sample.size(); s++) {
        const bool bad = !agree(answers[i][sample[s]].dist, truth[s]);
        brute.checked++;
        brute.mismatches += bad ? 1 : 0;
        brute.unexplained += bad ? 1 : 0;
      }

      r.checks.push_back(brute);

      if (!t.baseline) {
        Bench::Check vs{trees[base].contender + " " + trees[base].configuration};

        for (std::size_t s = 0; s < nq; s++) {
          const bool bad = !agree(answers[i][s].dist, answers[base][s].dist);
          vs.checked++;
          vs.mismatches += bad ? 1 : 0;
          vs.unexplained += bad ? 1 : 0;
        }

        r.checks.push_back(vs);
      }

      if (set == "box") {
        buildChecks[i] = brute;
      }

      a_out.push_back(r);
    }
  }

  // Closest hits.
  const int width  = g_opt.common.quick ? 640 : 1920;
  const int height = g_opt.common.quick ? 360 : 1080;

  for (const std::string set : {"coherent", "incoherent"}) {
    const std::vector<Ray6> rays =
      set == "coherent" ? cameraRays(box, width, height) : randomRays(box, std::size_t(width) * std::size_t(height));
    const std::size_t nr = rays.size();
    DeviceArray       deviceRays;
    upload(deviceRays, rays);

    std::vector<Contender> qs;

    for (std::size_t i = 0; i < trees.size(); i++) {
      if (trees[i].contender == "cuBQL") {
        CuBQL::Mesh* p = cq[i].get();
        qs.push_back({trees[i].contender, trees[i].configuration, [p, &deviceRays, nr]() {
                        return p->rays(deviceRays.as<Ray6>(), uint32_t(nr));
                      }});
      }
      else {
        EBG::Mesh* p = eb[i].get();
        qs.push_back({trees[i].contender, trees[i].configuration, [p, &deviceRays, nr]() {
                        return p->rays(deviceRays.as<Ray6>(), uint32_t(nr));
                      }});
      }
    }

    alternate(qs, reps);

    std::vector<std::vector<HitOut>> answers;

    for (std::size_t i = 0; i < trees.size(); i++) {
      answers.push_back(trees[i].contender == "cuBQL" ? cq[i]->fetchRays() : eb[i]->fetchRays());
    }

    const double tolerance = 1e-6 * diagonal;

    auto same = [&](const HitOut& a, const HitOut& b) {
      if (std::isfinite(a.t) != std::isfinite(b.t)) {
        return false;
      }

      return !std::isfinite(a.t) || std::abs(double(a.t) - double(b.t)) <= 1e-4 * double(a.t) + tolerance;
    };

    // The sample, and every ray any configuration disagrees with the baseline on (up to a bound).
    auto                  sample = sampleOf(nr, g_opt.common.quick ? 500 : 2000, 17);
    std::set<std::size_t> extra;

    for (std::size_t i = 0; i < trees.size(); i++) {
      for (std::size_t s = 0; s < nr && extra.size() < 5000; s++) {
        if (!same(answers[i][s], answers[base][s])) {
          extra.insert(s);
        }
      }
    }

    sample.insert(sample.end(), extra.begin(), extra.end());
    std::vector<std::vector<Crossing>> crossings(sample.size());
    Bench::parallelChunks(
      sample.size(), int(std::thread::hardware_concurrency()), 16, [&](std::size_t b, std::size_t m) {
        for (std::size_t s = b; s < b + m; s++) {
          crossings[s] = bruteRay(triangles, rays[sample[s]], 4.0 * diagonal);
        }
      });

    std::map<std::size_t, std::size_t> slot; // ray -> its place in the sample

    for (std::size_t s = 0; s < sample.size(); s++) {
      slot.emplace(sample[s], s);
    }

    for (std::size_t i = 0; i < trees.size(); i++) {
      const Tree&   t = trees[i];
      Bench::Result r =
        resultOf("gpu-closest-hit", input, nt, set == "coherent" ? 0 : RaySeed, "closest-hit-" + set, nr, "rays");
      r.contender     = t.contender;
      r.configuration = t.configuration;
      r.params        = t.params;
      r.baseline      = t.baseline;
      r.rates.push_back({0, rates(qs[i].ms, nr)});
      r.memoryBytes = info[i].bytes;

      Bench::Check                      brute{"brute-force"};
      std::map<std::size_t, RayVerdict> verdicts;

      for (std::size_t s = 0; s < sample.size(); s++) {
        const RayVerdict v  = judge(crossings[s], answers[i][sample[s]].t, tolerance);
        verdicts[sample[s]] = v;
        brute.checked++;

        if (v != RayVerdict::Exact) {
          brute.mismatches++;

          if (v == RayVerdict::Graze) {
            brute.explained["graze"]++;
          }
          else {
            brute.unexplained++;
          }
        }
      }

      r.checks.push_back(brute);

      if (!t.baseline) {
        Bench::Check vs{trees[base].contender + " " + trees[base].configuration};

        for (std::size_t s = 0; s < nr; s++) {
          vs.checked++;

          if (same(answers[i][s], answers[base][s])) {
            continue;
          }

          vs.mismatches++;

          // A difference is explained when both answers are acceptable against the brute force: a graze.
          const auto it = slot.find(s);

          if (it != slot.end() && judge(crossings[it->second], answers[i][s].t, tolerance) != RayVerdict::Wrong &&
              judge(crossings[it->second], answers[base][s].t, tolerance) != RayVerdict::Wrong) {
            vs.explained["graze"]++;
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

  // The build results, with the checks of the box queries on each tree.
  for (std::size_t i = 0; i < trees.size(); i++) {
    const Tree&   t = trees[i];
    Bench::Result r = resultOf("gpu-build", input, nt, 0, "build", nt, "triangles");
    r.contender     = t.contender;
    r.configuration = t.configuration + (info[i].where == "host" ? " (host build)" : "");
    r.params        = t.params;
    r.baseline      = t.baseline;
    r.builds.push_back({info[i].where == "host" ? 1 : 0, Bench::stats(builds[i].ms)});
    r.rates.push_back({0, rates(builds[i].ms, nt)});
    r.memoryBytes = info[i].bytes;
    r.checks.push_back(buildChecks[i]);
    a_out.push_back(r);
  }
}

void
usage()
{
  std::printf(
    "usage: GPU [--mesh FILE] [--only points|mesh] [--cubql-point-leaves L,...] [--cubql-mesh-leaves L,...] [options]\n"
    "  EBGeometry and cuBQL on the GPU: builds, nearest neighbors, closest points and closest-hit rays\n"
    "  --cubql-point-leaves, --cubql-mesh-leaves  cuBQL's makeLeafThreshold values for the point clouds and\n"
    "                 the mesh (defaults 0,32 and 0,4; other values are for exploring)\n%s",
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

    if (a == "--mesh") {
      g_opt.mesh = next();
    }
    else if (a == "--only") {
      g_opt.only = next();
    }
    else if (a == "--cubql-point-leaves" || a == "--cubql-mesh-leaves") {
      std::vector<int>& leaves = a == "--cubql-point-leaves" ? CuBQLPointLeaves : CuBQLMeshLeaves;
      const std::string list   = next();
      leaves.clear();

      for (std::size_t p = 0; p < list.size();) {
        const std::size_t q = list.find(',', p);
        leaves.push_back(std::stoi(list.substr(p, q == std::string::npos ? std::string::npos : q - p)));
        p = q == std::string::npos ? list.size() : q + 1;
      }
    }
    else {
      usage();
      return a == "--help" || a == "-h" ? 0 : 1;
    }
  }

  std::printf("GPU: %s; float; %d timed repetitions after one warm-up%s\n",
              deviceName().c_str(),
              g_opt.common.reps,
              g_opt.common.quick ? "; quick: small sizes, measures nothing" : "");

  std::vector<Bench::Result> results;

  if (g_opt.only.empty() || g_opt.only == "points") {
    pointClouds(results);
  }

  if (g_opt.only.empty() || g_opt.only == "mesh") {
    mesh(results);
  }

  Bench::report(results, 0);

  if (!g_opt.common.json.empty() && !Bench::write(g_opt.common.json, "GPU", results)) {
    std::fprintf(stderr, "GPU: cannot write %s\n", g_opt.common.json.c_str());
    return 1;
  }

  for (const auto& r : results) {
    if (r.status() == "fail") {
      return 2;
    }
  }

  return 0;
}
