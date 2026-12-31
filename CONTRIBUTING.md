Contributing
============

Contributions are welcome: results from your machine, fixes, a better configuration of a library, and new
benchmarks. Everything comes in through a pull request from your fork; `main` is protected and changes only through
pull requests whose CI passes.

Results
-------

Run the suite and submit the file it writes (see "Running" and "Contributing results" in the `README.md`):

```bash
python3 bench.py run
python3 bench.py submit build/results/<file>.json --pr
```

A results pull request adds one file under `results/` and nothing else. CI checks it (a full run of the whole suite, from a
checkout without changes, against a released EBGeometry, with every answer agreeing). Results are published under CC-BY-4.0.

Code
----

* **Open the pull request as a draft**, from a branch of your fork, and fill in the template
  (`.github/pull_request_template.md`). Leave the reviewer checklist unchecked; it is the reviewer's.
* **The same work for every library.** A change to a benchmark keeps the rules in "How the comparisons work" on the
  site: the same inputs, queries, precision and threads for every library; each library at its default and at its
  best documented configuration, as its authors intend; every answer checked against a reference before any time is
  shown. The maintainers of the compared libraries are welcome to correct how theirs is configured.
* **GPUs.** Libraries are compared on a GPU only when they run on the same runtime (CUDA with CUDA, HIP with HIP), on
  the same device, in the same precision, built by the same compiler; each result names the GPU, its driver and the
  toolkit. A library that uses dedicated ray-tracing hardware (OptiX, for example) is a category of its own and is
  not put next to software traversal. Where a library offers several BVH builders, its queries are timed on each
  of its trees, so that a reader sees what a builder costs and what its tree saves.
* **What a change to the work needs:** a benchmark that computes something else raises the suite's version
  (`VERSION`), so that results of different work are never compared.
* **New libraries and new benchmarks** start as an issue, to agree on the comparison before it is built (see
  "Contributing a benchmark" below).
* **Formatting and licensing:** `pre-commit run --all-files` (clang-format with EBGeometry's style, REUSE, codespell).
  pre-commit.ci runs it on every pull request and may push a formatting fix to your branch.
* **Review:** the maintainer reviews every pull request (`CODEOWNERS`). On this repository's own branches,
  `@claude review` in a comment asks Claude for a review; a pull request from a fork is reviewed by its author's own
  Claude, on the fork.
* **CI** builds every benchmark and runs it in quick mode, checks the results files, the formatting and the
  licensing. `CI-passed` is the check that must pass before a merge. `main` keeps a linear history.

Contributing a benchmark
------------------------

A benchmark compares libraries on a task they share: another query, another kind of input, or another library on
an existing task. It is welcome when the comparison is fair and every contributor can run it.

**1. Open an issue first**, saying:

* the task (what every library computes), and why users meet it;
* the libraries, each with its license (it must allow redistribution as a submodule) and how it builds
  (header-only, or with CMake);
* the inputs: generated from a fixed seed, or public files every contributor can get (a submodule, or a download
  with its checksum), never private ones;
* the reference the answers are checked against (a brute force, a closed form, or another library), and which
  differences are acceptable (ties, rounding near an edge);
* each library's configurations: its default, and its best documented one.

Agree on it there before building it: a comparison that is not fair is not worth its run time.

**2. Build it**, copying the nearest existing benchmark (`NearestNeighbor/` for points, `MeshSDF/` for meshes,
`RayTracing/` for rays):

* A folder `<Name>/` with its `main.cpp` and a `README.md` (what it measures, the same work for every library,
  what differs, the submodules it needs).
* `Common/Bench.hpp` gives the common options (`--json`, `--quick`, `--reps`, `--threads`, `--pin-cpu`), the
  timing (a warm-up, then median, min and max), the thread harness, a fixed random sequence (`Bench::Rng`; never the
  standard library's distributions, which differ between platforms), the results (`Bench::Result`, with a
  `Bench::Check` per reference) and the terminal report. Record every parameter that selects code, and mark
  EBGeometry's default configuration as the `baseline`.
* Every library gets the same inputs, queries, precision and threads, on 1 thread and on every thread; converting
  the input to a library's own format is part of its timed build. Give each library its own translation unit when
  their headers could clash or their inlining could reach each other (as `RayTracing/` does).
* A `--quick` mode that runs in seconds (CI runs it), and a full size where one repetition takes at least a few
  milliseconds.
* The comparison library as a submodule under `Submodules/`, pinned to a release or a commit; `add_benchmark()` in
  `CMakeLists.txt` with the submodules it `REQUIRES` (a missing one skips the benchmark); the program in `PROGRAMS`
  and the library in `LIBRARIES` in `bench.py`.
* On the site: a page `Site/comparisons/<task>.rst` (what is compared, the inputs, what differs, how the answers are
  checked), the task in `TASKS` in `Site/_static/bench.js`, a page in `Site/libraries/` for a new library (what it
  is, its authors and license, its configurations), and its row in the table of what each library covers.
* A benchmark that changes the work of an existing one raises the suite's `VERSION`; a new benchmark does too, so
  that runs with and without it are told apart.

**3. Open the pull request** as a draft, with the template's Fairness section filled in, after `python3 bench.py
run --quick` passes with every answer agreeing. Tell the new library's maintainers, so that they can check how it
is configured and described.

Versions
--------

The benchmarks measure EBGeometry's releases only. A daily workflow opens a pull request when a new release is out
and the benchmarks build and agree against it; the maintainer closes and reopens it to start CI (a pull request
opened by a workflow does not start CI by itself), and merges it once CI passes.

License
-------

Code: GPL-3.0-or-later. Contributed results: CC-BY-4.0.
