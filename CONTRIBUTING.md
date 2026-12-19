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

A results pull request adds one file under `results/` and nothing else. CI checks it (a full run, from a checkout
without changes, against a released EBGeometry, with every answer agreeing). Results are published under CC-BY-4.0.

Code
----

* **Open the pull request as a draft**, from a branch of your fork, and fill in the template
  (`.github/pull_request_template.md`). Leave the reviewer checklist unchecked; it is the reviewer's.
* **The same work for every library.** A change to a benchmark keeps the rules in "How the comparisons work" on the
  site: the same inputs, queries, precision and threads for every library; each library at its default and at its
  best documented configuration, as its authors intend; every answer checked against a reference before any time is
  shown. The maintainers of the compared libraries are welcome to correct how theirs is configured.
* **What a change to the work needs:** a benchmark that computes something else raises the suite's version
  (`VERSION`), so that results of different work are never compared.
* **New libraries and new benchmarks** start as an issue, to agree on the comparison before it is built.
* **Formatting and licensing:** `pre-commit run --all-files` (clang-format with EBGeometry's style, REUSE, codespell).
  pre-commit.ci runs it on every pull request and may push a formatting fix to your branch.
* **Review:** the maintainer reviews every pull request (`CODEOWNERS`). On this repository's own branches,
  `@claude review` in a comment asks Claude for a review; a pull request from a fork is reviewed by its author's own
  Claude, on the fork.
* **CI** builds every benchmark and runs it in quick mode, checks the results files, the formatting and the
  licensing. `CI-passed` is the check that must pass before a merge. `main` keeps a linear history.

Versions
--------

The benchmarks measure EBGeometry's releases only. A daily workflow opens a pull request when a new release is out
and the benchmarks build and agree against it; the maintainer merges it.

License
-------

Code: GPL-3.0-or-later. Contributed results: CC-BY-4.0.
