GPU
===

EBGeometry and [cuBQL](https://github.com/NVIDIA/cuBQL) on the same NVIDIA GPU, in float: both are header-only
CUDA libraries, so both are compiled by the same CUDA compiler with the same flags and run on the same device. It is
built only on request (`-DBENCHMARKS_CUDA=ON`, see the top-level README) and needs a CUDA toolkit and an NVIDIA GPU.
It needs `Submodules/EBGeometry`, `Submodules/cuBQL` and `Submodules/common-3d-test-models`.

Each library is compiled in its own translation unit, which includes only its own headers: `CuBQLSide.cu` and
`EBGeometrySide.cu`, behind the common interface of `Sides.hpp`. `main.cu` holds the inputs, the timing and the
checks.

What is measured
----------------

* **Builds** over the nearest-neighbor point clouds (500,000 points, uniform in a cube and on a sphere) and the
  armadillo (`common-3d-test-models`), with every builder each library offers. In primitives per second.
* **Queries on every tree**, so that a reader sees what a quicker build costs in queries and what a better tree
  costs to build:
  * every point's nearest other point and its 8 nearest, in the same Hilbert order for both libraries (as
    `NearestNeighbor`);
  * the closest point on the armadillo, for points in its box and points near its surface (as `MeshSDF`);
  * closest-hit rays on the armadillo, one 1920x1080 camera frame and as many random rays (as `RayTracing`).
* Each time is between two CUDA events around the operation, with the device synchronized before and after; the
  inputs are on the device before any timing. A warm-up, then several repetitions; the libraries take turns, every
  repetition running each configuration once from a rotating start.

Configurations
--------------

| Library | Trees |
|---|---|
| EBGeometry | `PointCloudBVH<float, 4, 4>` built on the device (the baseline for points; target leaf size 64, its default), also by `rebuild()` into a BVH built before; `PointCloudHashGrid<float>` (one point per cell, its default), also by `rebuild()`; `TriMeshSDF<float, 4, 4>` built with each `BVH::Construction` (SAH, the baseline for the mesh; MidpointSplit, CentroidSplit, ClusterSAH, Morton, Nested, Hilbert) on the host and copied to the device, and with `TriMeshSDF::build()`, a Morton tree built on the device from the triangles there; at most 4 groups of 4 triangles per leaf |
| cuBQL | `gpuBuilder` with its default spatial-median split, with SAH and with its edge-length heuristic (ELH); its radix (Morton) and rebinning Morton builders; each at `makeLeafThreshold` 0 (its builders' own choice: one primitive per leaf) and at a tuned leaf size, 32 for the point clouds and 4 for the mesh; and an 8-wide BVH (`gpuBuilder`, points, the nearest point only: its k-nearest search takes a binary BVH) |

**cuBQL's tuned leaf sizes.** cuBQL's documentation leaves the leaf size to the user
(`BuildConfig::makeLeafThreshold`, 0 meaning "leave it to the builder"), so its queries were timed with every
builder at 0, 2, 4, 8, 16, 32 and 64 when this benchmark was written, on an RTX A4000:

* on the point clouds, 32 was the fastest or close to it for both queries, every builder and both clouds;
* on the mesh, the best leaf differs by query (small leaves for rays and for points far from the surface, larger ones
  for points near it); 4 was the best compromise, close to the best leaf in every query.

`--cubql-point-leaves` and `--cubql-mesh-leaves` time other values, to explore on another GPU.

What differs, and how it is handled
-----------------------------------

* **Boxes.** cuBQL builds over boxes: its build time includes the kernel that makes one box per point or triangle,
  which its user would write. EBGeometry builds from the positions or triangles directly.
* **Where a build runs.** EBGeometry's point structures are built on the device. Its `TriMeshSDF` constructions run
  on the host, and the tree is then copied to the device; their time includes the copy, and the result says
  `host build`. `TriMeshSDF::build()` runs on the device, from the triangles already in device memory (with the
  pseudonormals that sign their distances, which the reader computes on the host), as cuBQL's builds start from
  its triangles there.
* **Allocation.** cuBQL's default memory resource keeps freed device memory for the next build, so its repeated
  builds allocate almost nothing. EBGeometry's build into a fresh pool allocates every time; its `rebuild()`
  allocates nothing. Both of EBGeometry's are timed.
* **Memory.** cuBQL's: the nodes, the primitive indices and, for the mesh, the triangles its queries read (the
  points stay the caller's). EBGeometry's: its pool, which holds the tree or grid and its own copy of the points or
  triangles.
* **Extra answers.** EBGeometry's closest point also returns the sign of the distance and the normal there, and its
  closest hit the normal.
* **Written here for cuBQL**, from its documented building blocks and following its samples: the 8 nearest *other*
  points (`findKNN()`'s per-point lambda with the query point skipped) and the closest hit on a triangle mesh
  (`shrinkingRayQuery::forEachPrim()` with `RayTriangleIntersection`). Its maintainers are welcome to correct them.

Checks
------

Every configuration's answers are compared with the baseline's on every query (by distance or `t`: an equal
distance at another index agrees), and a sample against a double-precision brute force: 500 points per cloud, 1,000
mesh queries per set and 2,000 rays per set, plus every query on which any configuration differs from the baseline.
A ray that passes within 4e-6 of the mesh's diagonal of a triangle's edge may be counted by one float test and not by
another; such a difference is accepted (`graze`). Any other difference fails the result.

Running
-------

```bash
build/bin/GPU [--only points|mesh] [--mesh FILE] [--quick] [--reps R] [--json FILE]
```
