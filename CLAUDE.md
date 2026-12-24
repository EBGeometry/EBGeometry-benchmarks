# CLAUDE.md

Guidance for Claude Code (or any agent) working in EBGeometry-benchmarks: cross-library benchmarks that users run and
contribute, and the site that shows them. `CONTRIBUTING.md` states the rules for every contributor; this file adds
how an agent works here. EBGeometry's own `CLAUDE.md` (github.com/EBGeometry/EBGeometry) holds the general
conventions this repository follows too; where the two differ, this file applies here.

## Never, whatever is asked

* Merge a pull request, delete a branch (local or remote), or force-push `main`. Merging and deleting are for a human.
* Create a branch, a worktree, a pull request or another spin-off without the maintainer's explicit approval.
* Write an `**Accepted:**`-style acceptance, a result, or a contributor's name that the maintainer or contributor did
  not give.

## How work is done

* **Worktrees:** each branch is developed in `../EBGeometry-benchmarks.worktrees/<branch>`, never in the repository
  root; removing a worktree needs the maintainer's permission.
* **Pull requests** open as drafts, follow `.github/pull_request_template.md`, and carry labels from the existing set
  (`gh label list`; never a new label). A pull request is handed to the maintainer when CI's `CI-passed` is green on
  its final head, the last `@claude review` has no blocking finding, and the README, the benchmark's README and the
  site describe the final state. It is marked ready only when the maintainer asks.
* **Pushing:** only after checking that no rebase is in progress, the worktree is clean and the remote has not moved
  (`--force-with-lease` when forcing a feature branch). Stage files by explicit path.
* **Fixes go into the lowest pull request** of a stack.

## The benchmarks

* **Fairness first** (the rules in `CONTRIBUTING.md` and on the site): the same work for every library, each at its
  default and its best documented configuration, every answer checked before a time is shown. The other libraries
  are excellent work, and are described and thanked as such.
* **Timed runs need a quiet machine**: the maintainer's go, nothing else running. A quick run (`bench.py run
  --quick`) checks and measures nothing; never quote its timings as results.
* **EBGeometry versions only**: `Submodules/EBGeometry` is at a release tag, never `main`.
* **GPU comparisons on the same footing only**: libraries are compared on a GPU only on the same runtime (CUDA with
  CUDA, HIP with HIP), the same device, the same precision and the same compiler, each result naming the GPU, driver
  and toolkit; dedicated ray-tracing hardware (OptiX) is a category of its own. Every builder a library offers is
  timed, and the queries are timed on each of its trees. EBGeometry's GPU runs are also compared with its own CPU runs.
* **Public inputs only**, so that every contributor can run every benchmark.
* American English; no measured numbers in READMEs or site text (the data shows them).
