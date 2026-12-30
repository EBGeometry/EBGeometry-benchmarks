ArborX
======

EBGeometry and [ArborX](https://github.com/arborx/ArborX), a performance-portable geometric search library on
[Kokkos](https://github.com/kokkos/kokkos), on the same queries, in float and in double:

* every point's 1 and 8 nearest *other* points, on `NearestNeighbor`'s clouds (500,000 points, 50,000 with
  `--quick`, uniform in a cube and on a sphere), queries in Hilbert order;
* every point's other points within a radius, counted and their indices summed, on the same clouds (the radius at
  which a point has 32 neighbors on average at the cloud's density);
* closest-hit rays on `RayTracing`'s scene (the armadillo by default), one camera frame (1920x1080, 640x360 with
  `--quick`) and as many random rays.

It is built only on request, `-DBENCHMARKS_ARBORX=ON`, and needs `Submodules/kokkos`, `Submodules/ArborX`,
`Submodules/EBGeometry` and `Submodules/common-3d-test-models`. The build compiles Kokkos and ArborX from the
submodules into `build/arborx/` first, then this folder as a project of its own against them (ArborX needs Kokkos's
compiler setup and C++20, which the other benchmarks do not get, so they are compiled exactly as without it):

```bash
git submodule update --init Submodules/kokkos Submodules/ArborX
cmake -S . -B build -DBENCHMARKS_ARBORX=ON                       # the CPU program, ArborX
cmake -S . -B build -DBENCHMARKS_ARBORX=ON -DBENCHMARKS_CUDA=ON  # and the GPU program, ArborXGPU
cmake --build build --parallel
```

Two programs, from the same sources:

* `ArborX`, on the CPU: Kokkos with its Serial and OpenMP backends, compiled by the same C++ compiler as the other
  benchmarks, for the machine. Each query runs on one thread (EBGeometry on the calling thread, ArborX on
  `Kokkos::Serial`) and on every hardware thread (EBGeometry through the suite's thread harness, ArborX on
  `Kokkos::OpenMP` with as many threads). Leave `OMP_PROC_BIND` and `OMP_PLACES` unset: the OpenMP runtime then binds
  the calling thread, and EBGeometry's threads, which it starts, inherit that binding (the program warns).
* `ArborXGPU`, on an NVIDIA GPU: Kokkos with its CUDA backend, for the architecture the GPU benchmark compiles for,
  through Kokkos's `nvcc_wrapper`; EBGeometry's side is compiled as CUDA by the same nvcc. Each time is between two
  CUDA events around the operation, the device synchronized before and after, the inputs already on the device.

Each library is compiled in its own translation unit, which includes only its own headers: `EBGeometrySide.cpp`
(C++17) and `ArborXSide.cpp` (C++20, with Kokkos's flags), behind the interface of `Sides.hpp`. `main.cpp` holds the
inputs, the timing and the checks. The libraries take turns: every timed repetition runs each configuration once,
from a rotating start. The results are tasks of their own (`kokkos-...` on the CPU, `gpu-kokkos-...` on the GPU),
each compared with the EBGeometry baseline measured in the same program.

Configurations
--------------

| Library | Configuration | What it is |
|---|---|---|
| EBGeometry | `PointCloudBVH` | K = 4, W = 4, target leaf size 64: its defaults, the baseline for points |
| EBGeometry | `PointCloudHashGrid` | one point per cell, its default |
| EBGeometry | `PointCloudHashGrid, cell = radius` | radius search only: cells the size of the radius, the 27-cell search |
| EBGeometry | `TriMeshSDF` | K = 4, W = 4, binned SAH, at most 4 groups of 4 triangles per leaf: the baseline for rays; on the GPU built on the host and copied (*host build*) |
| EBGeometry | `TriMeshSDF, device build` | GPU only: `TriMeshSDF::build()`, a Morton tree built on the device |
| ArborX | `BVH, callback` | `BoundingVolumeHierarchy` over `attach_indices(points)` (its default construction); `bvh.query(space, predicates, callback)` with its default traversal policy, which sorts the queries first |
| ArborX | `BVH, callback, unsorted` | the same with `TraversalPolicy().setPredicateSorting(false)`: the queries are already in Hilbert order |
| ArborX | `BVH, values and offsets` | `bvh.query(space, predicates, values, offsets)`, its basic interface: every result is stored |
| ArborX | `BVH, closest hit written here` | rays: see below; default traversal policy |
| ArborX | `BVH, closest hit written here, unsorted` | the same, predicate sorting off |

ArborX's predicates are generated on the fly through `AccessTraits`, as its examples do: `nearest(point, k + 1)`
(its nearest query cannot leave the query point out, so the point itself is dropped, as for nanoflann and picoflann),
`intersects(Sphere{point, radius})` and `ordered_intersects(ray)`. On the CPU its builds are timed on both backends;
EBGeometry builds on one thread.

**Written here for ArborX: the closest hit.** ArborX 2.1 has no closest-hit query for triangles: there is no distance
from a ray to a triangle, so neither its nearest nor its ordered ray query takes triangles as the BVH's values. What
it documents for rays is `ordered_intersects(ray)` over boxes, with a callback called leaf by leaf in the order the
ray enters each leaf box (its `examples/raytracing`). The closest hit here is a BVH over the triangles' boxes
(computed in the timed build), `ordered_intersects(ray)`, and a callback that tests the leaf's triangle with a
two-sided Möller–Trumbore test and stops the traversal (`CallbackTreeTraversalControl::early_exit`) at the first leaf
box entered beyond the closest hit so far: no later leaf can hold a closer hit. ArborX's maintainers are welcome to
correct it, or how ArborX is configured: open an issue or a pull request.

**Not used: ArborX's own ray–triangle test.** `intersection(Ray, Triangle)` (a watertight test after Woop et al.)
compares its normalized edge functions with fixed epsilons, the same in float and in double. For a triangle that is
small next to its distance from the ray's origin, or seen at a grazing angle, it reports hits on triangles the ray
passes outside of, by up to a large part of an edge: on every scene tried (the armadillo, the dragon, Sponza), in
both precisions, its answers disagreed with a double-precision brute force on rays that pass clearly outside the
triangle it reports, while the Möller–Trumbore test agreed with the brute force up to grazing rays.

What differs
------------

* ArborX's sphere test compares a distance with the radius, EBGeometry's a squared distance with the squared radius:
  a point within rounding of the radius may be counted by one and not the other (an accepted difference).
* EBGeometry's closest hit also returns the normal; its time includes it.
* ArborX's rays are built once, untimed, as its `Ray` type (whose constructor normalizes the direction in double).
* Memory is reported for EBGeometry (its pool) only; ArborX does not report its BVH's.

Checks
------

Every configuration's answers are compared with the baseline's on every query, and a sample with a double-precision
brute force (500 points per cloud, 2,000 rays per set), plus every query on which a configuration differs from the
baseline. Accepted differences: two points at the same distance (rounding), a point at the radius, a ray grazing a
triangle's edge (within 4e-6 of the scene's diagonal in float), and a ray passing just outside a sliver triangle that
EBGeometry's widened test counts. Anything else fails the result.

Running
-------

```bash
build/bin/ArborX [--only points|rays] [--scene FILE] [--warn] [--camera outside|inside] [--quick] [--reps R] [--threads N] [--pin-cpu C] [--json FILE]
build/bin/ArborXGPU [same options]
```

`bench.py run` runs both when they are built.
