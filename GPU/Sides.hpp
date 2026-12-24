// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The GPU benchmark's shared types and the interface each library implements. It includes neither library:
// each is compiled in its own translation unit (CuBQLSide.cu, EBGeometrySide.cu), so that neither's headers,
// inlining or flags reach the other's code.
//
// Every timed call synchronizes the device before it starts and after it ends, and returns the time between
// two CUDA events around the operation. The inputs are on the device before any timing; the answers stay in
// each side's own device buffers until fetched, untimed, in the common format below.

#ifndef BENCHMARKS_GPU_SIDES_HPP
#define BENCHMARKS_GPU_SIDES_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Gpu {

struct P3
{
  float x, y, z;
};

struct Tri9
{
  P3 a, b, c;
};

// A ray from o along the unit direction d, over [0, inf).
struct Ray6
{
  P3 o, d;
};

// A closest point on the mesh: the unsigned distance, the triangle and the point.
struct CPOut
{
  float    dist;
  uint32_t id;
  P3       p;
};

// A closest hit: t = +inf and id = UINT32_MAX for a miss.
struct HitOut
{
  float    t;
  uint32_t id;
};

// One neighbor: the squared distance and the cloud index (UINT32_MAX if there is none).
struct NbOut
{
  float    d2;
  uint32_t id;
};

// A device array, filled from and read back to the host.
struct DeviceArray
{
  void*       p     = nullptr;
  std::size_t bytes = 0;

  DeviceArray()                   = default;
  DeviceArray(const DeviceArray&) = delete;
  DeviceArray&
  operator=(const DeviceArray&) = delete;
  ~DeviceArray();

  void
  allocate(std::size_t a_bytes);
  void
  release();
  void
  upload(const void* a_host, std::size_t a_bytes);
  void
  download(void* a_host, std::size_t a_bytes) const;

  template <class T>
  T*
  as() const
  {
    return static_cast<T*>(p);
  }
};

template <class T>
void
upload(DeviceArray& a_d, const std::vector<T>& a_v)
{
  a_d.upload(a_v.data(), a_v.size() * sizeof(T));
}

template <class T>
std::vector<T>
download(const DeviceArray& a_d, std::size_t a_n)
{
  std::vector<T> v(a_n);
  a_d.download(v.data(), a_n * sizeof(T));
  return v;
}

// A build: its time in milliseconds, the structure's memory in bytes (what each side counts is stated in
// GPU/README.md), and where it ran ("device", or "host" for a build on the CPU whose tree is then copied to the
// device; the copy is included in the time).
struct BuildInfo
{
  double      ms    = 0.0;
  std::size_t bytes = 0;
  std::string where = "device";
};

// The device's name and the CUDA runtime and driver versions, for the run's description.
std::string
deviceName();

namespace CuBQL {

// The builders of cuBQL used here, by name: "spatial-median" (gpuBuilder, its default), "radix", "rebin-morton",
// "sah", "elh", and "wide8" (gpuBuilder over an 8-wide BVH; points only).
struct Points
{
  struct Impl;
  Impl* m;

  Points(const P3* a_devicePoints, uint32_t a_n);
  ~Points();

  // a_leaf: BuildConfig's makeLeafThreshold (0: the builder's default).
  BuildInfo
  build(const std::string& a_builder, int a_leaf);
  // Each point's k nearest other points (k = 1 or 8), the queries run in the given order.
  double
  neighbors(const uint32_t* a_deviceOrder, int a_k);
  std::vector<NbOut>
  fetch(int a_k) const;
  void
  release();
};

struct Mesh
{
  struct Impl;
  Impl* m;

  Mesh(const Tri9* a_deviceTriangles, uint32_t a_n);
  ~Mesh();

  BuildInfo
  build(const std::string& a_builder, int a_leaf);
  double
  closest(const P3* a_deviceQueries, uint32_t a_n);
  std::vector<CPOut>
  fetchClosest() const;
  double
  rays(const Ray6* a_deviceRays, uint32_t a_n);
  std::vector<HitOut>
  fetchRays() const;
  void
  release();
};

} // namespace CuBQL

namespace EBG {

// The point structures: "PointCloudBVH" (a build on the device into a fresh pool), "PointCloudBVH-rebuild"
// (rebuild() into the arrays of a BVH built with room for the points), "PointCloudHashGrid" and
// "PointCloudHashGrid-rebuild".
struct Points
{
  struct Impl;
  Impl* m;

  Points(const P3* a_devicePoints, uint32_t a_n);
  ~Points();

  BuildInfo
  build(const std::string& a_structure);
  double
  neighbors(const uint32_t* a_deviceOrder, int a_k);
  std::vector<NbOut>
  fetch(int a_k) const;
  void
  release();
};

// TriMeshSDF, built on the host with one of the BVH::Construction methods ("SAH", "MidpointSplit",
// "CentroidSplit", "ClusterSAH", "Morton", "Nested", "Hilbert"), then mirrored to the device.
struct Mesh
{
  struct Impl;
  Impl* m;

  Mesh();
  ~Mesh();

  BuildInfo
  build(const std::string& a_construction, int a_maxLeafGroups);
  double
  closest(const P3* a_deviceQueries, uint32_t a_n);
  std::vector<CPOut>
  fetchClosest() const;
  double
  rays(const Ray6* a_deviceRays, uint32_t a_n);
  std::vector<HitOut>
  fetchRays() const;
  void
  release();
};

// The mesh, read by EBGeometry's reader: the triangles both libraries use, triangle i being face i.
std::vector<Tri9>
readMesh(const std::string& a_file);

// The Hilbert order of the points, as the CPU nearest-neighbor benchmark orders its queries.
std::vector<uint32_t>
hilbertOrder(const std::vector<P3>& a_points);

} // namespace EBG

} // namespace Gpu

#endif
