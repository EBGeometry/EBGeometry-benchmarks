// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The EBGeometry side of the ArborX benchmark. Compiled by the C++ compiler for the CPU program (structures built on
// the host, one thread; queries on the calling thread or through Bench::parallelChunks) and by nvcc for the GPU
// program (point structures built where the pool is, on the device; queries through GPU::transform(), the library's
// own launch). The defaults spelled out: K = 4, W = 4. Release build, no assertions.

#include <EBGeometry.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>

#include "../Common/Bench.hpp"
#include "Sides.hpp"

#ifdef __CUDACC__
#include <cuda_runtime.h>
#define KX_CHECK(x)                                                                                         \
  do {                                                                                                      \
    const cudaError_t e_ = (x);                                                                             \
    if (e_ != cudaSuccess) {                                                                                \
      std::fprintf(stderr, "CUDA error %s at %s:%d: %s\n", #x, __FILE__, __LINE__, cudaGetErrorString(e_)); \
      std::exit(3);                                                                                         \
    }                                                                                                       \
  } while (0)
#endif

namespace EB = EBGeometry;

namespace {

using namespace Kx;

constexpr std::size_t K              = 4;
constexpr std::size_t W              = 4;
constexpr std::size_t TargetLeafSize = 16 * W; // PointCloudBVH::build()'s default
constexpr std::size_t MaxLeafGroups  = 4;      // readIntoTriMeshSDF's default

template <class T>
using PHit = EB::PointCloud::Hit<T>;

template <class T>
struct KHits
{
  EB::Array<PHit<T>, MaxK> hits;
  uint32_t                 count = 0;
};

template <class Cloud, class T>
struct Nearest1
{
  Cloud cloud;
  EBGEOMETRY_HOST_DEVICE
  PHit<T>
  operator()(const uint32_t& a_i) const noexcept
  {
    return cloud.nearestNeighbor(a_i);
  }
};

template <class Cloud, class T>
struct NearestK
{
  Cloud cloud;
  EBGEOMETRY_HOST_DEVICE
  KHits<T>
  operator()(const uint32_t& a_i) const noexcept
  {
    KHits<T> r;
    r.count = static_cast<uint32_t>(cloud.nearestNeighbors(a_i, MaxK, r.hits.data()));
    return r;
  }
};

template <class Cloud, class T>
struct Within
{
  Cloud cloud;
  T     radius;
  EBGEOMETRY_HOST_DEVICE
  Ball
  operator()(const uint32_t& a_i) const noexcept
  {
    Ball b{0, 0, 0};
    cloud.forEachWithin(a_i, radius, [&b](const PHit<T>& h) {
      b.count++;
      b.idSum += h.index;
    });
    return b;
  }
};

template <class T>
struct Ray6
{
  T o[3], d[3];
};

template <class T>
struct HitOut
{
  T        t;
  uint32_t id;
};

template <class SDF, class T>
struct Trace
{
  SDF sdf;
  EBGEOMETRY_HOST_DEVICE
  HitOut<T>
  operator()(const Ray6<T>& a_r) const noexcept
  {
    using Vec3 = EB::Vec3T<T>;
    const EB::RayT<T> ray{Vec3(a_r.o[0], a_r.o[1], a_r.o[2]), Vec3(a_r.d[0], a_r.d[1], a_r.d[2])};
    const EB::HitT<T> h = EB::firstHit(sdf, ray, T(0), EB::Math::Limits<T>::infinity());
    return h.hit() ? HitOut<T>{h.m_t, h.m_primitive} : HitOut<T>{EB::Math::Limits<T>::infinity(), UINT32_MAX};
  }
};

// ---------------------------------------------------------------------------------------------
// Where the work runs
// ---------------------------------------------------------------------------------------------

#ifdef __CUDACC__
template <class V>
struct Buffer
{
  V*          p = nullptr;
  std::size_t n = 0;

  Buffer() = default;
  explicit Buffer(const std::size_t a_n)
  {
    resize(a_n);
  }
  Buffer(const Buffer&) = delete;
  Buffer&
  operator=(const Buffer&) = delete;
  ~Buffer()
  {
    if (p) {
      cudaFree(p);
    }
  }
  void
  resize(const std::size_t a_n)
  {
    if (p) {
      cudaFree(p);
    }
    p = nullptr;
    n = a_n;
    if (n) {
      KX_CHECK(cudaMalloc(&p, n * sizeof(V)));
    }
  }
  void
  upload(const V* a_v, const std::size_t a_n)
  {
    resize(a_n);
    if (n) {
      KX_CHECK(cudaMemcpy(p, a_v, n * sizeof(V), cudaMemcpyHostToDevice));
    }
  }
  std::vector<V>
  get() const
  {
    std::vector<V> v(n);
    if (n) {
      KX_CHECK(cudaMemcpy(v.data(), p, n * sizeof(V), cudaMemcpyDeviceToHost));
    }
    return v;
  }
  V*
  data()
  {
    return p;
  }
};

class Timer
{
public:
  Timer()
  {
    KX_CHECK(cudaEventCreate(&m_a));
    KX_CHECK(cudaEventCreate(&m_b));
  }
  ~Timer()
  {
    cudaEventDestroy(m_a);
    cudaEventDestroy(m_b);
  }
  void
  start()
  {
    KX_CHECK(cudaDeviceSynchronize());
    KX_CHECK(cudaEventRecord(m_a));
  }
  double
  stop()
  {
    KX_CHECK(cudaEventRecord(m_b));
    KX_CHECK(cudaEventSynchronize(m_b));
    KX_CHECK(cudaDeviceSynchronize());
    float ms = 0.f;
    KX_CHECK(cudaEventElapsedTime(&ms, m_a, m_b));
    return double(ms);
  }

private:
  cudaEvent_t m_a, m_b;
};

std::unique_ptr<EB::Pool>
newPool()
{
  return std::make_unique<EB::Pool>(EB::GPU::memoryResource());
}

// out[o] = f(in[o]) for o in the order, on the device.
template <class F, class In, class Out>
void
run(const int, const F& a_f, Buffer<In>& a_in, Buffer<Out>& a_out, Buffer<uint32_t>* a_order)
{
  const EB::PODSpan<const In> in{a_in.p, uint32_t(a_in.n)};
  const EB::PODSpan<Out>      out{a_out.p, uint32_t(a_out.n)};

  if (a_order) {
    EB::GPU::transform(a_f, in, out, EB::PODSpan<const uint32_t>{a_order->p, uint32_t(a_order->n)});
  }
  else {
    EB::GPU::transform(a_f, in, out);
  }
}
#else
// The host's arrays.
template <class V>
struct Buffer
{
  std::vector<V> v;

  Buffer() = default;
  explicit Buffer(const std::size_t a_n) : v(a_n)
  {}
  void
  resize(const std::size_t a_n)
  {
    v.assign(a_n, V{});
  }
  void
  upload(const V* a_v, const std::size_t a_n)
  {
    v.assign(a_v, a_v + a_n);
  }
  std::vector<V>
  get() const
  {
    return v;
  }
  V*
  data()
  {
    return v.data();
  }
};

class Timer
{
public:
  void
  start()
  {
    m_t0 = Bench::now();
  }
  double
  stop()
  {
    return (Bench::now() - m_t0) * 1.0e3;
  }

private:
  double m_t0 = 0.0;
};

std::unique_ptr<EB::Pool>
newPool()
{
  return std::make_unique<EB::Pool>(EB::hostMemoryResource());
}

constexpr std::size_t PointChunk = 256;  // NearestNeighbor's chunks of the multi-threaded runs
constexpr std::size_t RayChunk   = 1024; // RayTracing's

// out[o] = f(in[o]) for o in the order: on the calling thread, or through the suite's thread harness.
template <class F, class In, class Out>
void
run(const int a_threads, const F& a_f, Buffer<In>& a_in, Buffer<Out>& a_out, Buffer<uint32_t>* a_order)
{
  const In*         in    = a_in.v.data();
  Out*              out   = a_out.v.data();
  const uint32_t*   order = a_order ? a_order->v.data() : nullptr;
  const std::size_t chunk = a_order ? PointChunk : RayChunk;

  Bench::parallelChunks(a_in.v.size(), a_threads, chunk, [&](const std::size_t b, const std::size_t m) {
    for (std::size_t j = b; j < b + m; j++) {
      const std::size_t o = order ? order[j] : j;
      out[o]              = a_f(in[o]);
    }
  });
}
#endif

// ---------------------------------------------------------------------------------------------
// Points
// ---------------------------------------------------------------------------------------------

template <class T>
class Points final : public PointSolver
{
public:
  using Vec3 = EB::Vec3T<T>;
  using BVH  = EB::PointCloudBVH<T, K, W>;
  using Grid = EB::PointCloudHashGrid<T>;

  Points(const PointsIn<T>& a_in, const std::string& a_config) : m_config(a_config), m_n(a_in.n), m_radius(a_in.radius)
  {
    m_pos.resize(m_n);

    for (uint32_t i = 0; i < m_n; i++) {
      m_pos[i] = Vec3(a_in.xyz[3 * i], a_in.xyz[3 * i + 1], a_in.xyz[3 * i + 2]);
    }

    std::vector<uint32_t> id(m_n);

    for (uint32_t i = 0; i < m_n; i++) {
      id[i] = i;
    }

    m_id.upload(id.data(), m_n);
    m_order.upload(a_in.order, m_n);
#ifdef __CUDACC__
    m_dpos.upload(m_pos.data(), m_n);
#endif
  }

  double
  build(int) override
  {
    // The previous structure is released first, untimed; the build into a fresh pool is timed.
    m_bvh.reset();
    m_grid.reset();
    m_pool.reset();
    Timer timer;
    timer.start();
    m_pool = newPool();
#ifdef __CUDACC__
    const EB::PointCloud::FromArray<T> source{m_dpos.p};

    if (m_config == "PointCloudBVH") {
      m_bvh.emplace(BVH::build(*m_pool, source, m_n, TargetLeafSize));
    }
    else if (m_config == "PointCloudHashGrid") {
      m_grid.emplace(Grid::build(*m_pool, source, m_n, T(1)));
    }
    else {
      m_grid.emplace(Grid::build(*m_pool, source, m_n, typename Grid::CellSize{m_radius}));
    }
#else
    if (m_config == "PointCloudBVH") {
      m_bvh.emplace(BVH::build(*m_pool, m_pos, TargetLeafSize));
    }
    else if (m_config == "PointCloudHashGrid") {
      m_grid.emplace(Grid::build(*m_pool, m_pos, T(1)));
    }
    else {
      m_grid.emplace(Grid::build(*m_pool, m_pos, typename Grid::CellSize{m_radius}));
    }
#endif
    m_pool->freeze();
    return timer.stop();
  }

  double
  nearest(const int a_threads, const int a_k) override
  {
    Timer timer;
    auto  go = [&](auto a_cloud) {
      using C = decltype(a_cloud);

      if (a_k == 1) {
        m_out1.resize(m_n);
        timer.start();
        run(a_threads, Nearest1<C, T>{a_cloud}, m_id, m_out1, &m_order);
      }
      else {
        m_outK.resize(m_n);
        timer.start();
        run(a_threads, NearestK<C, T>{a_cloud}, m_id, m_outK, &m_order);
      }

      return timer.stop();
    };

    return m_bvh ? go(m_bvh->rebasedView(*m_pool)) : go(m_grid->rebasedView(*m_pool));
  }

  std::vector<Nb>
  fetchNearest(const int a_k) override
  {
    std::vector<Nb> out(std::size_t(m_n) * a_k, Nb{INFINITY, UINT32_MAX});

    if (a_k == 1) {
      const auto h = m_out1.get();

      for (uint32_t i = 0; i < m_n; i++) {
        if (h[i].valid()) {
          out[i] = Nb{double(h[i].distanceSquared), h[i].index};
        }
      }
    }
    else {
      const auto h = m_outK.get();

      for (uint32_t i = 0; i < m_n; i++) {
        for (uint32_t j = 0; j < h[i].count && j < uint32_t(a_k); j++) {
          if (h[i].hits[j].valid()) {
            out[std::size_t(i) * a_k + j] = Nb{double(h[i].hits[j].distanceSquared), h[i].hits[j].index};
          }
        }
      }
    }

    return out;
  }

  double
  within(const int a_threads) override
  {
    Timer timer;
    m_ball.resize(m_n);
    auto go = [&](auto a_cloud) {
      using C = decltype(a_cloud);
      timer.start();
      run(a_threads, Within<C, T>{a_cloud, m_radius}, m_id, m_ball, &m_order);
      return timer.stop();
    };

    return m_bvh ? go(m_bvh->rebasedView(*m_pool)) : go(m_grid->rebasedView(*m_pool));
  }

  std::vector<Ball>
  fetchWithin() override
  {
    return m_ball.get();
  }

  std::optional<std::size_t>
  bytes() const override
  {
    return m_pool ? std::optional<std::size_t>(m_pool->usedBytes()) : std::nullopt;
  }

private:
  std::string               m_config;
  uint32_t                  m_n;
  T                         m_radius;
  std::vector<Vec3>         m_pos;
  std::unique_ptr<EB::Pool> m_pool;
  std::optional<BVH>        m_bvh;
  std::optional<Grid>       m_grid;
  Buffer<uint32_t>          m_id, m_order;
  Buffer<PHit<T>>           m_out1;
  Buffer<KHits<T>>          m_outK;
  Buffer<Ball>              m_ball;
#ifdef __CUDACC__
  Buffer<Vec3> m_dpos;
#endif
};

// ---------------------------------------------------------------------------------------------
// Rays
// ---------------------------------------------------------------------------------------------

#ifdef __CUDACC__
template <class T>
struct DeviceTriangles
{
  const EB::Triangle<T>* tris;
  EBGEOMETRY_HOST_DEVICE
  EB::Triangle<T>
  operator()(const uint32_t a_i) const noexcept
  {
    return tris[a_i];
  }
};
#endif

// The triangles readMesh() last read in each precision, with the reader's normals, triangle i being face i.
template <class T>
std::vector<EB::Triangle<T>>&
readerTriangles()
{
  static std::vector<EB::Triangle<T>> t;
  return t;
}

template <class T>
class Rays final : public RaySolver
{
public:
  using SDF = EB::TriMeshSDF<T, K, W>;

  Rays(const MeshIn<T>& a_in, const std::string& a_config) : m_config(a_config)
  {
    m_tris = readerTriangles<T>();

    if (m_tris.size() != a_in.n) {
      std::fprintf(stderr, "ArborX: EBG::readMesh() first\n");
      std::exit(1);
    }

    for (std::size_t s = 0; s < a_in.rays.size(); s++) {
      std::vector<Ray6<T>> r(a_in.rayCount[s]);

      for (std::size_t i = 0; i < r.size(); i++) {
        for (int k = 0; k < 3; k++) {
          r[i].o[k] = a_in.rays[s][6 * i + k];
          r[i].d[k] = a_in.rays[s][6 * i + 3 + k];
        }
      }

      m_rays.emplace_back(std::make_unique<Buffer<Ray6<T>>>());
      m_rays.back()->upload(r.data(), r.size());
      m_hits.emplace_back(std::make_unique<Buffer<HitOut<T>>>(r.size()));
    }
#ifdef __CUDACC__
    m_dtris.upload(m_tris.data(), m_tris.size());
#endif
  }

  double
  build(int) override
  {
    m_sdf.reset();
    m_pool.reset();
    m_hostPool.reset();
    Timer timer;
    timer.start();
#ifdef __CUDACC__
    if (m_config == "device") {
      m_pool = newPool();
      m_sdf.emplace(SDF::build(*m_pool, DeviceTriangles<T>{m_dtris.p}, uint32_t(m_tris.size()), MaxLeafGroups));
      m_pool->freeze();
      return timer.stop();
    }

    m_hostPool = std::make_unique<EB::Pool>(EB::hostMemoryResource());
    m_sdf.emplace(m_tris, *m_hostPool, EB::BVH::Construction::SAH, MaxLeafGroups);
    m_hostPool->freeze();
    m_pool = std::make_unique<EB::Pool>(EB::Pool::mirror(*m_hostPool, EB::GPU::memoryResource()));
#else
    m_pool = newPool();
    m_sdf.emplace(m_tris, *m_pool, EB::BVH::Construction::SAH, MaxLeafGroups);
    m_pool->freeze();
#endif
    return timer.stop();
  }

  double
  trace(const int a_threads, const int a_set) override
  {
    const Trace<SDF, T> q{m_sdf->rebasedView(*m_pool)};
    Timer               timer;
    timer.start();
    run(a_threads, q, *m_rays[a_set], *m_hits[a_set], nullptr);
    return timer.stop();
  }

  std::vector<Hit>
  fetch(const int a_set) override
  {
    const auto       h = m_hits[a_set]->get();
    std::vector<Hit> out(h.size());

    for (std::size_t i = 0; i < h.size(); i++) {
      out[i] = h[i].id == UINT32_MAX ? Hit{INFINITY, UINT32_MAX} : Hit{double(h[i].t), h[i].id};
    }

    return out;
  }

  std::optional<std::size_t>
  bytes() const override
  {
    return m_pool ? std::optional<std::size_t>(m_pool->usedBytes()) : std::nullopt;
  }

  std::string
  where() const override
  {
#ifdef __CUDACC__
    return m_config == "device" ? "" : "host";
#else
    return "";
#endif
  }

private:
  std::string                                     m_config;
  std::vector<EB::Triangle<T>>                    m_tris;
  std::unique_ptr<EB::Pool>                       m_hostPool, m_pool;
  std::optional<SDF>                              m_sdf;
  std::vector<std::unique_ptr<Buffer<Ray6<T>>>>   m_rays;
  std::vector<std::unique_ptr<Buffer<HitOut<T>>>> m_hits;
#ifdef __CUDACC__
  Buffer<EB::Triangle<T>> m_dtris;
#endif
};

} // namespace

namespace Kx::EBG {

template <class T>
std::unique_ptr<PointSolver>
points(const PointsIn<T>& a_in, const std::string& a_config, int)
{
  return std::make_unique<Points<T>>(a_in, a_config);
}

template <class T>
std::unique_ptr<RaySolver>
rays(const MeshIn<T>& a_in, const std::string& a_config, int)
{
  return std::make_unique<Rays<T>>(a_in, a_config);
}

template <class T>
std::vector<uint32_t>
hilbertOrder(const T* a_xyz, const uint32_t a_n)
{
  std::vector<EB::Vec3T<T>> p(a_n);

  for (uint32_t i = 0; i < a_n; i++) {
    p[i] = EB::Vec3T<T>(a_xyz[3 * i], a_xyz[3 * i + 1], a_xyz[3 * i + 2]);
  }

  return EB::SFC::order<EB::SFC::Hilbert>(p);
}

template <class T>
std::vector<T>
readMesh(const std::string& a_file, const bool a_warnOnDefect)
{
  auto& tris = readerTriangles<T>();
  tris =
    EB::Parser::readIntoTriangles<T>(a_file, a_warnOnDefect ? EB::Parser::OnDefect::Warn : EB::Parser::OnDefect::Throw);

  std::vector<T> out;
  out.reserve(9 * tris.size());

  for (std::size_t i = 0; i < tris.size(); i++) {
    tris[i].setFaceId(static_cast<uint32_t>(i));
    const auto& v = tris[i].getVertexPositions();

    for (int k = 0; k < 9; k++) {
      out.push_back(v[k / 3][k % 3]);
    }
  }

  return out;
}

std::vector<std::string>
rayConfigs()
{
#ifdef __CUDACC__
  return {"SAH", "device"};
#else
  return {"SAH"};
#endif
}

std::string
deviceName()
{
#ifdef __CUDACC__
  cudaDeviceProp prop;
  KX_CHECK(cudaGetDeviceProperties(&prop, 0));
  int runtime = 0;
  int driver  = 0;
  KX_CHECK(cudaRuntimeGetVersion(&runtime));
  KX_CHECK(cudaDriverGetVersion(&driver));
  return std::string(prop.name) + " (sm_" + std::to_string(prop.major) + std::to_string(prop.minor) +
         "), CUDA runtime " + std::to_string(runtime / 1000) + "." + std::to_string((runtime % 1000) / 10) +
         ", driver API " + std::to_string(driver / 1000) + "." + std::to_string((driver % 1000) / 10);
#else
  return "";
#endif
}

template std::unique_ptr<PointSolver>
points<float>(const PointsIn<float>&, const std::string&, int);
template std::unique_ptr<PointSolver>
points<double>(const PointsIn<double>&, const std::string&, int);
template std::unique_ptr<RaySolver>
rays<float>(const MeshIn<float>&, const std::string&, int);
template std::unique_ptr<RaySolver>
rays<double>(const MeshIn<double>&, const std::string&, int);
template std::vector<uint32_t>
hilbertOrder<float>(const float*, uint32_t);
template std::vector<uint32_t>
hilbertOrder<double>(const double*, uint32_t);
template std::vector<float>
readMesh<float>(const std::string&, bool);
template std::vector<double>
readMesh<double>(const std::string&, bool);

} // namespace Kx::EBG
