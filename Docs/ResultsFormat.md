Results format
==============

`python3 bench.py run` writes one JSON file per run. A contributed file lives in `results/<suite version>/`,
named `<date>-<machine id>-<run id>.json`, and `python3 bench.py validate` checks it (CI runs that on every
pull request).

Top level
---------

| Field | What it holds |
|---|---|
| `schema` | The format's version: `1`. |
| `suite` | `version` (the `VERSION` file: a change to what a benchmark computes raises it, so that results of different work are never compared), `commit`, and `dirty` (the checkout had changes; such a run cannot be contributed). |
| `run` | `date` (UTC), `mode` (`full`, or `quick`, which measures nothing and cannot be contributed), `duration_s`, `threads` (of the multi-threaded runs), `pinned_cpu`, and `conditions` before and after the run: `load` (1-minute load average), `governor`, `turbo`. |
| `contributor` | `github` (the account named on the site; optional, filled in by `bench.py submit` from `gh`), `label` (an optional name for the machine). |
| `machine` | `id` (a hash of the hardware: the same CPU, core count, memory and GPUs give the same id), `os`, `cpu` (`model`, `vendor`, `arch`, `cores`, `threads`, `hybrid`, `max_mhz`, `isa`, `cache_kb` as totals), `memory_gb`, `gpus` (`name`, `driver`, `memory_gb`). |
| `build` | `compiler` (`id`, `version`), `flags`, `build_type`, `native`, `cmake`, `fcpw_simd_width`. |
| `libraries` | For each library: `version` (a release tag where there is one) and `commit`. EBGeometry's must be a release, `vMAJOR.MINOR.PATCH`. |
| `results` | The list below. |

Nothing that names a person or a computer is collected: no hostname, username, file paths, IP address or
serial numbers.

A result
--------

One library, in one configuration, doing one query on one input.

| Field | What it holds |
|---|---|
| `benchmark` | The task: `nearest-neighbor`, `closest-point`, `closest-hit`. |
| `input` | `name`, `size` (points or triangles), `seed`. |
| `query`, `queries`, `unit` | The query (`nearest-k8`, `closest-point-shell`, `closest-hit-incoherent`, ...), how many, and what the throughput counts (`queries`, `rays`). |
| `precision` | `float` or `double`. |
| `contender`, `configuration` | The library, and its configuration: `name` and the `params` that select code. |
| `baseline` | `true` for EBGeometry's default configuration, which the others are compared with. |
| `build_ms` | Build times: `threads` (1, or the library's own threaded build), `median`, `min`, `max`. |
| `throughput` | Per thread count (1 and the run's `threads`): `median`, `min`, `max`, in `unit` per second. |
| `memory_bytes` | The structure's memory, where the library reports it; otherwise `null`. |
| `answers` | `status`: `ok` (no mismatches), `explained` (only mismatches of accepted classes, such as a grazing ray), `fail` (any other); and `checks`, each with its `reference` (`brute-force`, or another library), `checked`, `mismatches`, `unexplained` and the `explained` classes with their counts. |

Each number is the median of the timed repetitions that follow one untimed warm-up, with their minimum
and maximum.

What is compared
----------------

Results with the same `benchmark`, `input`, `query`, `precision` and thread count are comparable. The site
compares each configuration with the `baseline` result **of the same run**: absolute rates from different
machines are not comparable, but the ratio on one machine is. A result whose answers `fail` is shown, and
never compared.
