// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The ArborX benchmark's shared types and the interface each library implements. It includes neither library: each
// is compiled in its own translation unit (EBGeometrySide.cpp, ArborXSide.cpp), so that neither's headers, inlining
// or flags reach the other's code.
//
// The same sources build two programs (ArborX/CMakeLists.txt):
//   ArborX     on the CPU: Kokkos with its Serial and OpenMP backends, compiled like the other CPU benchmarks.
//              A call at 1 thread runs EBGeometry on the calling thread and ArborX on Kokkos::Serial; at more
//              threads, EBGeometry through the suite's thread harness (Bench::parallelChunks) and ArborX on
//              Kokkos::OpenMP, with as many threads.
//   ArborXGPU  on an NVIDIA GPU: Kokkos with its CUDA backend; EBGeometry's side compiled as CUDA by the same nvcc.
//              Calls take threads 0 (the device), and are timed between two CUDA events, the device synchronized
//              before and after, the inputs already on the device.
// Every timed call returns its time in milliseconds; the answers stay with each side until fetched, untimed.

#ifndef BENCHMARKS_ARBORX_SIDES_HPP
#define BENCHMARKS_ARBORX_SIDES_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Kx {

constexpr int MaxK = 8; // the nearest-neighbor queries ask for 1 and for 8 nearest other points

// One neighbor: the squared distance (in the program's precision, widened) and the cloud index; UINT32_MAX for none.
struct Nb
{
  double   d2;
  uint32_t id;
};

// One radius query: how many other points are within the radius, and the sum of their indices. Integer work only,
// the same in both libraries' visitors.
struct Ball
{
  uint64_t idSum;
  uint32_t count;
  uint32_t pad;
};

// One closest hit: t = +inf and id = UINT32_MAX for a miss; id is the triangle's index in the shared list.
struct Hit
{
  double   t;
  uint32_t id;
};

// The points (3 coordinates each), the query order (Hilbert), and the search radius.
template <class T>
struct PointsIn
{
  const T*        xyz   = nullptr;
  uint32_t        n     = 0;
  const uint32_t* order = nullptr;
  T               radius{};
};

// The triangles (9 coordinates each, triangle i being face i of the reader), and the ray sets (6 coordinates each:
// origin and unit direction).
template <class T>
struct MeshIn
{
  const T*                 tri = nullptr;
  uint32_t                 n   = 0;
  std::vector<const T*>    rays;
  std::vector<std::size_t> rayCount;
};

// A library's structure in one configuration, over the points.
class PointSolver
{
public:
  virtual ~PointSolver() = default;

  // A fresh build; ms. On the CPU, a_threads is 1 or the run's thread count (EBGeometry builds on one thread and is
  // only asked at 1); on the GPU, 0.
  virtual double
  build(int a_threads) = 0;

  // Every point's a_k nearest other points, in the order; ms.
  virtual double
  nearest(int a_threads, int a_k) = 0;

  virtual std::vector<Nb>
  fetchNearest(int a_k) = 0;

  // Every point's other points within the radius, counted and their indices summed; ms.
  virtual double
  within(int a_threads) = 0;

  virtual std::vector<Ball>
  fetchWithin() = 0;

  // The structure's memory, where the library reports it.
  virtual std::optional<std::size_t>
  bytes() const = 0;
};

// A library's structure in one configuration, over the triangles.
class RaySolver
{
public:
  virtual ~RaySolver() = default;

  virtual double
  build(int a_threads) = 0;

  // The closest hit over [0, inf) of every ray of set a_set; ms.
  virtual double
  trace(int a_threads, int a_set) = 0;

  virtual std::vector<Hit>
  fetch(int a_set) = 0;

  virtual std::optional<std::size_t>
  bytes() const = 0;

  // Where the build ran: "host" for a build on the CPU whose structure is then copied to the GPU (the copy is in the
  // time), else "".
  virtual std::string
  where() const
  {
    return "";
  }
};

// ---------------------------------------------------------------------------------------------
// EBGeometrySide.cpp
// ---------------------------------------------------------------------------------------------

namespace EBG {

// The point configurations: "PointCloudBVH" (K = 4, W = 4, target leaf 64: the defaults, the baseline),
// "PointCloudHashGrid" (one point per cell, its default) and "PointCloudHashGrid-cell=r" (cells the size of the
// radius: the 27-cell search, for the radius query only).
template <class T>
std::unique_ptr<PointSolver>
points(const PointsIn<T>& a_in, const std::string& a_config, int a_threads);

// TriMeshSDF<T, 4, 4>: "SAH" (readIntoTriMeshSDF's default, the baseline; on the GPU built on the host and copied),
// and on the GPU "device" (TriMeshSDF::build(), a Morton tree built on the device).
template <class T>
std::unique_ptr<RaySolver>
rays(const MeshIn<T>& a_in, const std::string& a_config, int a_threads);

// The Hilbert order of the points, as NearestNeighbor orders its queries.
template <class T>
std::vector<uint32_t>
hilbertOrder(const T* a_xyz, uint32_t a_n);

// The mesh, read by EBGeometry's reader: 9 coordinates per triangle, triangle i being face i.
template <class T>
std::vector<T>
readMesh(const std::string& a_file, bool a_warnOnDefect);

// The configurations this build has.
std::vector<std::string>
rayConfigs();

// The GPU, its CUDA runtime and driver, or "" in a CPU build.
std::string
deviceName();

} // namespace EBG

// ---------------------------------------------------------------------------------------------
// ArborXSide.cpp
// ---------------------------------------------------------------------------------------------

namespace AX {

// Kokkos::initialize, with a_threads threads for the OpenMP backend (ignored on the GPU); and its finalize.
void
initialize(int& a_argc, char** a_argv, int a_threads);

void
finalize();

// "ArborX 2.1.0 (8f89be6), Kokkos 5.3.1: Serial, OpenMP"
std::string
version();

// BoundingVolumeHierarchy over attach_indices(points), its default construction. The configurations: "callback"
// (a pure callback, its default traversal policy), "callback-nosort" (the same with predicate sorting off: the queries
// are already in Hilbert order) and "crs" (query(space, predicates, values, offsets): every result stored; the self
// point dropped afterwards, untimed).
template <class T>
std::unique_ptr<PointSolver>
points(const PointsIn<T>& a_in, const std::string& a_config);

// The closest hit written here from ArborX's building blocks: a BVH over the triangles' boxes, ordered_intersects(ray),
// and a callback that tests the leaf's triangle (Moller-Trumbore) and stops at the first leaf box entered beyond the
// closest hit so far. "ordered-mt", and "ordered-mt-nosort" with predicate sorting off.
template <class T>
std::unique_ptr<RaySolver>
rays(const MeshIn<T>& a_in, const std::string& a_config);

} // namespace AX

} // namespace Kx

#endif
