#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""Run the benchmarks, show their results, check results files, and contribute them.

    python3 bench.py run [--quick] [--threads N] [--pin-cpu C] [--only NAME,...] [--label TEXT]
    python3 bench.py report FILE
    python3 bench.py validate FILE...
    python3 bench.py submit FILE [--github HANDLE] [--pr]

`run` runs every benchmark program of the build (build/bin; build it first, see README.md), adds what the
results need to be compared (the machine, the build, the libraries' versions) and writes one results file.
Nothing is collected that identifies a person or a computer: no hostname, username, paths or serial
numbers. The format is described in Docs/ResultsFormat.md. Standard library only.
"""

import argparse
import datetime
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

ROOT = os.path.dirname(os.path.abspath(__file__))
SCHEMA = 2
# Schema 1 files (before the GPU benchmark) are still read and accepted: a result without a device ran on the CPU.
ACCEPTED_SCHEMAS = (1, 2)
REPOSITORY = "EBGeometry/EBGeometry-benchmarks"

# The benchmark programs, in the order they run.
PROGRAMS = ["NearestNeighbor", "MeshSDF", "RayTracing", "GPU", "ArborX", "ArborXGPU"]

# Programs built only on request (GPU: with -DBENCHMARKS_CUDA=ON; ArborX: with -DBENCHMARKS_ARBORX=ON, and ArborXGPU
# with both): not built is not worth a warning.
OPTIONAL = {
    "GPU": "the GPU benchmark is built with -DBENCHMARKS_CUDA=ON (see README.md)",
    "ArborX": "the ArborX benchmark is built with -DBENCHMARKS_ARBORX=ON (see README.md)",
    "ArborXGPU": "the ArborX benchmark's GPU program is built with -DBENCHMARKS_ARBORX=ON -DBENCHMARKS_CUDA=ON",
}

# The submodules whose versions every result names.
LIBRARIES = {
    "EBGeometry": "Submodules/EBGeometry",
    "nanoflann": "Submodules/nanoflann",
    "picoflann": "Submodules/picoflann",
    "kd3": "Submodules/kd3",
    "fcpw": "Submodules/fcpw",
    "TriangleMeshDistance": "Submodules/TriangleMeshDistance",
    "tinybvh": "Submodules/tinybvh",
    "cuBQL": "Submodules/cuBQL",
    "ArborX": "Submodules/ArborX",
    "Kokkos": "Submodules/kokkos",
    "CGAL": "Submodules/cgal",
    "libigl": "Submodules/libigl",
    "Eigen": "Submodules/eigen",
}


def fail(message):
    print(f"bench.py: {message}", file=sys.stderr)
    sys.exit(1)


def command(args, cwd=ROOT):
    """A command's output, or None if it cannot run or fails."""
    try:
        return subprocess.run(args, cwd=cwd, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return None


def read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read().strip()
    except OSError:
        return None


# ------------------------------------------------------------------------------------------------
# What a run records
# ------------------------------------------------------------------------------------------------


def suite_info():
    version = read(os.path.join(ROOT, "VERSION")) or "unknown"
    commit = command(["git", "rev-parse", "--short=8", "HEAD"]) or "unknown"
    # Changes to tracked files, the submodules included, make the run's code differ from the commit's.
    status = command(["git", "status", "--porcelain", "--untracked-files=no"])
    return {"version": version, "commit": commit, "dirty": bool(status)}


def libraries_info():
    out = {}

    for name, path in LIBRARIES.items():
        full = os.path.join(ROOT, path)

        if not os.path.isdir(full):
            continue

        commit = command(["git", "rev-parse", "--short=8", "HEAD"], cwd=full)
        tag = command(["git", "describe", "--tags", "--exact-match", "HEAD"], cwd=full)
        described = command(["git", "describe", "--tags", "--always"], cwd=full)
        out[name] = {"version": tag or described or "unknown", "commit": commit or "unknown"}

    return out


def lscpu():
    text = command(["lscpu"]) or ""
    fields = {}

    for line in text.splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            fields[key.strip()] = value.strip()

    return fields


def cache_kb(value):
    """'48 KiB (1 instance)' or '30 MiB' as KiB."""
    if not value:
        return None

    m = re.match(r"([\d.]+)\s*([KMG]i?B)", value)

    if not m:
        return None

    size = float(m.group(1))
    unit = m.group(2)[0]
    return int(size * {"K": 1, "M": 1024, "G": 1024 * 1024}[unit])


ISA_FLAGS = ["sse4_2", "avx", "avx2", "fma", "avx512f", "avx512vl", "neon", "asimd", "sve"]


def cpu_info():
    cpu = {
        "model": platform.processor() or "unknown",
        "vendor": "unknown",
        "arch": platform.machine(),
        "cores": None,
        "threads": os.cpu_count(),
        "hybrid": False,
        "max_mhz": None,
        "isa": [],
        "cache_kb": {},
    }
    system = platform.system()

    if system == "Linux":
        f = lscpu()
        cpu["model"] = f.get("Model name", cpu["model"])
        cpu["vendor"] = f.get("Vendor ID", "unknown")

        try:
            sockets = int(f.get("Socket(s)", "1"))
            per_socket = int(f.get("Core(s) per socket", "0"))
            cpu["cores"] = sockets * per_socket or None
        except ValueError:
            pass

        try:
            cpu["max_mhz"] = round(float(f.get("CPU max MHz", "")))
        except ValueError:
            pass

        flags = f.get("Flags", "").split()
        cpu["isa"] = [x.replace("_", ".") for x in ISA_FLAGS if x in flags]
        cpu["cache_kb"] = {
            k: v
            for k, v in (
                ("l1d", cache_kb(f.get("L1d cache"))),
                ("l2", cache_kb(f.get("L2 cache"))),
                ("l3", cache_kb(f.get("L3 cache"))),
            )
            if v
        }
        # A hybrid CPU (performance and efficiency cores) shows both core types in sysfs.
        cpu["hybrid"] = os.path.isdir("/sys/devices/cpu_core") and os.path.isdir("/sys/devices/cpu_atom")

        # lscpu counts the cores of a hybrid CPU per type; count the distinct physical cores instead.
        cores = command(["lscpu", "-p=CORE"])

        if cores:
            ids = {line for line in cores.splitlines() if line and not line.startswith("#")}
            cpu["cores"] = len(ids) or cpu["cores"]

    elif system == "Darwin":
        cpu["model"] = command(["sysctl", "-n", "machdep.cpu.brand_string"]) or cpu["model"]
        cpu["vendor"] = "Apple" if "Apple" in cpu["model"] else (command(["sysctl", "-n", "machdep.cpu.vendor"]) or "unknown")
        physical = command(["sysctl", "-n", "hw.physicalcpu"])
        cpu["cores"] = int(physical) if physical and physical.isdigit() else None
        perf_levels = command(["sysctl", "-n", "hw.nperflevels"])
        cpu["hybrid"] = bool(perf_levels and perf_levels.isdigit() and int(perf_levels) > 1)
        if cpu["arch"] == "arm64":
            cpu["isa"] = ["neon"]

    elif system == "Windows":
        cpu["model"] = platform.processor() or "unknown"
        cpu["vendor"] = "GenuineIntel" if "Intel" in cpu["model"] else ("AuthenticAMD" if "AMD" in cpu["model"] else "unknown")

    return cpu


def memory_gb():
    meminfo = read("/proc/meminfo")

    if meminfo:
        m = re.search(r"MemTotal:\s+(\d+) kB", meminfo)
        if m:
            return round(int(m.group(1)) / 1024 / 1024)

    if platform.system() == "Darwin":
        b = command(["sysctl", "-n", "hw.memsize"])
        if b and b.isdigit():
            return round(int(b) / 1024**3)

    return None


def gpus_info():
    out = command(["nvidia-smi", "--query-gpu=name,driver_version,memory.total,compute_cap",
                   "--format=csv,noheader,nounits"])
    gpus = []

    for line in (out or "").splitlines():
        parts = [p.strip() for p in line.split(",")]

        if len(parts) == 4:
            try:
                mem = round(float(parts[2]) / 1024)
            except ValueError:
                mem = None
            gpus.append({"name": parts[0], "driver": parts[1], "memory_gb": mem, "compute_capability": parts[3]})

    return gpus


def os_info():
    system = platform.system()
    info = {"name": system, "release": platform.release()}

    if system == "Linux":
        text = read("/etc/os-release") or ""
        m = re.search(r'^PRETTY_NAME="?([^"\n]+)"?', text, re.M)
        if m:
            info["distribution"] = m.group(1)
    elif system == "Darwin":
        info["distribution"] = "macOS " + (platform.mac_ver()[0] or "")
    elif system == "Windows":
        info["distribution"] = "Windows " + platform.version()

    return info


def machine_info():
    cpu = cpu_info()
    mem = memory_gb()
    gpus = gpus_info()
    # The same hardware is the same machine: a hash of what the hardware is, nothing that names a computer.
    key = "|".join([cpu["model"], str(cpu["cores"]), str(cpu["threads"]), str(mem)] + [g["name"] for g in gpus])
    return {
        "id": hashlib.sha256(key.encode()).hexdigest()[:8],
        "os": os_info(),
        "cpu": cpu,
        "memory_gb": mem,
        "gpus": gpus,
    }


def conditions():
    """What says whether the machine was quiet and ran at full speed."""
    c = {}

    if hasattr(os, "getloadavg"):
        c["load"] = round(os.getloadavg()[0], 2)

    governor = read("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor")

    if governor:
        c["governor"] = governor

    no_turbo = read("/sys/devices/system/cpu/intel_pstate/no_turbo")
    boost = read("/sys/devices/system/cpu/cpufreq/boost")

    if no_turbo is not None:
        c["turbo"] = no_turbo == "0"
    elif boost is not None:
        c["turbo"] = boost == "1"

    return c


def build_info(build_dir):
    text = read(os.path.join(build_dir, "build-info.json"))

    if not text:
        fail(f"{build_dir}/build-info.json is missing: configure the build first (cmake -S . -B build)")

    return json.loads(text)


# ------------------------------------------------------------------------------------------------
# run
# ------------------------------------------------------------------------------------------------


def cmd_run(args):
    build_dir = os.path.abspath(args.build)
    binaries = os.path.join(build_dir, "bin")
    programs = [p for p in PROGRAMS if not args.only or p in args.only.split(",")]
    exe = ".exe" if os.name == "nt" else ""
    missing = [p for p in programs if not os.path.isfile(os.path.join(binaries, p + exe))]

    for p in [p for p in missing if p in OPTIONAL]:
        print(f"{p}: not built, so not run; {OPTIONAL[p]}.\n")

    programs = [p for p in programs if p not in missing or p not in OPTIONAL]
    missing = [p for p in missing if p not in OPTIONAL]

    # A benchmark whose comparison library is not checked out is not built (CMake says so). A quick run, or a run of
    # chosen benchmarks, runs the others; a full run of the suite refuses, since its file would be contributed with
    # whole comparisons missing and nothing but a printed line to say so.
    if missing:
        why = f"{', '.join(missing)} (see the CMake configure output for why)"

        if not args.quick and not args.only:
            fail(f"not built: {why}. A full run needs every benchmark that is not optional; check out the submodules "
                 "(git submodule update --init --recursive) and build again, or choose benchmarks with --only "
                 "(whose results cannot be contributed)")

        print(f"Not built, so not run: {why}.\n")
        programs = [p for p in programs if p not in missing]

    if not programs:
        fail("no benchmark is built. Build first: cmake -S . -B build && cmake --build build --parallel")

    threads = args.threads or os.cpu_count()
    before = conditions()

    if before.get("load", 0.0) > 1.0:
        print(f"Warning: the machine is busy (load {before['load']}); timings will be slower and noisier.\n")

    suite = suite_info()

    if suite["dirty"]:
        print("Warning: this checkout has changes; its results cannot be contributed.\n")

    started = datetime.datetime.now(datetime.timezone.utc)
    t0 = time.monotonic()
    results = []

    with tempfile.TemporaryDirectory() as tmp:
        for program in programs:
            out = os.path.join(tmp, program + ".json")
            argv = [os.path.join(binaries, program), "--json", out, "--threads", str(threads)]

            if args.quick:
                argv.append("--quick")

            if args.pin_cpu is not None:
                argv += ["--pin-cpu", str(args.pin_cpu)]

            print(f"=== {program}", flush=True)
            code = subprocess.run(argv, cwd=ROOT).returncode

            if code not in (0, 2):  # 2: the program ran, and some answers disagree (recorded as "fail")
                fail(f"{program} exited with {code}")

            with open(out, encoding="utf-8") as f:
                results += json.load(f)["results"]

            print()

    record = {
        "schema": SCHEMA,
        "suite": suite,
        "run": {
            "date": started.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "mode": "quick" if args.quick else "full",
            "only": args.only.split(",") if args.only else None,
            "duration_s": round(time.monotonic() - t0),
            "threads": threads,
            "pinned_cpu": args.pin_cpu,
            "conditions": {"before": before, "after": conditions()},
        },
        "contributor": {"github": None, "label": args.label},
        "machine": machine_info(),
        "build": build_info(build_dir),
        "libraries": libraries_info(),
        "results": results,
    }

    name = f"{started.strftime('%Y-%m-%d')}-{record['machine']['id']}-{uuid.uuid4().hex[:6]}.json"
    path = os.path.abspath(args.out or os.path.join(build_dir, "results", name))
    os.makedirs(os.path.dirname(path), exist_ok=True)

    with open(path, "w", encoding="utf-8") as f:
        json.dump(record, f, indent=1)
        f.write("\n")

    failed = [r for r in results if r["answers"]["status"] == "fail"]
    print(f"Results: {path}")
    print(f"  {len(results)} results, {len(failed)} with answers that disagree; mode {record['run']['mode']}, "
          f"{record['run']['duration_s']} s")

    if not args.quick and not suite["dirty"] and not failed:
        print(f"  To contribute them: python3 bench.py submit {os.path.relpath(path, ROOT)}")

    return 0 if not failed else 2


# ------------------------------------------------------------------------------------------------
# report
# ------------------------------------------------------------------------------------------------


def rate_string(per_second):
    if per_second is None:
        return "-"
    if per_second >= 1e9:
        return f"{per_second * 1e-9:.2f} G/s"
    if per_second >= 1e6:
        return f"{per_second * 1e-6:.2f} M/s"
    return f"{per_second * 1e-3:.1f} k/s"


def rate_at(result, threads):
    for r in result["throughput"]:
        if r["threads"] == threads:
            return r["median"]
    return None


def print_report(record):
    m = record["machine"]
    threads = record["run"]["threads"]
    print(f"{m['cpu']['model']}, {m['cpu']['cores']} cores / {m['cpu']['threads']} threads, {m['memory_gb']} GB; "
          f"{m['os'].get('distribution', m['os']['name'])}")
    b = record["build"]
    print(f"{b['compiler']['id']} {b['compiler']['version']}, {b['flags']}; EBGeometry "
          f"{record['libraries'].get('EBGeometry', {}).get('version', '?')}; {record['run']['mode']} run, "
          f"{record['run']['date']}")

    groups = {}

    for r in record["results"]:
        key = (r["benchmark"], r["input"]["name"], r["query"], r["precision"])
        groups.setdefault(key, []).append(r)

    for (benchmark, inp, query, precision), rs in groups.items():
        # A GPU result's throughput is at threads 0: the whole device.
        gpu = rs[0].get("device") == "gpu"
        at = 0 if gpu else threads
        base = next((r for r in rs if r["baseline"]), None)
        base_rate = rate_at(base, at) if base else None
        print(f"\n{benchmark} · {inp} ({rs[0]['input']['size']}) · {query} · {precision}, "
              f"{rs[0]['queries']} {rs[0]['unit']}")
        print(f"  {'':44} {'build ms':>10} {'' if gpu else '1 thread':>12} "
              f"{'GPU' if gpu else str(threads) + ' threads':>12} {'vs base':>10}   answers")

        for r in rs:
            name = f"{r['contender']} {r['configuration']['name']}" + (" *" if r["baseline"] else "")
            build = f"{r['build_ms'][0]['median']:.1f}" if r["build_ms"] else "-"
            rn = rate_at(r, at)
            ratio = f"{rn / base_rate:.2f}x" if rn and base_rate else "-"
            one = "" if gpu else rate_string(rate_at(r, 1))
            print(f"  {name:44} {build:>10} {one:>12} {rate_string(rn):>12} {ratio:>10}   "
                  f"{r['answers']['status']}")

    print(f"\n  * the baseline: \"vs base\" is each configuration's {threads}-thread throughput (on a GPU, its "
          f"throughput on the device) over the baseline's.")


def cmd_report(args):
    with open(args.file, encoding="utf-8") as f:
        print_report(json.load(f))
    return 0


# ------------------------------------------------------------------------------------------------
# validate
# ------------------------------------------------------------------------------------------------


def problems(record, path):
    """What keeps a results file from being contributed, as a list of reasons."""
    out = []

    def need(cond, why):
        if not cond:
            out.append(why)

    need(record.get("schema") in ACCEPTED_SCHEMAS, f"schema is {record.get('schema')}, not one of {ACCEPTED_SCHEMAS}")

    for key in ("suite", "run", "contributor", "machine", "build", "libraries", "results"):
        need(key in record, f"no '{key}'")

    if out:
        return out

    suite = record["suite"]
    need(not suite.get("dirty"), "the run was made from a checkout with changes")
    need(record["run"].get("mode") == "full", "a quick run measures nothing; contribute a full run")
    need(not record["run"].get("only"), "a run of only some benchmarks (--only); contribute a run of the whole suite")
    need("EBGeometry" in record["libraries"], "no EBGeometry version")
    ebg = record["libraries"].get("EBGeometry", {}).get("version", "")
    need(re.fullmatch(r"v\d+\.\d+\.\d+", ebg or "") is not None, f"EBGeometry {ebg!r} is not a release")
    need(re.fullmatch(r"[0-9a-f]{8}", record["machine"].get("id", "")) is not None, "no machine id")
    need(record["results"], "no results")

    folder = os.path.basename(os.path.dirname(os.path.abspath(path)))
    if os.path.basename(os.path.dirname(os.path.dirname(os.path.abspath(path)))) == "results":
        need(folder == suite.get("version"), f"in results/{folder}/, but made with suite {suite.get('version')}")

    # GPU results name the device and the CUDA build they ran with, and are never put next to CPU results.
    gpu_results = [r for r in record["results"] if r.get("device") == "gpu"]

    if gpu_results:
        need(record.get("schema", 1) >= 2, "GPU results need schema 2")
        need(bool((record["build"].get("cuda") or {}).get("compiler")), "GPU results, but no CUDA compiler in build.cuda")
        need(bool(record["machine"].get("gpus")), "GPU results, but no GPU in machine.gpus")

    for i, r in enumerate(record["results"]):
        for key in ("benchmark", "input", "query", "precision", "contender", "configuration", "baseline",
                    "build_ms", "throughput", "answers"):
            need(key in r, f"result {i}: no '{key}'")

        need(r.get("device", "cpu") in ("cpu", "gpu"), f"result {i}: device {r.get('device')!r} is not cpu or gpu")

        if r.get("device") == "gpu":
            need(r.get("benchmark", "").startswith("gpu-"), f"result {i}: a GPU result of a CPU task")
            need(all(t.get("threads") == 0 for t in r.get("throughput", [])),
                 f"result {i}: a GPU result's throughput is at threads 0 (the device)")
        else:
            need(not r.get("benchmark", "").startswith("gpu-"), f"result {i}: a CPU result of a GPU task")

        if "answers" in r:
            need(r["answers"].get("status") in ("ok", "explained"),
                 f"result {i} ({r.get('contender')} {r.get('query')}): answers disagree")

        for t in r.get("throughput", []):
            need(isinstance(t.get("median"), (int, float)) and t["median"] > 0,
                 f"result {i}: a throughput that is not a positive number")

    # A field that names a computer or a person is not allowed, whatever its place.
    text = json.dumps(record).lower()
    for word in ("hostname", "username", "/home/", "c:\\\\users"):
        need(word not in text, f"the file contains '{word}'")

    return out


def cmd_validate(args):
    bad = 0

    for path in args.files:
        try:
            with open(path, encoding="utf-8") as f:
                record = json.load(f)
        except (OSError, json.JSONDecodeError) as e:
            print(f"{path}: cannot be read: {e}")
            bad += 1
            continue

        reasons = problems(record, path)

        if reasons:
            bad += 1
            print(f"{path}:")
            for r in reasons:
                print(f"  - {r}")
        else:
            print(f"{path}: ok ({len(record['results'])} results)")

    return 1 if bad else 0


# ------------------------------------------------------------------------------------------------
# submit
# ------------------------------------------------------------------------------------------------


def cmd_submit(args):
    with open(args.file, encoding="utf-8") as f:
        record = json.load(f)

    github = args.github

    if github is None and shutil.which("gh"):
        github = command(["gh", "api", "user", "--jq", ".login"])

    record["contributor"]["github"] = github or None
    reasons = problems(record, args.file)

    if reasons:
        print("These results cannot be contributed:")
        for r in reasons:
            print(f"  - {r}")
        return 1

    folder = os.path.join(ROOT, "results", record["suite"]["version"])
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, os.path.basename(args.file))

    with open(target, "w", encoding="utf-8") as f:
        json.dump(record, f, indent=1)
        f.write("\n")

    rel = os.path.relpath(target, ROOT)
    who = f"under the GitHub account {github}" if github else "without a name"
    print(f"Copied to {rel}, {who}.")
    print("The results, your machine's description and that name will be published on the benchmark site,")
    print("under CC-BY-4.0 (anyone may reuse them, naming where they come from).")

    if not args.pr:
        print("\nTo contribute it, open a pull request from your fork that adds this file, for example:")
        print(f"  git checkout -b results-{record['machine']['id']}")
        print(f"  git add {rel} && git commit -m 'Results: {record['machine']['cpu']['model']}'")
        print("  git push <your fork> HEAD && gh pr create --repo " + REPOSITORY)
        print("Or run this command again with --pr to have it done with gh.")
        return 0

    if not shutil.which("gh") or not github:
        fail("--pr needs the GitHub CLI (gh), logged in")

    if input("Open the pull request now? [y/N] ").strip().lower() != "y":
        return 0

    branch = f"results-{record['machine']['id']}-{uuid.uuid4().hex[:4]}"
    steps = [
        ["gh", "repo", "fork", REPOSITORY, "--clone=false"],
        ["git", "checkout", "-b", branch],
        ["git", "add", rel],
        ["git", "commit", "-m", f"Results: {record['machine']['cpu']['model']}, EBGeometry "
                                f"{record['libraries']['EBGeometry']['version']}"],
        ["git", "push", f"https://github.com/{github}/{REPOSITORY.split('/')[1]}.git", f"HEAD:{branch}"],
        ["gh", "pr", "create", "--repo", REPOSITORY, "--head", f"{github}:{branch}",
         "--title", f"Results: {record['machine']['cpu']['model']}",
         "--body", "Benchmark results from `bench.py run`, added with `bench.py submit`."],
    ]

    for step in steps:
        if subprocess.run(step, cwd=ROOT).returncode != 0:
            fail(f"failed: {' '.join(step)}")

    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("run", help="run the benchmarks and write a results file")
    p.add_argument("--quick", action="store_true", help="small sizes: checks that everything runs, measures nothing")
    p.add_argument("--threads", type=int, help="threads of the multi-threaded runs (default: all)")
    p.add_argument("--pin-cpu", type=int, help="pin the single-thread runs to this CPU (Linux)")
    p.add_argument("--only", help="comma-separated programs to run (default: all)")
    p.add_argument("--label", help="a name for the machine on the site, e.g. 'Workstation' (optional)")
    p.add_argument("--build", default=os.path.join(ROOT, "build"), help="the build directory (default: build)")
    p.add_argument("--out", help="the results file (default: build/results/<date>-<machine>-<run>.json)")
    p.set_defaults(func=cmd_run)

    p = sub.add_parser("report", help="show a results file")
    p.add_argument("file")
    p.set_defaults(func=cmd_report)

    p = sub.add_parser("validate", help="check that results files can be contributed")
    p.add_argument("files", nargs="+")
    p.set_defaults(func=cmd_validate)

    p = sub.add_parser("submit", help="add a results file to results/, and optionally open the pull request")
    p.add_argument("file")
    p.add_argument("--github", help="the GitHub account to name (default: gh's login; '' for none)")
    p.add_argument("--pr", action="store_true", help="open the pull request from your fork with gh")
    p.set_defaults(func=cmd_submit)

    args = parser.parse_args()
    sys.exit(args.func(args))


if __name__ == "__main__":
    main()
