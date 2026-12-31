EBGeometry-benchmarks
======================

**The results: https://ebgeometry.github.io/EBGeometry-benchmarks/** · EBGeometry:
[documentation](https://ebgeometry.github.io/EBGeometry/), [repository](https://github.com/EBGeometry/EBGeometry)

Reproducible micro-benchmarks that put [EBGeometry](https://github.com/EBGeometry/EBGeometry)'s geometry
queries next to other open-source libraries on tasks they have in common, so a reader can see how
the tradeoffs play out and re-run the measurements on their own hardware. The point is the
methodology and the cross-checks, not a scoreboard — numbers vary widely across machines, compilers,
and ISAs, so each result records the machine and the build it was measured on, and a comparison is made
between libraries on the same machine. Anyone can run the suite and contribute their results (see
"Contributing results" below).

This is a standalone companion repository, not part of the main EBGeometry repository: the
comparison libraries below have their own build systems, release cadences, and licenses, so they
are kept out of EBGeometry's own history and CI. Every benchmark result is cross-checked against a
brute-force / independent baseline, so a wrong answer shows up as a mismatch — correctness is the
part that transfers across machines even when the timings do not.

* [`NearestNeighbor/`](NearestNeighbor/README.md) — every point's 1 and 8 nearest neighbors in a point cloud:
  EBGeometry's `PointCloudBVH`/`PointCloudHashGrid` vs
  [nanoflann](https://github.com/jlblancoc/nanoflann),
  [picoflann](https://github.com/rmsalinas/picoflann),
  [kd3](https://github.com/KaruroChori/kd3), and, in builds with CGAL, [CGAL](https://www.cgal.org)'s
  `Orthogonal_k_neighbor_search`.
* [`MeshSDF/`](MeshSDF/README.md) — closest-point on a triangle mesh: EBGeometry's `TriMeshSDF` vs
  [fcpw](https://github.com/rohan-sawhney/fcpw),
  [TriangleMeshDistance](https://github.com/InteractiveComputerGraphics/TriangleMeshDistance), in builds with
  CGAL, CGAL's `AABB_tree`, unsigned and signed (with `Side_of_triangle_mesh`), and, in builds with libigl,
  [libigl](https://libigl.github.io)'s `igl::AABB`, unsigned and signed by each of `igl::signed_distance`'s sign
  methods. Every library's sign is also compared with a referee's: CGAL's exact inside test on a mesh CGAL certifies
  closed and free of self-intersections, libigl's generalized winding number on any other.
* [`RayTracing/`](RayTracing/README.md) — closest-hit rays on a triangle mesh: EBGeometry's
  `TriMeshSDF` (`firstHit()`) vs [tinybvh](https://github.com/jbikker/tinybvh)'s binary and wide CPU
  BVHs, in builds with CGAL, CGAL's `AABB_tree` (`first_intersection()`), and, in builds with libigl, libigl's
  `igl::AABB` (`intersect_ray()`), coherent and incoherent rays, on one thread and all threads.
* [`GPU/`](GPU/README.md) — the same tasks on an NVIDIA GPU, with BVH builds: EBGeometry vs
  [cuBQL](https://github.com/NVIDIA/cuBQL), every builder of each, the queries timed on every tree. Built only on
  request (`-DBENCHMARKS_CUDA=ON`).
* [`ArborX/`](ArborX/README.md) — nearest neighbors, radius search and closest-hit rays on
  [Kokkos](https://github.com/kokkos/kokkos): EBGeometry vs [ArborX](https://github.com/arborx/ArborX), on the CPU
  (Kokkos Serial and OpenMP) and on an NVIDIA GPU (Kokkos CUDA), in float and double. Built only on request
  (`-DBENCHMARKS_ARBORX=ON`).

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
```

A benchmark whose comparison library is not checked out is skipped, with a message. Each folder's
`README.md` says what it measures and which submodules it needs.

The GPU benchmark needs a CUDA toolkit and an NVIDIA GPU, and is built only on request; the CUDA architecture
defaults to the local GPU's (`-DCMAKE_CUDA_ARCHITECTURES=86`, say, to choose another):

```bash
cmake -S . -B build -DBENCHMARKS_CUDA=ON
cmake --build build --parallel
```

On a GPU, libraries are compared only when they run on the same runtime (CUDA with CUDA), device, precision and
compiler; each GPU result names the GPU, its driver and the toolkit, and is never compared with a CPU result.

The ArborX benchmark is built only on request too. It compiles Kokkos and ArborX from their submodules into
`build/arborx/` first (with `-DBENCHMARKS_CUDA=ON`, also Kokkos's CUDA backend, through its `nvcc_wrapper`):

```bash
cmake -S . -B build -DBENCHMARKS_ARBORX=ON [-DBENCHMARKS_CUDA=ON]
cmake --build build --parallel
```

CGAL joins the CPU benchmarks on request too (`NearestNeighbor`, `MeshSDF` and `RayTracing` then also run it). It
is a submodule (`Submodules/cgal`, a release), and needs Boost's headers, which the build downloads at a pinned release
into `build/cgal/` and checks against its published checksum; nothing is installed, and GMP is not needed (CGAL's
exact number types are then Boost.Multiprecision's, on every machine). CGAL's code is compiled in translation units of
its own, with the flags its CMake configuration asks for, so that the other libraries are compiled exactly as
without it:

```bash
git submodule update --init Submodules/cgal
cmake -S . -B build -DBENCHMARKS_CGAL=ON
cmake --build build --parallel
```

The CGAL packages used (the AABB tree, Polygon Mesh Processing, spatial searching) are under the GPL-3.0-or-later (or
a commercial license from GeometryFactory). The suite contains no CGAL code and distributes no binaries: CGAL is
built locally, on the machine that runs the benchmarks.

libigl joins `MeshSDF` and `RayTracing` on request too, header-only, from two submodules: `Submodules/libigl` (a
release) and `Submodules/eigen` (the Eigen release that libigl's own build fetches; the Eigen that fcpw brings is not
used for it). Only libigl's core is used, never its `igl::copyleft` or other optional modules. libigl's code is
compiled in translation units of its own, with the same flags as the others', with Eigen's namespace renamed there
(so that its Eigen and fcpw's never meet in one program) and `IGL_PARALLEL_FOR_FORCE_SERIAL` (so that it starts no
threads of its own: the suite's harness runs its queries):

```bash
git submodule update --init Submodules/libigl Submodules/eigen
cmake -S . -B build -DBENCHMARKS_LIBIGL=ON
cmake --build build --parallel
```

libigl's core is under the MPL-2.0 (a few of the files it includes are under the MIT license, and one is in the
public domain), and so is Eigen (one of its headers used here is under the Apache-2.0); both are compatible with the
suite's GPL-3.0-or-later. The suite contains no libigl or Eigen code: both are submodules.

Running
-------

```bash
python3 bench.py run --quick     # about a minute: checks that everything builds, runs and agrees
python3 bench.py run             # the full suite, a few minutes on a desktop
python3 bench.py report build/results/<file>.json
```

`run` runs every benchmark (each also runs on its own: `build/bin/<Name> --help`), prints a table per task,
and writes one results file in `build/results/`: the results, and what is needed to compare them (the
machine, the build, the libraries' versions; see [`Docs/ResultsFormat.md`](Docs/ResultsFormat.md)). For each
task the table shows every library's throughput on one thread and on every thread, and its ratio to
EBGeometry's default configuration (the baseline, marked `*`), with whether its answers agreed with the
reference. Close other programs first: the run records the machine's load, and a busy machine measures
slower and noisier. `--pin-cpu C` pins the single-thread runs to one CPU (on a hybrid CPU, a performance
core).

Contributing results
--------------------

```bash
python3 bench.py submit build/results/<file>.json        # copies it into results/<suite version>/
python3 bench.py submit build/results/<file>.json --pr   # and opens the pull request from your fork (gh)
```

A full run of the whole suite (not `--only`), from a checkout without changes, whose answers all agree, can be
contributed; a full run refuses to start when a benchmark that is not optional is not built. Contribute it by a pull
request that adds its file under `results/`. CI checks the file (`python3 bench.py validate`). The results, the
description of the machine and, if you choose, your GitHub account are published on the benchmark site;
nothing names you or your computer otherwise (no hostname, username or paths). `--github ''` leaves the
account out. To have results removed, open an issue or a pull request that deletes the file.
Contributed results are published under [CC-BY-4.0](LICENSES/CC-BY-4.0.txt): anyone may reuse them, naming
where they come from.

The site
--------

The results are published at https://ebgeometry.github.io/EBGeometry-benchmarks/, generated from
`results/` by `.github/workflows/site.yml` on every push to `main`. It is a Sphinx site (`Site/`) with
EBGeometry's theme; the charts and tables are drawn in the browser from the data `Site/generate.py` writes. To
build it locally, with your own results shown beside the contributed ones:

```bash
python3 -m pip install -r Site/requirements.txt
BENCH_EXTRA_RESULTS=build/results/<file>.json sphinx-build -E Site Site/_build/html
```

Contributing a benchmark
------------------------

New benchmarks are welcome: another query, another kind of input, or another library on a task already here.
Start with an issue that describes the comparison; `CONTRIBUTING.md` lists what a benchmark needs and every step.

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

`.github/workflows/CI.yml` fetches every submodule, builds every benchmark and runs it in quick mode, and
checks every file under `results/`. A failure means a benchmark stopped building, crashed, or found answers
that disagree, against the pinned EBGeometry release, or that a results file cannot be accepted; the
timings of a shared runner are not results.

Thank you
---------

Every library compared here is excellent work, shared freely by its authors: nanoflann (Jose Luis Blanco-Claraco,
from FLANN by Marius Muja and David G. Lowe), picoflann (rmsalinas), kd3 (KaruroChori), fcpw (Rohan Sawhney),
TriangleMeshDistance (José Antonio Fernández Fernández, RWTH Aachen), tinybvh (Jacco Bikker), cuBQL (NVIDIA),
ArborX (Andrey Prokopenko, Daniel Arndt, Damien Lebrun-Grandié, Bruno Turcksin and its other authors), on Kokkos, and
CGAL (the CGAL Open Source Project; its AABB tree by Pierre Alliez, Stéphane Tayeb and Camille Wormser, its spatial
searching by Hans Tangelder and Andreas Fabri, its Polygon Mesh Processing by Sébastien Loriot, Jane Tournois, Ilker
O. Yaz and their co-authors), and libigl (led by Alec Jacobson and Daniele Panozzo, with Christian Schüller, Olga
Diamanti, Qingnan Zhou, Sebastian Koch, Jeremie Dumas, Amir Vaxman, Nico Pietroni, Stefan Brugger, Kenshi Takayama,
Wenzel Jakob, Nikolas De Giorgis, Luigi Rocca, Leonardo Sacht, Kevin Walliman, Olga Sorkine-Hornung, Teseo Schneider
and others), on Eigen (Gaël Guennebaud, Benoît Jacob and its other authors).
They are here because they are among the best at what they do. Their maintainers are welcome to correct how each is
configured or described: open an issue or a pull request.

License
-------

GPL-3.0-or-later, matching EBGeometry; see `LICENSE`. The contributed results under `results/` are CC-BY-4.0
(`LICENSES/CC-BY-4.0.txt`). The comparison libraries under `Submodules/`
carry their own licenses; CGAL's packages used here are GPL-3.0-or-later (see "Building"), and Boost, which the CGAL
build downloads, is under the Boost Software License; libigl's core and Eigen are MPL-2.0 (see "Building").
