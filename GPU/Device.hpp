// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// CUDA error checks and the timer every timed call uses, the same for both libraries. Includes neither library.

#ifndef BENCHMARKS_GPU_DEVICE_HPP
#define BENCHMARKS_GPU_DEVICE_HPP

#include <cstdio>
#include <cstdlib>

#include <cuda_runtime.h>

#define GPU_CHECK(x)                                                                                        \
  do {                                                                                                      \
    const cudaError_t e_ = (x);                                                                             \
    if (e_ != cudaSuccess) {                                                                                \
      std::fprintf(stderr, "CUDA error %s at %s:%d: %s\n", #x, __FILE__, __LINE__, cudaGetErrorString(e_)); \
      std::exit(3);                                                                                         \
    }                                                                                                       \
  } while (0)

namespace Gpu {

// The time of what runs between start() and stop(), in milliseconds: the device is synchronized before the first
// event and after the second, so nothing queued earlier is counted and everything launched in between is.
class Timer
{
public:
  Timer()
  {
    GPU_CHECK(cudaEventCreate(&m_a));
    GPU_CHECK(cudaEventCreate(&m_b));
  }

  ~Timer()
  {
    cudaEventDestroy(m_a);
    cudaEventDestroy(m_b);
  }

  Timer(const Timer&) = delete;
  Timer&
  operator=(const Timer&) = delete;

  void
  start()
  {
    GPU_CHECK(cudaDeviceSynchronize());
    GPU_CHECK(cudaEventRecord(m_a));
  }

  double
  stop()
  {
    GPU_CHECK(cudaEventRecord(m_b));
    GPU_CHECK(cudaEventSynchronize(m_b));
    GPU_CHECK(cudaDeviceSynchronize());
    float ms = 0.f;
    GPU_CHECK(cudaEventElapsedTime(&ms, m_a, m_b));
    return double(ms);
  }

private:
  cudaEvent_t m_a;
  cudaEvent_t m_b;
};

constexpr unsigned BlockSize = 128;

inline unsigned
blocksFor(const unsigned a_n)
{
  return (a_n + BlockSize - 1) / BlockSize;
}

} // namespace Gpu

#endif
