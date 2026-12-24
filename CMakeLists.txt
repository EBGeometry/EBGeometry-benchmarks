# SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
#
# SPDX-License-Identifier: GPL-3.0-or-later

# One build for every benchmark: cmake -S . -B build && cmake --build build --parallel
# Each benchmark is an executable in build/bin, named after its folder.

cmake_minimum_required(VERSION 3.22)
project(EBGeometryBenchmarks LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Every library is compiled with the same flags, tuned for the machine that runs the benchmarks.
option(BENCHMARKS_NATIVE "Compile for the host's instruction set (-march=native)" ON)
if(BENCHMARKS_NATIVE AND NOT MSVC)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-march=native>)
endif()

# The GPU benchmark (GPU/), off by default: it needs a CUDA toolkit and an NVIDIA GPU. CMAKE_CUDA_ARCHITECTURES
# defaults to the local GPU's.
option(BENCHMARKS_CUDA "Build the GPU benchmark (needs a CUDA toolkit)" OFF)
if(BENCHMARKS_CUDA)
  if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
    if(CMAKE_VERSION VERSION_LESS 3.24)
      message(FATAL_ERROR "BENCHMARKS_CUDA: set CMAKE_CUDA_ARCHITECTURES (CMake 3.24 or later picks the local GPU's)")
    endif()
    set(CMAKE_CUDA_ARCHITECTURES native)
  endif()
  enable_language(CUDA)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(SUBMODULES ${CMAKE_CURRENT_SOURCE_DIR}/Submodules)
set(MODELS_DIR ${SUBMODULES}/common-3d-test-models/data)

if(NOT EXISTS ${SUBMODULES}/EBGeometry/EBGeometry.hpp)
  message(FATAL_ERROR "Submodules/EBGeometry is missing: run git submodule update --init --recursive")
endif()

find_package(Threads REQUIRED)

# Adds one benchmark from its folder, if the submodules it needs are present. A missing comparison library
# skips the benchmark with a message, so a partial checkout still builds the rest.
function(add_benchmark name)
  cmake_parse_arguments(ARG "" "STANDARD" "SOURCES;REQUIRES;INCLUDES;DEFINITIONS" ${ARGN})
  foreach(path IN LISTS ARG_REQUIRES)
    if(NOT EXISTS ${SUBMODULES}/${path})
      message(STATUS "Skipping ${name}: Submodules/${path} is missing")
      return()
    endif()
  endforeach()
  list(TRANSFORM ARG_SOURCES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/${name}/)
  add_executable(${name} ${ARG_SOURCES})
  target_compile_features(${name} PRIVATE cxx_std_${ARG_STANDARD})
  set_target_properties(${name} PROPERTIES CXX_EXTENSIONS OFF)
  target_include_directories(${name} SYSTEM PRIVATE ${SUBMODULES}/EBGeometry ${ARG_INCLUDES})
  target_compile_definitions(${name} PRIVATE BENCHMARK_MODELS_DIR="${MODELS_DIR}" ${ARG_DEFINITIONS})
  target_link_libraries(${name} PRIVATE Threads::Threads)
endfunction()

add_benchmark(NearestNeighbor
  STANDARD 23 # kd3 needs C++23 (std::expected, std::span)
  SOURCES main.cpp
  REQUIRES nanoflann/include picoflann/picoflann.h kd3/include
  INCLUDES ${SUBMODULES}/nanoflann/include ${SUBMODULES}/picoflann ${SUBMODULES}/kd3/include)

# fcpw runs with its Enoki CPU vectorization; its SIMD width must match the instruction set compiled for.
include(CheckCXXSourceCompiles)
if(BENCHMARKS_NATIVE AND NOT MSVC)
  set(CMAKE_REQUIRED_FLAGS "-march=native")
endif()
check_cxx_source_compiles("#ifndef __AVX512F__\n#error\n#endif\nint main(){}" HAVE_AVX512)
check_cxx_source_compiles("#ifndef __AVX2__\n#error\n#endif\nint main(){}" HAVE_AVX2)
unset(CMAKE_REQUIRED_FLAGS)
if(HAVE_AVX512)
  set(FCPW_SIMD_WIDTH 16)
elseif(HAVE_AVX2)
  set(FCPW_SIMD_WIDTH 8)
else()
  set(FCPW_SIMD_WIDTH 4)
endif()

add_benchmark(MeshSDF
  STANDARD 17
  SOURCES main.cpp
  REQUIRES fcpw/include fcpw/deps/eigen/Eigen TriangleMeshDistance common-3d-test-models/data
  INCLUDES ${SUBMODULES}/fcpw/include ${SUBMODULES}/fcpw/deps/eigen ${SUBMODULES}/fcpw/deps/enoki/include
           ${SUBMODULES}/TriangleMeshDistance/TriangleMeshDistance/include
  DEFINITIONS FCPW_USE_ENOKI FCPW_SIMD_WIDTH=${FCPW_SIMD_WIDTH})

# Each library in its own translation unit, so that neither's inlining or flags reach the other's code.
add_benchmark(RayTracing
  STANDARD 17
  SOURCES main.cpp EBGeometryRays.cpp TinyBVHRays.cpp
  REQUIRES tinybvh/tiny_bvh.h common-3d-test-models/data
  INCLUDES ${SUBMODULES}/tinybvh)

# The GPU benchmark: EBGeometry and cuBQL on the same GPU, each library in its own translation unit (with only its
# own headers), through the same CUDA compiler and flags.
if(BENCHMARKS_CUDA)
  if(EXISTS ${SUBMODULES}/cuBQL/cuBQL/bvh.h AND EXISTS ${MODELS_DIR})
    add_executable(GPU GPU/main.cu GPU/CuBQLSide.cu GPU/EBGeometrySide.cu)
    set_target_properties(GPU PROPERTIES CUDA_STANDARD 17 CUDA_STANDARD_REQUIRED ON CUDA_EXTENSIONS OFF)
    # The host code of a CUDA source is compiled without -march=native: nvcc's front end cannot parse the newest
    # instruction sets' intrinsics, and the timed work runs on the device.
    target_compile_options(GPU PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--extended-lambda>)
    set_source_files_properties(GPU/CuBQLSide.cu PROPERTIES INCLUDE_DIRECTORIES ${SUBMODULES}/cuBQL)
    set_source_files_properties(GPU/EBGeometrySide.cu PROPERTIES INCLUDE_DIRECTORIES ${SUBMODULES}/EBGeometry)
    target_compile_definitions(GPU PRIVATE BENCHMARK_MODELS_DIR="${MODELS_DIR}")
    target_link_libraries(GPU PRIVATE Threads::Threads)
  else()
    message(STATUS "Skipping GPU: Submodules/cuBQL or the test models are missing")
  endif()
endif()

# What the results record about this build (bench.py reads it).
string(TOUPPER "${CMAKE_BUILD_TYPE}" BUILD_TYPE_UPPER)
set(BENCHMARK_FLAGS "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${BUILD_TYPE_UPPER}}")
if(BENCHMARKS_NATIVE AND NOT MSVC)
  string(APPEND BENCHMARK_FLAGS " -march=native")
endif()
string(STRIP "${BENCHMARK_FLAGS}" BENCHMARK_FLAGS)
if(BENCHMARKS_CUDA)
  set(BENCHMARK_CUDA_FLAGS "${CMAKE_CUDA_FLAGS} ${CMAKE_CUDA_FLAGS_${BUILD_TYPE_UPPER}}")
  string(STRIP "${BENCHMARK_CUDA_FLAGS}" BENCHMARK_CUDA_FLAGS)
  set(BENCHMARK_CUDA_JSON "{\"compiler\": {\"id\": \"${CMAKE_CUDA_COMPILER_ID}\", \"version\": \"${CMAKE_CUDA_COMPILER_VERSION}\"}, \"toolkit\": \"${CMAKE_CUDA_COMPILER_TOOLKIT_VERSION}\", \"architectures\": \"${CMAKE_CUDA_ARCHITECTURES}\", \"flags\": \"${BENCHMARK_CUDA_FLAGS}\"}")
else()
  set(BENCHMARK_CUDA_JSON null)
endif()
if(BENCHMARKS_NATIVE)
  set(BENCHMARK_NATIVE_JSON true)
else()
  set(BENCHMARK_NATIVE_JSON false)
endif()
file(WRITE ${CMAKE_BINARY_DIR}/build-info.json
"{
  \"compiler\": {\"id\": \"${CMAKE_CXX_COMPILER_ID}\", \"version\": \"${CMAKE_CXX_COMPILER_VERSION}\"},
  \"flags\": \"${BENCHMARK_FLAGS}\",
  \"build_type\": \"${CMAKE_BUILD_TYPE}\",
  \"native\": ${BENCHMARK_NATIVE_JSON},
  \"cmake\": \"${CMAKE_VERSION}\",
  \"fcpw_simd_width\": ${FCPW_SIMD_WIDTH},
  \"cuda\": ${BENCHMARK_CUDA_JSON}
}
")
