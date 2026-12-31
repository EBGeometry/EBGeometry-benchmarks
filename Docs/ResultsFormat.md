Results format
==============

`python3 bench.py run` writes one JSON file per run. A contributed file lives in `results/<suite version>/`,
named `<date>-<machine id>-<run id>.json`, and `python3 bench.py validate` checks it (CI runs that on every
pull request).

Top level
---------

| Field | What it holds |
|---|---|
| `schema` | The format's version: `2` (it added the GPU fields below; files of version `1` are still accepted, and their results ran on the CPU). |
| `suite` | `version` (the `VERSION` file: a change to what a benchmark computes raises it, so that results of different work are never compared), `commit`, and `dirty` (the checkout had changes; such a run cannot be contributed). |
| `run` | `date` (UTC), `mode` (`full`, or `quick`, which measures nothing and cannot be contributed), `only` (the benchmarks chosen with `--only`, whose results cannot be contributed; `null` for the whole suite), `duration_s`, `threads` (of the multi-threaded runs), `pinned_cpu`, and `conditions` before and after the run: `load` (1-minute load average), `governor`, `turbo`. |
| `contributor` | `github` (the account named on the site; optional, filled in by `bench.py submit` from `gh`), `label` (an optional name for the machine). |
| `machine` | `id` (a hash of the hardware: the same CPU, core count, memory and GPUs give the same id), `os`, `cpu` (`model`, `vendor`, `arch`, `cores`, `threads`, `hybrid`, `max_mhz`, `isa`, `cache_kb` as totals), `memory_gb`, `gpus` (`name`, `driver`, `memory_gb`, `compute_capability`). |
| `build` | `compiler` (`id`, `version`), `flags`, `build_type`, `native`, `cmake`, `fcpw_simd_width`, `cuda`: `null` for a build without the GPU benchmark, otherwise its CUDA `compiler` (`id`, `version`), `toolkit`, `architectures` and `flags`; `kokkos`: `null` for a build without the ArborX benchmark, otherwise its Kokkos `backends` and `cxx_standard`; `cgal`: `null` for a build without CGAL (`-DBENCHMARKS_CGAL=ON`), otherwise the `boost` version its headers came from and its `exact_number_type`; and `libigl`: `null` for a build without libigl (`-DBENCHMARKS_LIBIGL=ON`), otherwise `header_only` (`true`) and `parallel_for` (`serial`: `IGL_PARALLEL_FOR_FORCE_SERIAL`, so that libigl starts no threads of its own) (`kokkos`, `cgal` and `libigl` are absent in older files). |
| `libraries` | For each library: `version` (a release tag where there is one) and `commit`. EBGeometry's must be a release, `vMAJOR.MINOR.PATCH`. |
| `results` | The list below. |

Nothing that names a person or a computer is collected: no hostname, username, file paths, IP address or
serial numbers.

A result
--------

One library, in one configuration, doing one query on one input.

| Field | What it holds |
|---|---|
| `benchmark` | The task: `nearest-neighbor`, `closest-point`, `closest-hit` on the CPU; `gpu-build`, `gpu-nearest-neighbor`, `gpu-closest-point`, `gpu-closest-hit` on a GPU; and the ArborX benchmark's, each with its own EBGeometry baseline: `kokkos-nearest-neighbor`, `kokkos-radius`, `kokkos-closest-hit` on the CPU, `gpu-kokkos-nearest-neighbor`, `gpu-kokkos-radius`, `gpu-kokkos-closest-hit` on a GPU. |
| `input` | `name`, `size` (points or triangles), `seed`. |
| `query`, `queries`, `unit` | The query (`nearest-k8`, `within-r32`, `closest-point-shell`, `closest-hit-incoherent`, ...), how many, and what the throughput counts (`queries`, `rays`). |
| `precision` | `float` or `double`. |
| `device` | `cpu` or `gpu`: where the queries (or the build) ran. Absent in schema 1, meaning `cpu`. |
| `contender`, `configuration` | The library, and its configuration: `name` and the `params` that select code. |
| `baseline` | `true` for EBGeometry's default configuration, which the others are compared with. |
| `build_ms` | Build times: `threads` (1, or the library's own threaded build; 0 for a build on the GPU), `median`, `min`, `max`. |
| `throughput` | Per thread count (1 and the run's `threads`; for a GPU result, one entry at `threads` 0, the whole device): `median`, `min`, `max`, in `unit` per second. A `gpu-build` result's throughput is primitives built per second. |
| `memory_bytes` | The structure's memory, where the library reports it; otherwise `null`. |
| `answers` | `status`: `ok` (no mismatches), `explained` (only mismatches of accepted classes, such as a grazing ray), `fail` (any other); and `checks`, each with its `reference` (`brute-force`, or another library), `checked`, `mismatches`, `unexplained` and the `explained` classes with their counts. |

Each number is the median of the timed repetitions that follow one untimed warm-up, with their minimum
and maximum.

What is compared
----------------

Results with the same `benchmark`, `input`, `query`, `precision` and thread count are comparable. A GPU result
is never compared with a CPU result: the tasks differ (`gpu-...`), and a GPU result is compared only with the
baseline of the same run, on the same device, built by the same CUDA compiler. The site
compares each configuration with the `baseline` result **of the same run**: absolute rates from different
machines are not comparable, but the ratio on one machine is. A result whose answers `fail` is shown, and
never compared.
