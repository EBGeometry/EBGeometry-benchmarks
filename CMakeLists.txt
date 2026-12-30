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

# CGAL in the CPU benchmarks, off by default: with BENCHMARKS_CGAL, NearestNeighbor, MeshSDF and RayTracing also run
# CGAL (its Spatial_searching k-d tree, its AABB_tree with Side_of_triangle_mesh), from Submodules/cgal, a release. CGAL
# needs Boost's headers: a pinned Boost release is downloaded into build/cgal/ and checked against its published
# checksum (nothing is installed). The exact number type behind CGAL's exact predicates is Boost.Multiprecision's on
# every machine (CGAL_DISABLE_GMP), so that a machine with GMP installed runs the same code as one without.
#
# CGAL's code is compiled in translation units of its own (an object library per benchmark), with the flags CGAL's
# CMake configuration asks for (with GCC, -frounding-math, which its interval arithmetic needs); the other libraries'
# translation units are compiled exactly as without CGAL.
option(BENCHMARKS_CGAL "Add CGAL to the CPU benchmarks (needs Submodules/cgal; downloads Boost's headers)" OFF)
set(BENCHMARK_CGAL_JSON null)
if(BENCHMARKS_CGAL)
  if(NOT EXISTS ${SUBMODULES}/cgal/CGALConfig.cmake)
    message(FATAL_ERROR "BENCHMARKS_CGAL: Submodules/cgal is missing: run git submodule update --init Submodules/cgal")
  endif()

  set(BOOST_VERSION 1.90.0)
  set(BOOST_ARCHIVE boost-${BOOST_VERSION}-b2-nodocs.tar.xz)
  set(BOOST_SHA256 9e6bee9ab529fb2b0733049692d57d10a72202af085e553539a05b4204211a6f)
  set(CGAL_DEPS_DIR ${CMAKE_BINARY_DIR}/cgal)
  set(BOOST_DIR ${CGAL_DEPS_DIR}/boost-${BOOST_VERSION})

  if(NOT EXISTS ${BOOST_DIR}/boost/version.hpp)
    message(STATUS "Downloading Boost ${BOOST_VERSION} (headers for CGAL)")
    file(DOWNLOAD https://github.com/boostorg/boost/releases/download/boost-${BOOST_VERSION}/${BOOST_ARCHIVE}
         ${CGAL_DEPS_DIR}/${BOOST_ARCHIVE} EXPECTED_HASH SHA256=${BOOST_SHA256} STATUS status)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "BENCHMARKS_CGAL: could not download Boost ${BOOST_VERSION}: ${status}")
    endif()
    file(ARCHIVE_EXTRACT INPUT ${CGAL_DEPS_DIR}/${BOOST_ARCHIVE} DESTINATION ${CGAL_DEPS_DIR} PATTERNS boost-${BOOST_VERSION}/boost)
    file(REMOVE ${CGAL_DEPS_DIR}/${BOOST_ARCHIVE})
  endif()

  # A configuration file for the headers, so that CGAL's find_package(Boost) finds them with any CMake (from 3.30 on,
  # find_package(Boost) looks only for a configuration file, which a header-only Boost does not have).
  file(WRITE ${CGAL_DEPS_DIR}/boost-config/BoostConfig.cmake
    "set(Boost_VERSION ${BOOST_VERSION})\nset(Boost_VERSION_STRING ${BOOST_VERSION})\n"
    "set(Boost_INCLUDE_DIRS \"${BOOST_DIR}\")\nset(Boost_LIBRARIES \"\")\n"
    "if(NOT TARGET Boost::headers)\n  add_library(Boost::headers INTERFACE IMPORTED)\n"
    "  set_target_properties(Boost::headers PROPERTIES INTERFACE_INCLUDE_DIRECTORIES \"${BOOST_DIR}\")\n"
    "  add_library(Boost::boost INTERFACE IMPORTED)\n"
    "  set_target_properties(Boost::boost PROPERTIES INTERFACE_LINK_LIBRARIES Boost::headers)\nendif()\n")
  file(WRITE ${CGAL_DEPS_DIR}/boost-config/BoostConfigVersion.cmake
    "set(PACKAGE_VERSION ${BOOST_VERSION})\n"
    "if(PACKAGE_FIND_VERSION VERSION_GREATER PACKAGE_VERSION)\n  set(PACKAGE_VERSION_COMPATIBLE FALSE)\n"
    "else()\n  set(PACKAGE_VERSION_COMPATIBLE TRUE)\n  if(PACKAGE_FIND_VERSION VERSION_EQUAL PACKAGE_VERSION)\n"
    "    set(PACKAGE_VERSION_EXACT TRUE)\n  endif()\nendif()\n")
  set(Boost_DIR ${CGAL_DEPS_DIR}/boost-config CACHE PATH "Boost's configuration (the headers BENCHMARKS_CGAL downloads)" FORCE)
  set(Boost_NO_SYSTEM_PATHS ON)

  set(CGAL_DISABLE_GMP ON CACHE BOOL "CGAL without GMP: Boost.Multiprecision's exact number types" FORCE)
  find_package(CGAL REQUIRED CONFIG PATHS ${SUBMODULES}/cgal NO_DEFAULT_PATH)

  # One object library per benchmark, with CGAL's usage requirements; its objects are linked into the benchmark.
  function(add_cgal_side name)
    if(NOT TARGET ${name})
      return()
    endif()
    list(TRANSFORM ARGN PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/${name}/)
    add_library(${name}CGAL OBJECT ${ARGN})
    set_target_properties(${name}CGAL PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(${name}CGAL PRIVATE CGAL::CGAL)
    target_sources(${name} PRIVATE $<TARGET_OBJECTS:${name}CGAL>)
    target_compile_definitions(${name} PRIVATE BENCHMARKS_WITH_CGAL)
    target_compile_definitions(${name}CGAL PRIVATE BENCHMARKS_WITH_CGAL)
  endfunction()

  add_cgal_side(NearestNeighbor CGALSide.cpp)
  add_cgal_side(MeshSDF CGALSide.cpp)
  add_cgal_side(RayTracing CGALRays.cpp)

  set(BENCHMARK_CGAL_JSON "{\"boost\": \"${BOOST_VERSION}\", \"exact_number_type\": \"Boost.Multiprecision\"}")
endif()

# libigl in the CPU benchmarks, off by default: with BENCHMARKS_LIBIGL, MeshSDF and RayTracing also run libigl (its
# igl::AABB, and its signed distances by each sign method of igl::signed_distance), header-only, from
# Submodules/libigl (a release) and Submodules/eigen (the Eigen release that libigl's own build fetches). Only libigl's
# core is used (MPL-2.0): nothing from igl::copyleft or its other optional modules.
#
# libigl's code is compiled in translation units of its own (an object library per benchmark), with the same flags as
# the others' and two definitions:
#   - IGL_PARALLEL_FOR_FORCE_SERIAL: igl::parallel_for runs serially, so that libigl starts no threads of its own; the
#     suite's harness runs its queries, one per call, on one thread and on every thread, and its builds are
#     single-threaded, like the other libraries' in these benchmarks.
#   - Eigen=BenchmarksLibiglEigen: Eigen's namespace, renamed in these translation units. MeshSDF's main.cpp includes
#     fcpw's own Eigen, another version: the same Eigen template instantiated from two versions' definitions in one
#     program would break the one-definition rule.
option(BENCHMARKS_LIBIGL "Add libigl to the CPU benchmarks (needs Submodules/libigl and Submodules/eigen)" OFF)
set(BENCHMARK_LIBIGL_JSON null)
if(BENCHMARKS_LIBIGL)
  if(NOT EXISTS ${SUBMODULES}/libigl/include/igl/AABB.h OR NOT EXISTS ${SUBMODULES}/eigen/Eigen/Core)
    message(FATAL_ERROR "BENCHMARKS_LIBIGL: Submodules/libigl or Submodules/eigen is missing: run git submodule update "
                        "--init Submodules/libigl Submodules/eigen")
  endif()

  find_package(Git QUIET)
  set(LIBIGL_VERSION unknown)
  if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --always WORKING_DIRECTORY ${SUBMODULES}/libigl
                    OUTPUT_VARIABLE LIBIGL_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  endif()

  # One object library per benchmark, with only libigl's and Eigen's headers; its objects are linked into the benchmark.
  function(add_libigl_side name)
    if(NOT TARGET ${name})
      return()
    endif()
    list(TRANSFORM ARGN PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/${name}/)
    add_library(${name}Libigl OBJECT ${ARGN})
    target_compile_features(${name}Libigl PRIVATE cxx_std_17)
    set_target_properties(${name}Libigl PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(${name}Libigl SYSTEM PRIVATE ${SUBMODULES}/libigl/include ${SUBMODULES}/eigen)
    target_compile_definitions(${name}Libigl PRIVATE BENCHMARKS_WITH_LIBIGL IGL_PARALLEL_FOR_FORCE_SERIAL
                               Eigen=BenchmarksLibiglEigen LIBIGL_VERSION_STRING="${LIBIGL_VERSION}")
    target_sources(${name} PRIVATE $<TARGET_OBJECTS:${name}Libigl>)
    target_compile_definitions(${name} PRIVATE BENCHMARKS_WITH_LIBIGL)
  endfunction()

  add_libigl_side(MeshSDF LibiglSide.cpp)
  add_libigl_side(RayTracing LibiglRays.cpp)

  set(BENCHMARK_LIBIGL_JSON "{\"header_only\": true, \"parallel_for\": \"serial\"}")
endif()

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

# The ArborX benchmark (ArborX/), off by default: ArborX and EBGeometry on Kokkos, on the CPU (Serial, OpenMP) and,
# with BENCHMARKS_CUDA, on the GPU (CUDA). Kokkos needs a compiler setup of its own (nvcc_wrapper for CUDA) and C++20,
# so Kokkos and ArborX are built from Submodules/ into build/arborx/, and the benchmark is a project of its own built
# against them (ArborX/CMakeLists.txt): the other benchmarks are compiled exactly as without it.
option(BENCHMARKS_ARBORX "Build the ArborX benchmark (builds Kokkos and ArborX from Submodules/)" OFF)
set(BENCHMARK_KOKKOS_JSON null)
if(BENCHMARKS_ARBORX)
  if(EXISTS ${SUBMODULES}/kokkos/CMakeLists.txt AND EXISTS ${SUBMODULES}/ArborX/CMakeLists.txt AND EXISTS ${MODELS_DIR})
    include(ExternalProject)
    find_package(OpenMP REQUIRED COMPONENTS CXX)
    set(ARBORX_DIR ${CMAKE_BINARY_DIR}/arborx)
    set(KOKKOS_ARCH_ARGS)
    if(BENCHMARKS_NATIVE AND NOT MSVC)
      set(KOKKOS_ARCH_ARGS -DKokkos_ARCH_NATIVE=ON)
    endif()
    set(BACKENDS "Serial, OpenMP")

    # Kokkos (Serial, OpenMP) and ArborX for the CPU, then the program ArborX.
    ExternalProject_Add(kokkos-host
      SOURCE_DIR ${SUBMODULES}/kokkos BINARY_DIR ${ARBORX_DIR}/kokkos-host INSTALL_DIR ${ARBORX_DIR}/host
      CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER} -DCMAKE_CXX_STANDARD=20
                 -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR> -DKokkos_ENABLE_SERIAL=ON -DKokkos_ENABLE_OPENMP=ON
                 ${KOKKOS_ARCH_ARGS})
    ExternalProject_Add(arborx-host
      SOURCE_DIR ${SUBMODULES}/ArborX BINARY_DIR ${ARBORX_DIR}/arborx-host INSTALL_DIR ${ARBORX_DIR}/host
      DEPENDS kokkos-host
      CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER} -DKokkos_ROOT=<INSTALL_DIR>
                 -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR> -DARBORX_ENABLE_MPI=OFF)
    ExternalProject_Add(ArborX
      SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/ArborX BINARY_DIR ${ARBORX_DIR}/bench-host
      DEPENDS arborx-host BUILD_ALWAYS ON INSTALL_COMMAND ""
      CMAKE_ARGS -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
                 -DArborX_ROOT=${ARBORX_DIR}/host -DKokkos_ROOT=${ARBORX_DIR}/host
                 -DBENCHMARKS_NATIVE=${BENCHMARKS_NATIVE} -DEBGEOMETRY_DIR=${SUBMODULES}/EBGeometry
                 -DMODELS_DIR=${MODELS_DIR} -DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${CMAKE_BINARY_DIR}/bin)

    # With BENCHMARKS_CUDA: Kokkos (CUDA) and ArborX through Kokkos's nvcc_wrapper, over the same C++ compiler and the
    # CUDA compiler found above, for the architecture the GPU benchmark compiles for; then the program ArborXGPU.
    if(BENCHMARKS_CUDA)
      set(arch "${CMAKE_CUDA_ARCHITECTURES}")
      if(arch STREQUAL "native" AND DEFINED CMAKE_CUDA_ARCHITECTURES_NATIVE)
        set(arch "${CMAKE_CUDA_ARCHITECTURES_NATIVE}")
      endif()
      list(GET arch 0 arch)
      string(REGEX MATCH "[0-9]+" arch "${arch}")
      set(KOKKOS_GPU_ARCHS 70 VOLTA70 72 VOLTA72 75 TURING75 80 AMPERE80 86 AMPERE86 87 AMPERE87 89 ADA89 90 HOPPER90
                           100 BLACKWELL100 120 BLACKWELL120)
      list(FIND KOKKOS_GPU_ARCHS "${arch}" i)
      if(i LESS 0)
        message(FATAL_ERROR "BENCHMARKS_ARBORX: no Kokkos architecture for CUDA architecture '${arch}'")
      endif()
      math(EXPR i "${i} + 1")
      list(GET KOKKOS_GPU_ARCHS ${i} KOKKOS_GPU_ARCH)
      # Kokkos's nvcc_wrapper, told which nvcc and which C++ compiler to use: a script that sets them, so that the
      # builds below need no environment of their own (and keep make's job server).
      get_filename_component(CUDA_BIN ${CMAKE_CUDA_COMPILER} DIRECTORY)
      get_filename_component(CUDA_ROOT ${CUDA_BIN} DIRECTORY)
      set(NVCC_WRAPPER ${ARBORX_DIR}/nvcc_wrapper)
      file(WRITE ${NVCC_WRAPPER} "#!/bin/sh\nexport CUDA_ROOT='${CUDA_ROOT}'\n"
                                 "export NVCC_WRAPPER_DEFAULT_COMPILER='${CMAKE_CXX_COMPILER}'\n"
                                 "exec '${SUBMODULES}/kokkos/bin/nvcc_wrapper' \"$@\"\n")
      file(CHMOD ${NVCC_WRAPPER} PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ
                                             WORLD_EXECUTE)
      ExternalProject_Add(kokkos-cuda
        SOURCE_DIR ${SUBMODULES}/kokkos BINARY_DIR ${ARBORX_DIR}/kokkos-cuda INSTALL_DIR ${ARBORX_DIR}/cuda
        CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=${NVCC_WRAPPER} -DCMAKE_CXX_STANDARD=20
                   -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR> -DKokkos_ENABLE_CUDA=ON -DKokkos_ARCH_${KOKKOS_GPU_ARCH}=ON
                   -DKokkos_ENABLE_SERIAL=ON -DCUDAToolkit_ROOT=${CUDA_ROOT})
      ExternalProject_Add(arborx-cuda
        SOURCE_DIR ${SUBMODULES}/ArborX BINARY_DIR ${ARBORX_DIR}/arborx-cuda INSTALL_DIR ${ARBORX_DIR}/cuda
        DEPENDS kokkos-cuda
        CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=${NVCC_WRAPPER} -DKokkos_ROOT=<INSTALL_DIR>
                   -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR> -DARBORX_ENABLE_MPI=OFF)
      ExternalProject_Add(ArborXGPU
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/ArborX BINARY_DIR ${ARBORX_DIR}/bench-cuda
        DEPENDS arborx-cuda BUILD_ALWAYS ON INSTALL_COMMAND ""
        CMAKE_ARGS -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} -DCMAKE_CXX_COMPILER=${NVCC_WRAPPER}
                   -DArborX_ROOT=${ARBORX_DIR}/cuda -DKokkos_ROOT=${ARBORX_DIR}/cuda -DBENCHMARKS_ARBORX_GPU=ON
                   -DBENCHMARKS_ARBORX_CUDA_ARCH=sm_${arch} -DEBGEOMETRY_DIR=${SUBMODULES}/EBGeometry
                   -DMODELS_DIR=${MODELS_DIR} -DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${CMAKE_BINARY_DIR}/bin)
      set(BACKENDS "Serial, OpenMP; CUDA (${KOKKOS_GPU_ARCH}), Serial")
    endif()
    set(BENCHMARK_KOKKOS_JSON "{\"backends\": \"${BACKENDS}\", \"cxx_standard\": 20}")
  else()
    message(STATUS "Skipping ArborX: Submodules/kokkos, Submodules/ArborX or the test models are missing")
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
  \"cuda\": ${BENCHMARK_CUDA_JSON},
  \"kokkos\": ${BENCHMARK_KOKKOS_JSON},
  \"cgal\": ${BENCHMARK_CGAL_JSON},
  \"libigl\": ${BENCHMARK_LIBIGL_JSON}
}
")
