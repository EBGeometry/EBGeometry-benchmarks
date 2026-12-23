// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The cuBQL side of the GPU benchmark. cuBQL is used header-only: its builders are compiled here
// (CUBQL_GPU_BUILDER_IMPLEMENTATION), with this file's flags.
//
// Two queries are written here from cuBQL's documented building blocks, following its own samples, because cuBQL has
// no ready-made function for them:
//   - the k nearest *other* points for k > 1: the per-point lambda of queries/pointData/knn.h's findKNN(), with the
//     query point skipped (findKNN() has no exclusion; for k = 1, cuBQL's own findClosest_exludeID() is used);
//   - the closest hit of a ray on a triangle mesh: shrinkingRayQuery::forEachPrim() with RayTriangleIntersection
//     (queries/triangleData/lineOfSight.h is an any-hit query).
// The maintainers of cuBQL are welcome to correct how either is written.

#define CUBQL_GPU_BUILDER_IMPLEMENTATION 1

// The BVH types first: the builders' headers use them without including them.
#include "cuBQL/bvh.h"

#include "cuBQL/builder/cuda.h"
#include "cuBQL/builder/cuda/radix.h"
#include "cuBQL/builder/cuda/rebinMortonBuilder.h"
#include "cuBQL/builder/cuda/wide_gpu_builder.h"
#include "cuBQL/queries/pointData/findClosest.h"
#include "cuBQL/queries/pointData/knn.h"
#include "cuBQL/queries/triangleData/closestPointOnAnyTriangle.h"
#include "cuBQL/queries/triangleData/math/rayTriangleIntersections.h"
#include "cuBQL/traversal/rayQueries.h"

#include <cstring>

#include "Device.hpp"
#include "Sides.hpp"

using cuBQL::box3f;
using cuBQL::bvh3f;
using cuBQL::vec3f;
using Wide8 = cuBQL::WideBVH<float, 3, 8>;

static_assert(sizeof(vec3f) == sizeof(Gpu::P3), "cuBQL's vec3f and P3 must have the same layout");
static_assert(sizeof(cuBQL::Triangle) == sizeof(Gpu::Tri9), "cuBQL's Triangle and Tri9 must have the same layout");

namespace {

using namespace Gpu;

__global__ void
pointBoxes(box3f* a_boxes, const vec3f* a_points, const uint32_t a_n)
{
  const uint32_t i = threadIdx.x + blockIdx.x * blockDim.x;

  if (i < a_n) {
    a_boxes[i] = box3f().including(a_points[i]);
  }
}

__global__ void
triangleBoxes(box3f* a_boxes, const cuBQL::Triangle* a_triangles, const uint32_t a_n)
{
  const uint32_t i = threadIdx.x + blockIdx.x * blockDim.x;

  if (i < a_n) {
    a_boxes[i] = a_triangles[i].bounds();
  }
}

// k = 1: the nearest other point, with cuBQL's own exclusion of the query point.
template <class BVH>
__global__ void
nearestOther(BVH a_bvh, const vec3f* a_points, const uint32_t* a_order, const uint32_t a_n, NbOut* a_out)
{
  const uint32_t t = threadIdx.x + blockIdx.x * blockDim.x;

  if (t >= a_n) {
    return;
  }

  const uint32_t i = a_order[t];
  const vec3f    q = a_points[i];
  int            id;

  if constexpr (std::is_same_v<BVH, bvh3f>) {
    id = cuBQL::points::findClosest_exludeID(int(i), a_bvh, a_points, q);
  }
  else {
    id = cuBQL::points::findClosest_withBlackList([i](int p) { return p == int(i); }, a_bvh, a_points, q);
  }

  NbOut r;
  r.id = id < 0 ? UINT32_MAX : uint32_t(id);

  if (id < 0) {
    r.d2 = CUBQL_INF;
  }
  else {
    const vec3f d = a_points[id] - q;
    r.d2          = dot(d, d);
  }

  a_out[i] = r;
}

// k > 1: findKNN()'s per-point lambda (queries/pointData/knn.h), with the query point skipped.
template <int K>
__global__ void
kNearestOther(bvh3f a_bvh, const vec3f* a_points, const uint32_t* a_order, const uint32_t a_n, NbOut* a_out)
{
  const uint32_t t = threadIdx.x + blockIdx.x * blockDim.x;

  if (t >= a_n) {
    return;
  }

  const uint32_t        i = a_order[t];
  const vec3f           q = a_points[i];
  cuBQL::knn::Candidate candidates[K];
  cuBQL::knn::Result    result = {0, CUBQL_INF};

  auto perPrim = [&](int a_point) -> float {
    if (a_point == int(i)) {
      return result.sqrDistMax;
    }

    const float                 d2 = cuBQL::fSqrDistance_rd(a_points[a_point], q);
    const cuBQL::knn::Candidate c  = {a_point, d2};
    cuBQL::knn::insert_linear(candidates, K, c, result);
    return result.sqrDistMax;
  };

  cuBQL::shrinkingRadiusQuery::forEachPrim(perPrim, a_bvh, q, CUBQL_INF);

  for (int k = 0; k < K; k++) {
    NbOut r{CUBQL_INF, UINT32_MAX};

    if (k < result.numFound) {
      r.id = uint32_t(candidates[k].primID);
      r.d2 = candidates[k].sqrDist;
    }

    a_out[std::size_t(i) * K + k] = r;
  }
}

__global__ void
closestOnMesh(bvh3f a_bvh, const cuBQL::Triangle* a_triangles, const vec3f* a_queries, const uint32_t a_n, CPOut* a_out)
{
  const uint32_t i = threadIdx.x + blockIdx.x * blockDim.x;

  if (i >= a_n) {
    return;
  }

  cuBQL::triangles::CPAT cpat;
  cpat.runQuery(a_triangles, a_bvh, a_queries[i]);

  CPOut r;
  r.dist   = sqrtf(cpat.sqrDist);
  r.id     = cpat.triangleIdx < 0 ? UINT32_MAX : uint32_t(cpat.triangleIdx);
  r.p      = P3{cpat.P.x, cpat.P.y, cpat.P.z};
  a_out[i] = r;
}

// The closest hit over [0, inf): the traversal shrinks the ray's tMax (it takes the ray by reference), and
// RayTriangleIntersection::compute() accepts only crossings inside [tMin, tMax], so each hit is closer than the last.
__global__ void
closestHit(bvh3f a_bvh, const cuBQL::Triangle* a_triangles, const Ray6* a_rays, const uint32_t a_n, HitOut* a_out)
{
  const uint32_t i = threadIdx.x + blockIdx.x * blockDim.x;

  if (i >= a_n) {
    return;
  }

  const Ray6   r6 = a_rays[i];
  cuBQL::ray3f ray(vec3f(r6.o.x, r6.o.y, r6.o.z), vec3f(r6.d.x, r6.d.y, r6.d.z), 0.f, CUBQL_INF);
  int          hit = -1;

  auto perPrim = [&](uint32_t a_triangle) -> float {
    cuBQL::RayTriangleIntersection isec;

    if (isec.compute(ray, a_triangles[a_triangle])) {
      hit = int(a_triangle);
      return isec.t;
    }

    return ray.tMax;
  };

  cuBQL::shrinkingRayQuery::forEachPrim(perPrim, a_bvh, ray);

  HitOut h;
  h.id     = hit < 0 ? UINT32_MAX : uint32_t(hit);
  h.t      = hit < 0 ? CUBQL_INF : ray.tMax;
  a_out[i] = h;
}

// A binary BVH with the named builder. a_leaf is BuildConfig's makeLeafThreshold (0: the builder decides).
void
buildBinary(bvh3f& a_bvh, const box3f* a_boxes, const uint32_t a_n, const std::string& a_builder, const int a_leaf)
{
  cuBQL::BuildConfig config(a_leaf);

  if (a_builder == "spatial-median") {
    cuBQL::gpuBuilder(a_bvh, a_boxes, a_n, config);
  }
  else if (a_builder == "sah") {
    cuBQL::gpuBuilder(a_bvh, a_boxes, a_n, config.enableSAH());
  }
  else if (a_builder == "elh") {
    cuBQL::gpuBuilder(a_bvh, a_boxes, a_n, config.enableELH());
  }
  else if (a_builder == "radix") {
    cuBQL::cuda::radixBuilder(a_bvh, a_boxes, a_n, config);
  }
  else if (a_builder == "rebin-morton") {
    cuBQL::cuda::rebinRadixBuilder(a_bvh, a_boxes, a_n, config);
  }
  else {
    std::fprintf(stderr, "GPU: unknown cuBQL builder %s\n", a_builder.c_str());
    std::exit(1);
  }
}

} // namespace

namespace Gpu {
namespace CuBQL {

// ---------------------------------------------------------------------------------------------
// Points
// ---------------------------------------------------------------------------------------------

struct Points::Impl
{
  const vec3f* points;
  uint32_t     n;
  DeviceArray  boxes;
  bvh3f        bvh{};
  Wide8        wide{};
  bool         isWide = false;
  bool         built  = false;
  DeviceArray  out;
};

Points::Points(const P3* a_devicePoints, const uint32_t a_n) : m(new Impl)
{
  m->points = reinterpret_cast<const vec3f*>(a_devicePoints);
  m->n      = a_n;
  m->boxes.allocate(std::size_t(a_n) * sizeof(box3f)); // the caller's array of boxes: allocated once, untimed
}

Points::~Points()
{
  this->release();
  delete m;
}

void
Points::release()
{
  if (!m->built) {
    return;
  }

  if (m->isWide) {
    cuBQL::cuda::free(m->wide);
  }
  else {
    cuBQL::cuda::free(m->bvh);
  }

  m->built = false;
}

BuildInfo
Points::build(const std::string& a_builder, const int a_leaf)
{
  this->release();
  m->isWide = a_builder == "wide8";

  Timer timer;
  timer.start();
  pointBoxes<<<blocksFor(m->n), BlockSize>>>(m->boxes.as<box3f>(), m->points, m->n);

  if (m->isWide) {
    cuBQL::gpuBuilder(m->wide, m->boxes.as<box3f>(), m->n, cuBQL::BuildConfig(a_leaf));
  }
  else {
    buildBinary(m->bvh, m->boxes.as<box3f>(), m->n, a_builder, a_leaf);
  }

  BuildInfo info;
  info.ms  = timer.stop();
  m->built = true;

  // The nodes and the primitive indices; the points themselves stay the caller's.
  info.bytes = m->isWide ? std::size_t(m->wide.numNodes) * sizeof(Wide8::Node) + std::size_t(m->wide.numPrims) * 4
                         : std::size_t(m->bvh.numNodes) * sizeof(bvh3f::Node) + std::size_t(m->bvh.numPrims) * 4;
  return info;
}

double
Points::neighbors(const uint32_t* a_deviceOrder, const int a_k)
{
  const std::size_t bytes = std::size_t(m->n) * std::size_t(a_k) * sizeof(NbOut);

  if (m->out.bytes != bytes) {
    m->out.allocate(bytes);
  }

  Timer timer;
  timer.start();

  if (a_k == 1 && m->isWide) {
    nearestOther<<<blocksFor(m->n), BlockSize>>>(m->wide, m->points, a_deviceOrder, m->n, m->out.as<NbOut>());
  }
  else if (a_k == 1) {
    nearestOther<<<blocksFor(m->n), BlockSize>>>(m->bvh, m->points, a_deviceOrder, m->n, m->out.as<NbOut>());
  }
  else if (a_k == 8 && !m->isWide) {
    kNearestOther<8><<<blocksFor(m->n), BlockSize>>>(m->bvh, m->points, a_deviceOrder, m->n, m->out.as<NbOut>());
  }
  else {
    std::fprintf(stderr, "GPU: cuBQL k=%d is not run on an 8-wide BVH (findKNN takes a binary BVH)\n", a_k);
    std::exit(1);
  }

  GPU_CHECK(cudaGetLastError());
  return timer.stop();
}

std::vector<NbOut>
Points::fetch(const int a_k) const
{
  return download<NbOut>(m->out, std::size_t(m->n) * std::size_t(a_k));
}

// ---------------------------------------------------------------------------------------------
// Mesh
// ---------------------------------------------------------------------------------------------

struct Mesh::Impl
{
  const cuBQL::Triangle* triangles;
  uint32_t               n;
  DeviceArray            boxes;
  bvh3f                  bvh{};
  bool                   built = false;
  DeviceArray            closest;
  DeviceArray            hits;
  uint32_t               queries = 0;
  uint32_t               rays    = 0;
};

Mesh::Mesh(const Tri9* a_deviceTriangles, const uint32_t a_n) : m(new Impl)
{
  m->triangles = reinterpret_cast<const cuBQL::Triangle*>(a_deviceTriangles);
  m->n         = a_n;
  m->boxes.allocate(std::size_t(a_n) * sizeof(box3f));
}

Mesh::~Mesh()
{
  this->release();
  delete m;
}

void
Mesh::release()
{
  if (m->built) {
    cuBQL::cuda::free(m->bvh);
  }

  m->built = false;
}

BuildInfo
Mesh::build(const std::string& a_builder, const int a_leaf)
{
  this->release();

  Timer timer;
  timer.start();
  triangleBoxes<<<blocksFor(m->n), BlockSize>>>(m->boxes.as<box3f>(), m->triangles, m->n);
  buildBinary(m->bvh, m->boxes.as<box3f>(), m->n, a_builder, a_leaf);

  BuildInfo info;
  info.ms  = timer.stop();
  m->built = true;

  // The nodes and the primitive indices, and the triangles the queries read (which the caller keeps).
  info.bytes = std::size_t(m->bvh.numNodes) * sizeof(bvh3f::Node) + std::size_t(m->bvh.numPrims) * 4 +
               std::size_t(m->n) * sizeof(cuBQL::Triangle);
  return info;
}

double
Mesh::closest(const P3* a_deviceQueries, const uint32_t a_n)
{
  if (m->queries != a_n) {
    m->closest.allocate(std::size_t(a_n) * sizeof(CPOut));
    m->queries = a_n;
  }

  Timer timer;
  timer.start();
  closestOnMesh<<<blocksFor(a_n), BlockSize>>>(
    m->bvh, m->triangles, reinterpret_cast<const vec3f*>(a_deviceQueries), a_n, m->closest.as<CPOut>());
  GPU_CHECK(cudaGetLastError());
  return timer.stop();
}

std::vector<CPOut>
Mesh::fetchClosest() const
{
  return download<CPOut>(m->closest, m->queries);
}

double
Mesh::rays(const Ray6* a_deviceRays, const uint32_t a_n)
{
  if (m->rays != a_n) {
    m->hits.allocate(std::size_t(a_n) * sizeof(HitOut));
    m->rays = a_n;
  }

  Timer timer;
  timer.start();
  closestHit<<<blocksFor(a_n), BlockSize>>>(m->bvh, m->triangles, a_deviceRays, a_n, m->hits.as<HitOut>());
  GPU_CHECK(cudaGetLastError());
  return timer.stop();
}

std::vector<HitOut>
Mesh::fetchRays() const
{
  return download<HitOut>(m->hits, m->rays);
}

} // namespace CuBQL
} // namespace Gpu
