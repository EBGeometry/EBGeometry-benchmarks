# SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
#
# SPDX-License-Identifier: GPL-3.0-or-later

# The ArborX benchmark, built by the top-level CMakeLists.txt (-DBENCHMARKS_ARBORX=ON) as a project of its own, against
# the Kokkos and ArborX it builds from Submodules/ first: Kokkos needs its own compiler setup (nvcc_wrapper for CUDA)
# and C++20, which the other benchmarks do not get.
#
#   BENCHMARKS_ARBORX_GPU OFF: the program ArborX, against Kokkos with Serial and OpenMP, compiled like the other CPU
#                              benchmarks (the same C++ compiler, -march=native).
#   BENCHMARKS_ARBORX_GPU ON:  the program ArborXGPU, against Kokkos with CUDA, compiled by nvcc_wrapper (nvcc over the
#                              same C++ compiler); EBGeometry's side by the same nvcc, as CUDA.
#
# Each library is compiled in its own translation unit: EBGeometry's (EBGeometrySide.cpp) as C++17, without Kokkos's
# flags; ArborX's and the harness (ArborXSide.cpp, main.cpp) with them (C++20).

cmake_minimum_required(VERSION 3.22)
project(ArborXBenchmark LANGUAGES CXX)

option(BENCHMARKS_ARBORX_GPU "Build ArborXGPU (Kokkos with CUDA) instead of ArborX" OFF)
option(BENCHMARKS_NATIVE "Compile for the host's instruction set (-march=native)" ON)
set(EBGEOMETRY_DIR "" CACHE PATH "Submodules/EBGeometry")
set(MODELS_DIR "" CACHE PATH "Submodules/common-3d-test-models/data")
set(BENCHMARKS_ARBORX_CUDA_ARCH "native" CACHE STRING "nvcc -arch for EBGeometry's side (sm_86, ..., or native)")

find_package(ArborX 2.1 REQUIRED CONFIG)
find_package(Threads REQUIRED)

if(BENCHMARKS_ARBORX_GPU)
  set(name ArborXGPU)
else()
  set(name ArborX)
endif()

add_library(${name}-EBGeometry OBJECT EBGeometrySide.cpp)
target_compile_features(${name}-EBGeometry PRIVATE cxx_std_17)
set_target_properties(${name}-EBGeometry PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(${name}-EBGeometry SYSTEM PRIVATE ${EBGEOMETRY_DIR})

if(BENCHMARKS_ARBORX_GPU)
  # nvcc_wrapper compiles a .cpp file as CUDA; the architecture is the one Kokkos was built for.
  target_compile_options(${name}-EBGeometry PRIVATE -arch=${BENCHMARKS_ARBORX_CUDA_ARCH})
elseif(BENCHMARKS_NATIVE)
  target_compile_options(${name}-EBGeometry PRIVATE -march=native)
endif()

add_executable(${name} main.cpp ArborXSide.cpp $<TARGET_OBJECTS:${name}-EBGeometry>)
target_link_libraries(${name} PRIVATE ArborX::ArborX Threads::Threads)
target_compile_definitions(${name} PRIVATE BENCHMARK_MODELS_DIR="${MODELS_DIR}"
                                           $<$<BOOL:${BENCHMARKS_ARBORX_GPU}>:BENCHMARKS_ARBORX_GPU>)
