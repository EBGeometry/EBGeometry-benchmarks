// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The ArborX side of the ArborX benchmark, used as its documentation shows: a BoundingVolumeHierarchy built from a
// View of values with attach_indices() (its default construction), and batched queries, bvh.query(space, predicates,
// ...), with the predicates generated on the fly through AccessTraits, as its examples do. On the CPU, a call at 1
// thread runs on Kokkos::Serial and one at more threads on Kokkos::OpenMP; on the GPU, on Kokkos::Cuda.
//
// ArborX 2.1 has no closest-hit query for triangles: there is no distance(Ray, Triangle), so neither nearest(ray) nor
// ordered_intersects(ray) takes triangles as the BVH's values. The closest hit is written here from what it documents
// for rays, ordered_intersects(ray) over boxes with a callback called leaf by leaf in order of the ray's entry into
// each leaf box (examples/raytracing), and a Moller-Trumbore triangle test. ArborX's own ray-triangle test,
// intersection(Ray, Triangle), is not used: it compares its edge functions with absolute epsilons, and reports hits on
// triangles the ray passes outside of (see ArborX/README.md).

#include <ArborX.hpp>
#include <ArborX_Ray.hpp>
#include <ArborX_Version.hpp>
#include <Kokkos_Core.hpp>

#include <cmath>
#include <limits>

#include "../Common/Bench.hpp"
#include "Sides.hpp"

#ifdef KOKKOS_ENABLE_CUDA
#include <cuda_runtime.h>
#endif

namespace {

using namespace Kx;

#ifdef KOKKOS_ENABLE_CUDA
using Space = Kokkos::Cuda;

class Timer
{
public:
  Timer()
  {
    cudaEventCreate(&m_a);
    cudaEventCreate(&m_b);
  }
  ~Timer()
  {
    cudaEventDestroy(m_a);
    cudaEventDestroy(m_b);
  }
  void
  start()
  {
    Kokkos::fence();
    cudaDeviceSynchronize();
    cudaEventRecord(m_a);
  }
  double
  stop()
  {
    cudaEventRecord(m_b);
    cudaEventSynchronize(m_b);
    Kokkos::fence();
    cudaDeviceSynchronize();
    float ms = 0.f;
    cudaEventElapsedTime(&ms, m_a, m_b);
    return double(ms);
  }

private:
  cudaEvent_t m_a, m_b;
};

// Runs a_f(space) on the device.
template <class F>
auto
onSpace(const int, F&& a_f)
{
  return a_f(Kokkos::Cuda());
}
#else
using Space = Kokkos::OpenMP;

class Timer
{
public:
  void
  start()
  {
    Kokkos::fence();
    m_t0 = Bench::now();
  }
  double
  stop()
  {
    Kokkos::fence();
    return (Bench::now() - m_t0) * 1.0e3;
  }

private:
  double m_t0 = 0.0;
};

// Runs a_f(space) on Kokkos::Serial at 1 thread, else on Kokkos::OpenMP (initialized with the run's threads).
template <class F>
auto
onSpace(const int a_threads, F&& a_f)
{
  if (a_threads == 1) {
    return a_f(Kokkos::Serial());
  }

  return a_f(Kokkos::OpenMP());
}
#endif

using Mem = Space::memory_space;

template <class T>
using Point = ::ArborX::Point<3, T>;
template <class T>
using Box = ::ArborX::Box<3, T>;
template <class T>
using Tri = ::ArborX::Triangle<3, T>;
template <class T>
using Ray = ::ArborX::Experimental::Ray<T>;

// ---------------------------------------------------------------------------------------------
// Points
// ---------------------------------------------------------------------------------------------

template <class T>
struct NearestPredicates
{
  Kokkos::View<Point<T>*, Mem> points;
  Kokkos::View<uint32_t*, Mem> order;
  int                          k; // k + 1: the point itself is among them
};

template <class T>
struct WithinPredicates
{
  Kokkos::View<Point<T>*, Mem> points;
  Kokkos::View<uint32_t*, Mem> order;
  T                            radius;
};

template <class T>
struct NbT
{
  T        d2;
  uint32_t id;
};

// The k nearest other points, written in place; ArborX calls it nearest first, from one thread per query.
template <class T>
struct NearestCallback
{
  Kokkos::View<NbT<T>*, Mem> out;
  Kokkos::View<int*, Mem>    count;
  int                        k;

  template <class Predicate, class Value>
  KOKKOS_FUNCTION void
  operator()(const Predicate& a_pred, const Value& a_value) const
  {
    const int q = ::ArborX::getData(a_pred);

    if (a_value.index == unsigned(q)) {
      return;
    }

    const int c = count(q);

    if (c >= k) {
      return;
    }

    const auto& x  = ::ArborX::getGeometry(a_pred);
    const auto& p  = a_value.value;
    const T     dx = p[0] - x[0], dy = p[1] - x[1], dz = p[2] - x[2];
    out(std::size_t(q) * k + c) = NbT<T>{dx * dx + dy * dy + dz * dz, a_value.index};
    count(q)                    = c + 1;
  }
};

// Counts the other points within the radius and sums their indices, nothing stored.
struct WithinCallback
{
  Kokkos::View<uint32_t*, Mem> count;
  Kokkos::View<uint64_t*, Mem> idSum;

  template <class Predicate, class Value>
  KOKKOS_FUNCTION void
  operator()(const Predicate& a_pred, const Value& a_value) const
  {
    const int q = ::ArborX::getData(a_pred);

    if (a_value.index == unsigned(q)) {
      return;
    }

    count(q) += 1;
    idSum(q) += a_value.index;
  }
};

// ---------------------------------------------------------------------------------------------
// Rays
// ---------------------------------------------------------------------------------------------

template <class T>
struct OrderedRays
{
  Kokkos::View<Ray<T>*, Mem> rays;
};

template <class T>
struct HitOut
{
  T        t;
  uint32_t id;
};

// Two-sided Moller-Trumbore in T: the crossing's t, or -1 for none.
template <class T>
KOKKOS_INLINE_FUNCTION T
mollerTrumbore(const Ray<T>& a_ray, const Tri<T>& a_tri)
{
  const auto& o     = a_ray.origin();
  const auto& d     = a_ray.direction();
  const T     e1[3] = {a_tri.b[0] - a_tri.a[0], a_tri.b[1] - a_tri.a[1], a_tri.b[2] - a_tri.a[2]};
  const T     e2[3] = {a_tri.c[0] - a_tri.a[0], a_tri.c[1] - a_tri.a[1], a_tri.c[2] - a_tri.a[2]};
  const T     p[3]  = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
  const T     det   = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];

  if (det == T(0)) {
    return T(-1);
  }

  const T inv  = T(1) / det;
  const T s[3] = {o[0] - a_tri.a[0], o[1] - a_tri.a[1], o[2] - a_tri.a[2]};
  const T u    = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;

  if (u < T(0) || u > T(1)) {
    return T(-1);
  }

  const T q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
  const T v    = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;

  if (v < T(0) || u + v > T(1)) {
    return T(-1);
  }

  return (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
}

// Leaf boxes come in order of the ray's entry into them, so the traversal stops at the first one entered beyond the
// closest hit so far: no later one can hold a closer hit. Among equal t, the lowest triangle index.
template <class T>
struct ClosestHitCallback
{
  Kokkos::View<Tri<T>*, Mem>    tris;
  Kokkos::View<HitOut<T>*, Mem> out;

  template <class Predicate, class Value>
  KOKKOS_FUNCTION ::ArborX::CallbackTreeTraversalControl
  operator()(const Predicate& a_pred, const Value& a_value) const
  {
    const int   q   = ::ArborX::getData(a_pred);
    const auto& ray = ::ArborX::getGeometry(a_pred);
    HitOut<T>&  h   = out(q);

    if (::ArborX::Experimental::distance(ray, a_value.value) > h.t) {
      return ::ArborX::CallbackTreeTraversalControl::early_exit;
    }

    const uint32_t i = a_value.index;
    const T        t = mollerTrumbore(ray, tris(i));

    if (t >= T(0) && (t < h.t || (t == h.t && i < h.id))) {
      h = HitOut<T>{t, i};
    }

    return ::ArborX::CallbackTreeTraversalControl::normal_continuation;
  }
};

template <class T>
struct BoxOf
{
  Kokkos::View<Tri<T>*, Mem> tris;
  Kokkos::View<Box<T>*, Mem> boxes;

  KOKKOS_FUNCTION void
  operator()(const int i) const
  {
    Box<T> b;
    ::ArborX::Details::expand(b, tris(i));
    boxes(i) = b;
  }
};

} // namespace

template <class T>
struct ArborX::AccessTraits<NearestPredicates<T>>
{
  using memory_space = Mem;

  KOKKOS_FUNCTION static std::size_t
  size(const NearestPredicates<T>& a_p)
  {
    return a_p.order.extent(0);
  }

  KOKKOS_FUNCTION static auto
  get(const NearestPredicates<T>& a_p, const std::size_t a_i)
  {
    const uint32_t o = a_p.order(a_i);
    return ::ArborX::attach(::ArborX::nearest(a_p.points(o), a_p.k), int(o));
  }
};

template <class T>
struct ArborX::AccessTraits<WithinPredicates<T>>
{
  using memory_space = Mem;

  KOKKOS_FUNCTION static std::size_t
  size(const WithinPredicates<T>& a_p)
  {
    return a_p.order.extent(0);
  }

  KOKKOS_FUNCTION static auto
  get(const WithinPredicates<T>& a_p, const std::size_t a_i)
  {
    const uint32_t o = a_p.order(a_i);
    return ::ArborX::attach(::ArborX::intersects(::ArborX::Sphere<3, T>{a_p.points(o), a_p.radius}), int(o));
  }
};

template <class T>
struct ArborX::AccessTraits<OrderedRays<T>>
{
  using memory_space = Mem;

  KOKKOS_FUNCTION static std::size_t
  size(const OrderedRays<T>& a_r)
  {
    return a_r.rays.extent(0);
  }

  KOKKOS_FUNCTION static auto
  get(const OrderedRays<T>& a_r, const std::size_t a_i)
  {
    return ::ArborX::attach(::ArborX::Experimental::ordered_intersects(a_r.rays(a_i)), int(a_i));
  }
};

namespace {

template <class V>
Kokkos::View<V*, Mem>
toDevice(const V* a_v, const std::size_t a_n, const char* a_name)
{
  Kokkos::View<const V*, Kokkos::HostSpace, Kokkos::MemoryTraits<Kokkos::Unmanaged>> h(a_v, a_n);
  Kokkos::View<V*, Mem>                                                              d(a_name, a_n);
  Kokkos::deep_copy(d, h);
  return d;
}

template <class T>
class Points final : public PointSolver
{
public:
  using BVH = ::ArborX::BoundingVolumeHierarchy<Mem, ::ArborX::PairValueIndex<Point<T>>>;

  Points(const PointsIn<T>& a_in, const std::string& a_config) : m_config(a_config), m_n(a_in.n), m_radius(a_in.radius)
  {
    std::vector<Point<T>> p(m_n);

    for (uint32_t i = 0; i < m_n; i++) {
      p[i] = Point<T>{a_in.xyz[3 * i], a_in.xyz[3 * i + 1], a_in.xyz[3 * i + 2]};
    }

    m_points = toDevice(p.data(), m_n, "points");
    m_order  = toDevice(a_in.order, m_n, "order");
    m_orderH = std::vector<uint32_t>(a_in.order, a_in.order + m_n);
    m_hostXyz.assign(a_in.xyz, a_in.xyz + 3 * std::size_t(m_n));
  }

  double
  build(const int a_threads) override
  {
    m_bvh.reset();

    return onSpace(a_threads, [&](auto a_space) {
      Timer timer;
      timer.start();
      m_bvh.emplace(a_space, ::ArborX::Experimental::attach_indices(m_points));
      return timer.stop();
    });
  }

  double
  nearest(const int a_threads, const int a_k) override
  {
    const NearestPredicates<T> preds{m_points, m_order, a_k + 1};
    m_k = a_k;

    return onSpace(a_threads, [&](auto a_space) {
      Timer timer;

      if (m_config == "crs") {
        timer.start();
        m_bvh->query(a_space, preds, m_values, m_offsets);
        return timer.stop();
      }

      if (m_out.extent(0) != std::size_t(m_n) * a_k) {
        m_out = Kokkos::View<NbT<T>*, Mem>("out", std::size_t(m_n) * a_k);
      }

      if (m_count.extent(0) != m_n) {
        m_count = Kokkos::View<int*, Mem>("count", m_n);
      }

      const auto policy = ::ArborX::Experimental::TraversalPolicy().setPredicateSorting(m_config == "callback");
      timer.start();
      Kokkos::deep_copy(a_space, m_count, 0);
      m_bvh->query(a_space, preds, NearestCallback<T>{m_out, m_count, a_k}, policy);
      return timer.stop();
    });
  }

  std::vector<Nb>
  fetchNearest(const int a_k) override
  {
    std::vector<Nb> answers(std::size_t(m_n) * a_k, Nb{INFINITY, UINT32_MAX});

    if (m_config == "crs") {
      const auto v = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_values);
      const auto o = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_offsets);

      for (uint32_t j = 0; j < m_n; j++) {
        const uint32_t q = m_orderH[j];
        int            c = 0;

        for (int s = o(j); s < o(j + 1) && c < a_k; s++) {
          if (v(s).index == q) {
            continue;
          }

          const T dx                          = v(s).value[0] - T(m_hostXyz[3 * q]);
          const T dy                          = v(s).value[1] - T(m_hostXyz[3 * q + 1]);
          const T dz                          = v(s).value[2] - T(m_hostXyz[3 * q + 2]);
          answers[std::size_t(q) * a_k + c++] = Nb{double(dx * dx + dy * dy + dz * dz), v(s).index};
        }
      }

      return answers;
    }

    const auto out   = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_out);
    const auto count = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_count);

    for (uint32_t q = 0; q < m_n; q++) {
      for (int c = 0; c < count(q); c++) {
        const auto& h                     = out(std::size_t(q) * a_k + c);
        answers[std::size_t(q) * a_k + c] = Nb{double(h.d2), h.id};
      }
    }

    return answers;
  }

  double
  within(const int a_threads) override
  {
    const WithinPredicates<T> preds{m_points, m_order, m_radius};

    return onSpace(a_threads, [&](auto a_space) {
      Timer timer;

      if (m_config == "crs") {
        timer.start();
        m_bvh->query(a_space, preds, m_values, m_offsets);
        return timer.stop();
      }

      if (m_ballCount.extent(0) != m_n) {
        m_ballCount = Kokkos::View<uint32_t*, Mem>("count", m_n);
        m_ballSum   = Kokkos::View<uint64_t*, Mem>("idSum", m_n);
      }

      const auto policy = ::ArborX::Experimental::TraversalPolicy().setPredicateSorting(m_config == "callback");
      timer.start();
      Kokkos::deep_copy(a_space, m_ballCount, 0u);
      Kokkos::deep_copy(a_space, m_ballSum, uint64_t(0));
      m_bvh->query(a_space, preds, WithinCallback{m_ballCount, m_ballSum}, policy);
      return timer.stop();
    });
  }

  std::vector<Ball>
  fetchWithin() override
  {
    std::vector<Ball> answers(m_n, Ball{0, 0, 0});

    if (m_config == "crs") {
      const auto v = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_values);
      const auto o = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_offsets);

      for (uint32_t j = 0; j < m_n; j++) {
        const uint32_t q = m_orderH[j];

        for (int s = o(j); s < o(j + 1); s++) {
          if (v(s).index != q) {
            answers[q].count++;
            answers[q].idSum += v(s).index;
          }
        }
      }

      return answers;
    }

    const auto c = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_ballCount);
    const auto s = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_ballSum);

    for (uint32_t q = 0; q < m_n; q++) {
      answers[q] = Ball{s(q), c(q), 0};
    }

    return answers;
  }

  std::optional<std::size_t>
  bytes() const override
  {
    return std::nullopt;
  }

private:
  std::string                                            m_config;
  uint32_t                                               m_n;
  T                                                      m_radius;
  int                                                    m_k = 1;
  Kokkos::View<Point<T>*, Mem>                           m_points;
  Kokkos::View<uint32_t*, Mem>                           m_order;
  std::vector<uint32_t>                                  m_orderH;
  std::vector<T>                                         m_hostXyz;
  std::optional<BVH>                                     m_bvh;
  Kokkos::View<::ArborX::PairValueIndex<Point<T>>*, Mem> m_values{"values", 0};
  Kokkos::View<int*, Mem>                                m_offsets{"offsets", 0};
  Kokkos::View<NbT<T>*, Mem>                             m_out;
  Kokkos::View<int*, Mem>                                m_count;
  Kokkos::View<uint32_t*, Mem>                           m_ballCount;
  Kokkos::View<uint64_t*, Mem>                           m_ballSum;
};

template <class T>
class Rays final : public RaySolver
{
public:
  using BVH = ::ArborX::BoundingVolumeHierarchy<Mem, ::ArborX::PairValueIndex<Box<T>>>;

  Rays(const MeshIn<T>& a_in, const std::string& a_config) : m_config(a_config), m_n(a_in.n)
  {
    std::vector<Tri<T>> t(m_n);

    for (uint32_t i = 0; i < m_n; i++) {
      const T* v = a_in.tri + 9 * std::size_t(i);
      t[i]       = Tri<T>{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}};
    }

    m_tris  = toDevice(t.data(), m_n, "triangles");
    m_boxes = Kokkos::View<Box<T>*, Mem>("boxes", m_n);

    // The rays, built once as ArborX's Ray (whose constructor normalizes the direction, in double), untimed.
    for (std::size_t s = 0; s < a_in.rays.size(); s++) {
      std::vector<Ray<T>> r(a_in.rayCount[s]);

      for (std::size_t i = 0; i < r.size(); i++) {
        const T* x = a_in.rays[s] + 6 * i;
        r[i]       = Ray<T>{Point<T>{x[0], x[1], x[2]}, ::ArborX::Details::Vector<3, T>{x[3], x[4], x[5]}};
      }

      m_rays.push_back(toDevice(r.data(), r.size(), "rays"));
      m_hits.emplace_back("hits", r.size());
    }
  }

  // The triangles' boxes, then the BVH over them.
  double
  build(const int a_threads) override
  {
    m_bvh.reset();

    return onSpace(a_threads, [&](auto a_space) {
      using S = decltype(a_space);
      Timer timer;
      timer.start();
      Kokkos::parallel_for("ArborXBench::boxes", Kokkos::RangePolicy<S>(a_space, 0, m_n), BoxOf<T>{m_tris, m_boxes});
      m_bvh.emplace(a_space, ::ArborX::Experimental::attach_indices(m_boxes));
      return timer.stop();
    });
  }

  double
  trace(const int a_threads, const int a_set) override
  {
    const HitOut<T> miss{std::numeric_limits<T>::infinity(), UINT32_MAX};
    const auto      policy = ::ArborX::Experimental::TraversalPolicy().setPredicateSorting(m_config == "ordered-mt");

    return onSpace(a_threads, [&](auto a_space) {
      Timer timer;
      timer.start();
      Kokkos::deep_copy(a_space, m_hits[a_set], miss);
      m_bvh->query(a_space, OrderedRays<T>{m_rays[a_set]}, ClosestHitCallback<T>{m_tris, m_hits[a_set]}, policy);
      return timer.stop();
    });
  }

  std::vector<Hit>
  fetch(const int a_set) override
  {
    const auto       h = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace{}, m_hits[a_set]);
    std::vector<Hit> out(h.extent(0));

    for (std::size_t i = 0; i < out.size(); i++) {
      out[i] = h(i).id == UINT32_MAX ? Hit{INFINITY, UINT32_MAX} : Hit{double(h(i).t), h(i).id};
    }

    return out;
  }

  std::optional<std::size_t>
  bytes() const override
  {
    return std::nullopt;
  }

private:
  std::string                                m_config;
  uint32_t                                   m_n;
  Kokkos::View<Tri<T>*, Mem>                 m_tris;
  Kokkos::View<Box<T>*, Mem>                 m_boxes;
  std::optional<BVH>                         m_bvh;
  std::vector<Kokkos::View<Ray<T>*, Mem>>    m_rays;
  std::vector<Kokkos::View<HitOut<T>*, Mem>> m_hits;
};

} // namespace

namespace Kx::AX {

void
initialize(int& a_argc, char** a_argv, const int a_threads)
{
  Kokkos::InitializationSettings settings;
#ifndef KOKKOS_ENABLE_CUDA
  settings.set_num_threads(a_threads);
#else
  (void)a_threads;
#endif
  (void)a_argc;
  (void)a_argv;
  Kokkos::initialize(settings);
}

void
finalize()
{
  Kokkos::finalize();
}

std::string
version()
{
  std::string backends;
#ifdef KOKKOS_ENABLE_CUDA
  backends = "Cuda";
#else
  backends = "Serial, OpenMP";
#endif
  return "ArborX " + ::ArborX::version() + " (" + ::ArborX::gitCommitHash() + "), Kokkos " +
         std::to_string(KOKKOS_VERSION_MAJOR) + "." + std::to_string(KOKKOS_VERSION_MINOR) + "." +
         std::to_string(KOKKOS_VERSION_PATCH) + ": " + backends;
}

template <class T>
std::unique_ptr<PointSolver>
points(const PointsIn<T>& a_in, const std::string& a_config)
{
  return std::make_unique<Points<T>>(a_in, a_config);
}

template <class T>
std::unique_ptr<RaySolver>
rays(const MeshIn<T>& a_in, const std::string& a_config)
{
  return std::make_unique<Rays<T>>(a_in, a_config);
}

template std::unique_ptr<PointSolver>
points<float>(const PointsIn<float>&, const std::string&);
template std::unique_ptr<PointSolver>
points<double>(const PointsIn<double>&, const std::string&);
template std::unique_ptr<RaySolver>
rays<float>(const MeshIn<float>&, const std::string&);
template std::unique_ptr<RaySolver>
rays<double>(const MeshIn<double>&, const std::string&);

} // namespace Kx::AX
