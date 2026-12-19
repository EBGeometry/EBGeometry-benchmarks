EBGeometry-benchmarks
======================

Reproducible micro-benchmarks that put [EBGeometry](https://github.com/EBGeometry/EBGeometry)'s geometry
queries next to other open-source libraries on tasks they have in common, so a reader can see how
the tradeoffs play out and re-run the measurements on their own hardware. The point is the
methodology and the cross-checks, not a scoreboard — numbers vary widely across machines, compilers,
and ISAs, so the tables in each folder's `README.md` are illustrative single-machine snapshots
rather than definitive results.

This is a standalone companion repository, not part of the main EBGeometry repository: the
comparison libraries below have their own build systems, release cadences, and licenses, so they
are kept out of EBGeometry's own history and CI. Every benchmark result is cross-checked against a
brute-force / independent baseline, so a wrong answer shows up as a mismatch — correctness is the
part that transfers across machines even when the timings do not.

* [`NearestNeighbor/`](NearestNeighbor/README.md) — all-nearest-neighbor on a point cloud:
  EBGeometry's `PointCloudBVH`/`PointCloudHashGrid` vs
  [nanoflann](https://github.com/jlblancoc/nanoflann),
  [picoflann](https://github.com/rmsalinas/picoflann), and
  [kd3](https://github.com/KaruroChori/kd3).
* [`MeshSDF/`](MeshSDF/README.md) — closest-point on a triangle mesh: EBGeometry's `TriMeshSDF` vs
  [fcpw](https://github.com/rohan-sawhney/fcpw) and
  [TriangleMeshDistance](https://github.com/InteractiveComputerGraphics/TriangleMeshDistance).
* [`RayTracing/`](RayTracing/README.md) — closest-hit rays on a triangle mesh: EBGeometry's
  `TriMeshSDF` (`firstHit()`) vs [tinybvh](https://github.com/jbikker/tinybvh)'s binary and wide CPU
  BVHs, coherent and incoherent rays, on one thread and all threads.

Cloning
-------

```bash
git clone --recurse-submodules git@github.com:EBGeometry/EBGeometry-benchmarks.git
```

All dependencies — EBGeometry itself and every comparison library — are pinned as git submodules
under `Submodules/`. If cloned without `--recurse-submodules`, run
`git submodule update --init --recursive` afterward. `Submodules/EBGeometry` is at an EBGeometry
release (see "Keeping EBGeometry up to date" below); every other submodule is pinned to a fixed commit
and only bumped by hand when a comparison library needs updating.

Building
--------

One CMake build (CMake 3.22 or later, a C++23 compiler for kd3) builds every benchmark, compiled for the
machine it runs on (`-march=native`; `-DBENCHMARKS_NATIVE=OFF` turns that off):

```bash
cmake -S . -B build
cmake --build build --parallel
build/bin/NearestNeighbor
build/bin/MeshSDF
build/bin/RayTracing
```

A benchmark whose comparison library is not checked out is skipped, with a message. Each folder's
`README.md` says what it measures and which submodules it needs.

Keeping EBGeometry up to date
------------------------------

The benchmarks measure EBGeometry's releases only, so that every result names a version
(`vMAJOR.MINOR.PATCH`) a reader can install. A daily workflow (`.github/workflows/bump-ebgeometry.yml`)
looks for a release newer than the pinned one and, if there is one, builds and runs every benchmark
against it first. Only if that succeeds does it move the submodule to the new release and push. A
release the benchmarks no longer build against is never pinned: the workflow run fails instead (visible
in the Actions tab), and the benchmarks are ported by hand.

CI
--

`.github/workflows/CI.yml` fetches every submodule, compiles each benchmark, and runs it (unlike
EBGeometry's own CI, which only compiles these as an external smoke test). A run failure here means
a benchmark stopped building, crashed, or found answers that disagree, against the pinned EBGeometry
release — not a performance
regression; read the job log for the printed cross-check output if you want the numbers.

License
-------

GPL-3.0-or-later, matching EBGeometry; see `LICENSE`. The comparison libraries under `Submodules/`
carry their own licenses.
