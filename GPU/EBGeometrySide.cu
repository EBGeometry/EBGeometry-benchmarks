// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The EBGeometry side of the GPU benchmark: its point clouds built on the device, and TriMeshSDF, which this
// EBGeometry release builds on the host only, mirrored to the device. Queries run through GPU::transform(), the
// library's own device launch. Release build, no assertions.

#include <EBGeometry.hpp>

#include <cstring>
#include <memory>
#include <optional>

#include "Device.hpp"
#include "Sides.hpp"

namespace EB = EBGeometry;

using T    = float;
using Vec3 = EB::Vec3T<T>;
using Hit  = EB::PointCloud::Hit<T>;

// The defaults, spelled out: a BVH of branching factor 4 with SIMD groups of 4.
constexpr std::size_t K = 4;
constexpr std::size_t W = 4;

using CloudBVH  = EB::PointCloudBVH<T, K, W>;
using CloudGrid = EB::PointCloudHashGrid<T>;
using MeshSDF   = EB::TriMeshSDF<T, K, W>;

static_assert(sizeof(Vec3) == sizeof(Gpu::P3), "Vec3T<float> and P3 must have the same layout");
static_assert(EB::BVH::DefaultBranchingRatio<T>() == K && EB::TriangleSoA::DefaultWidth<T>() == W,
              "K and W are EBGeometry's defaults");

namespace {

// The point BVH's target leaf size: PointCloudBVH::build()'s default.
constexpr std::size_t TargetLeafSize = 16 * W;

// The hash grid's target points per cell: its build's default.
constexpr T TargetPerCell = T(1);

constexpr std::size_t MaxK = 8;

struct KHits
{
  EB::Array<Hit, MaxK> m_hits;
  uint32_t             m_count = 0;
};

template <class Cloud>
struct Nearest
{
  Cloud m_cloud;

  EBGEOMETRY_HOST_DEVICE
  Hit
  operator()(const uint32_t& a_i) const noexcept
  {
    return m_cloud.nearestNeighbor(a_i);
  }
};

template <class Cloud>
struct KNearest
{
  Cloud m_cloud;

  EBGEOMETRY_HOST_DEVICE
  KHits
  operator()(const uint32_t& a_i) const noexcept
  {
    KHits r;
    r.m_count = static_cast<uint32_t>(m_cloud.nearestNeighbors(a_i, MaxK, r.m_hits.data()));
    return r;
  }
};

struct ClosestQuery
{
  MeshSDF m_sdf;

  EBGEOMETRY_HOST_DEVICE
  Gpu::CPOut
  operator()(const Vec3& a_p) const noexcept
  {
    const EB::ClosestPoint<T> c = m_sdf.closestPoint(a_p);
    Gpu::CPOut                r;
    r.dist = c.signedDistance < T(0) ? -c.signedDistance : c.signedDistance;
    r.id   = c.faceId;
    r.p    = Gpu::P3{c.point[0], c.point[1], c.point[2]};
    return r;
  }
};

struct RayQuery
{
  MeshSDF m_sdf;

  EBGEOMETRY_HOST_DEVICE
  Gpu::HitOut
  operator()(const Gpu::Ray6& a_r) const noexcept
  {
    const EB::RayT<T> ray{Vec3(a_r.o.x, a_r.o.y, a_r.o.z), Vec3(a_r.d.x, a_r.d.y, a_r.d.z)};
    const EB::HitT<T> h = EB::firstHit(m_sdf, ray, T(0), EB::Math::Limits<T>::infinity());
    Gpu::HitOut       o;

    if (h.hit()) {
      o.t  = h.m_t;
      o.id = h.m_primitive;
    }
    else {
      o.t  = EB::Math::Limits<T>::infinity();
      o.id = UINT32_MAX;
    }

    return o;
  }
};

// The reader's triangles, with their pseudonormals; face i is triangle i.
std::vector<EB::Triangle<T>> g_triangles;

// TriMeshSDF::build()'s source for the device build: triangle i of an array in device memory.
struct DeviceTriangles
{
  const EB::Triangle<T>* m_triangles;

  EBGEOMETRY_HOST_DEVICE
  EB::Triangle<T>
  operator()(const uint32_t a_i) const noexcept
  {
    return m_triangles[a_i];
  }
};

EB::BVH::Construction
construction(const std::string& a_name)
{
  using C = EB::BVH::Construction;

  if (a_name == "SAH") {
    return C::SAH;
  }
  if (a_name == "MidpointSplit") {
    return C::MidpointSplit;
  }
  if (a_name == "CentroidSplit") {
    return C::CentroidSplit;
  }
  if (a_name == "ClusterSAH") {
    return C::ClusterSAH;
  }
  if (a_name == "Morton") {
    return C::Morton;
  }
  if (a_name == "Nested") {
    return C::Nested;
  }
  if (a_name == "Hilbert") {
    return C::Hilbert;
  }

  std::fprintf(stderr, "GPU: unknown BVH::Construction %s\n", a_name.c_str());
  std::exit(1);
}

} // namespace

namespace Gpu {

DeviceArray::~DeviceArray()
{
  this->release();
}

void
DeviceArray::allocate(const std::size_t a_bytes)
{
  this->release();
  bytes = a_bytes;

  if (bytes) {
    GPU_CHECK(cudaMalloc(&p, bytes));
  }
}

void
DeviceArray::release()
{
  if (p) {
    cudaFree(p);
  }

  p     = nullptr;
  bytes = 0;
}

void
DeviceArray::upload(const void* a_host, const std::size_t a_bytes)
{
  this->allocate(a_bytes);

  if (a_bytes) {
    GPU_CHECK(cudaMemcpy(p, a_host, a_bytes, cudaMemcpyHostToDevice));
  }
}

void
DeviceArray::download(void* a_host, const std::size_t a_bytes) const
{
  if (a_bytes) {
    GPU_CHECK(cudaMemcpy(a_host, p, a_bytes, cudaMemcpyDeviceToHost));
  }
}

std::string
deviceName()
{
  cudaDeviceProp prop;
  GPU_CHECK(cudaGetDeviceProperties(&prop, 0));
  int runtime = 0;
  int driver  = 0;
  GPU_CHECK(cudaRuntimeGetVersion(&runtime));
  GPU_CHECK(cudaDriverGetVersion(&driver));
  return std::string(prop.name) + " (sm_" + std::to_string(prop.major) + std::to_string(prop.minor) +
         "), CUDA runtime " + std::to_string(runtime / 1000) + "." + std::to_string((runtime % 1000) / 10) +
         ", driver API " + std::to_string(driver / 1000) + "." + std::to_string((driver % 1000) / 10);
}

namespace EBG {

std::vector<Tri9>
readMesh(const std::string& a_file)
{
  g_triangles = EB::Parser::readIntoTriangles<T>(a_file);

  std::vector<Tri9> out;
  out.reserve(g_triangles.size());

  for (std::size_t i = 0; i < g_triangles.size(); i++) {
    g_triangles[i].setFaceId(static_cast<uint32_t>(i));
    const auto& v = g_triangles[i].getVertexPositions();
    out.push_back(Tri9{P3{v[0][0], v[0][1], v[0][2]}, P3{v[1][0], v[1][1], v[1][2]}, P3{v[2][0], v[2][1], v[2][2]}});
  }

  return out;
}

std::vector<uint32_t>
hilbertOrder(const std::vector<P3>& a_points)
{
  std::vector<Vec3> p(a_points.size());

  for (std::size_t i = 0; i < p.size(); i++) {
    p[i] = Vec3(a_points[i].x, a_points[i].y, a_points[i].z);
  }

  return EB::SFC::order<EB::SFC::Hilbert>(p);
}

// ---------------------------------------------------------------------------------------------
// Points
// ---------------------------------------------------------------------------------------------

struct Points::Impl
{
  const Vec3*                  points;
  uint32_t                     n;
  EB::PointCloud::FromArray<T> source;
  std::unique_ptr<EB::Pool>    pool;
  std::optional<CloudBVH>      bvh;
  std::optional<CloudGrid>     grid;
  std::string                  structure;
  DeviceArray                  identity;
  DeviceArray                  out;
};

Points::Points(const P3* a_devicePoints, const uint32_t a_n) : m(new Impl)
{
  m->points = reinterpret_cast<const Vec3*>(a_devicePoints);
  m->n      = a_n;
  m->source = EB::PointCloud::FromArray<T>{m->points};

  std::vector<uint32_t> id(a_n);

  for (uint32_t i = 0; i < a_n; i++) {
    id[i] = i;
  }

  upload(m->identity, id);
}

Points::~Points()
{
  this->release();
  delete m;
}

void
Points::release()
{
  m->bvh.reset();
  m->grid.reset();
  m->pool.reset();
  m->structure.clear();
}

BuildInfo
Points::build(const std::string& a_structure)
{
  const bool rebuild = a_structure.find("-rebuild") != std::string::npos;
  const bool isBVH   = a_structure.rfind("PointCloudBVH", 0) == 0;

  // A rebuild in place needs a structure built with room for the points first, untimed.
  if (rebuild && m->structure != a_structure) {
    this->release();
    m->pool = std::make_unique<EB::Pool>(EB::GPU::memoryResource());

    if (isBVH) {
      m->bvh.emplace(CloudBVH::build(*m->pool, m->source, m->n, TargetLeafSize, m->n));
    }
    else {
      m->grid.emplace(CloudGrid::build(*m->pool, m->source, m->n, TargetPerCell, m->n));
    }

    m->pool->freeze();
  }

  Timer timer;

  if (rebuild) {
    timer.start();

    if (isBVH) {
      m->bvh->rebuild(m->source, m->n);
    }
    else {
      m->grid->rebuild(m->source, m->n);
    }
  }
  else {
    this->release();
    timer.start();

    // A fresh pool and a build into it, as a one-off build does.
    m->pool = std::make_unique<EB::Pool>(EB::GPU::memoryResource());

    if (isBVH) {
      m->bvh.emplace(CloudBVH::build(*m->pool, m->source, m->n, TargetLeafSize));
    }
    else {
      m->grid.emplace(CloudGrid::build(*m->pool, m->source, m->n, TargetPerCell));
    }
  }

  BuildInfo info;
  info.ms      = timer.stop();
  m->structure = a_structure;

  if (!m->pool->isFrozen()) {
    m->pool->freeze();
  }

  // The pool: the tree or the grid, and the cloud's own copy of the positions.
  info.bytes = m->pool->usedBytes();
  return info;
}

double
Points::neighbors(const uint32_t* a_deviceOrder, const int a_k)
{
  const EB::PODSpan<const uint32_t> in{m->identity.as<const uint32_t>(), m->n};
  const EB::PODSpan<const uint32_t> order{a_deviceOrder, m->n};
  const std::size_t                 bytes = std::size_t(m->n) * (a_k == 1 ? sizeof(Hit) : sizeof(KHits));

  if (m->out.bytes != bytes) {
    m->out.allocate(bytes);
  }

  Timer timer;

  auto run = [&](auto a_cloud) {
    using C = decltype(a_cloud);

    timer.start();

    if (a_k == 1) {
      EB::GPU::transform(Nearest<C>{a_cloud}, in, EB::PODSpan<Hit>{m->out.as<Hit>(), m->n}, order);
    }
    else {
      EB::GPU::transform(KNearest<C>{a_cloud}, in, EB::PODSpan<KHits>{m->out.as<KHits>(), m->n}, order);
    }
  };

  if (m->bvh) {
    run(m->bvh->rebasedView(*m->pool));
  }
  else {
    run(m->grid->rebasedView(*m->pool));
  }

  return timer.stop();
}

std::vector<NbOut>
Points::fetch(const int a_k) const
{
  std::vector<NbOut> out;
  out.reserve(std::size_t(m->n) * std::size_t(a_k));

  if (a_k == 1) {
    for (const Hit& h : download<Hit>(m->out, m->n)) {
      out.push_back(NbOut{h.valid() ? h.distanceSquared : INFINITY, h.valid() ? h.index : UINT32_MAX});
    }
  }
  else {
    for (const KHits& r : download<KHits>(m->out, m->n)) {
      for (std::size_t j = 0; j < std::size_t(a_k); j++) {
        const bool ok = j < r.m_count && r.m_hits[j].valid();
        out.push_back(NbOut{ok ? r.m_hits[j].distanceSquared : INFINITY, ok ? r.m_hits[j].index : UINT32_MAX});
      }
    }
  }

  return out;
}

// ---------------------------------------------------------------------------------------------
// Mesh
// ---------------------------------------------------------------------------------------------

struct Mesh::Impl
{
  std::unique_ptr<EB::Pool> hostPool;
  std::unique_ptr<EB::Pool> devicePool;
  std::optional<MeshSDF>    sdf; // in the host pool, or in the device pool for the device build
  DeviceArray               triangles; // g_triangles on the device, for the device build
  DeviceArray               closest;
  DeviceArray               hits;
  uint32_t                  queries = 0;
  uint32_t                  rays    = 0;
};

Mesh::Mesh() : m(new Impl)
{
  if (g_triangles.empty()) {
    std::fprintf(stderr, "GPU: EBG::readMesh() first\n");
    std::exit(1);
  }
}

Mesh::~Mesh()
{
  this->release();
  delete m;
}

void
Mesh::release()
{
  m->sdf.reset();
  m->devicePool.reset();
  m->hostPool.reset();
}

BuildInfo
Mesh::build(const std::string& a_construction, const int a_maxLeafGroups)
{
  this->release();

  // TriMeshSDF::build() where the pool is: a Morton tree built on the device, from the triangles already there (as
  // cuBQL's builds start from them).
  if (a_construction == "Device") {
    if (m->triangles.as<EB::Triangle<T>>() == nullptr) {
      upload(m->triangles, g_triangles);
    }

    Timer timer;
    timer.start();
    m->devicePool = std::make_unique<EB::Pool>(EB::GPU::memoryResource());
    m->sdf.emplace(MeshSDF::build(*m->devicePool,
                                  DeviceTriangles{m->triangles.as<EB::Triangle<T>>()},
                                  static_cast<uint32_t>(g_triangles.size()),
                                  std::size_t(a_maxLeafGroups)));
    m->devicePool->freeze();

    BuildInfo info;
    info.ms    = timer.stop();
    info.bytes = m->devicePool->usedBytes();
    return info;
  }

  const EB::BVH::Construction method = construction(a_construction);

  // The build on the host, then the copy of the pool to the device: what it takes to query the mesh there.
  Timer timer;
  timer.start();
  m->hostPool = std::make_unique<EB::Pool>(EB::hostMemoryResource());
  m->sdf.emplace(g_triangles, *m->hostPool, method, std::size_t(a_maxLeafGroups));
  m->hostPool->freeze();
  m->devicePool = std::make_unique<EB::Pool>(EB::Pool::mirror(*m->hostPool, EB::GPU::memoryResource()));

  BuildInfo info;
  info.ms    = timer.stop();
  info.where = "host";
  info.bytes = m->hostPool->usedBytes(); // the tree and the triangles (SoA groups, with face ids)
  return info;
}

double
Mesh::closest(const P3* a_deviceQueries, const uint32_t a_n)
{
  if (m->queries != a_n) {
    m->closest.allocate(std::size_t(a_n) * sizeof(CPOut));
    m->queries = a_n;
  }

  const ClosestQuery q{m->sdf->rebasedView(*m->devicePool)};
  Timer              timer;
  timer.start();
  EB::GPU::transform(q,
                     EB::PODSpan<const Vec3>{reinterpret_cast<const Vec3*>(a_deviceQueries), a_n},
                     EB::PODSpan<CPOut>{m->closest.as<CPOut>(), a_n});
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

  const RayQuery q{m->sdf->rebasedView(*m->devicePool)};
  Timer          timer;
  timer.start();
  EB::GPU::transform(q, EB::PODSpan<const Ray6>{a_deviceRays, a_n}, EB::PODSpan<HitOut>{m->hits.as<HitOut>(), a_n});
  return timer.stop();
}

std::vector<HitOut>
Mesh::fetchRays() const
{
  return download<HitOut>(m->hits, m->rays);
}

} // namespace EBG
} // namespace Gpu
