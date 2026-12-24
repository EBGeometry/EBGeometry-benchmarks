# SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""Generate the site's data from the contributed results.

Reads every results file under results/ (and, for a local preview, the files named in the environment variable
BENCH_EXTRA_RESULTS, separated by the path separator), and writes:

  _static/generated/data.json   every run and every result, flattened (for download)
  _static/generated/data.js     the same, as a script that bench.js reads
  machines/m/<id>.rst           a page per machine, which bench.js fills in

Run by conf.py before every build; standard library only.
"""

import glob
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def version_key(v):
    return tuple(int(x) if x.isdigit() else x for x in re.split(r"[.\-]", v.lstrip("v")))


def load():
    files = sorted(glob.glob(os.path.join(ROOT, "results", "*", "*.json")))
    extra = os.environ.get("BENCH_EXTRA_RESULTS", "")
    files += [f for f in extra.split(os.pathsep) if f]
    records = []

    for path in files:
        with open(path, encoding="utf-8") as f:
            record = json.load(f)
        record["_file"] = os.path.relpath(os.path.abspath(path), ROOT)
        records.append(record)

    return records


def flatten(records):
    runs = []
    results = []

    for i, rec in enumerate(sorted(records, key=lambda r: r["run"]["date"])):
        m = rec["machine"]
        runs.append(
            {
                "machine": m["id"],
                "label": rec["contributor"].get("label"),
                "github": rec["contributor"].get("github"),
                "date": rec["run"]["date"],
                "suite": rec["suite"]["version"],
                "threads": rec["run"]["threads"],
                "conditions": rec["run"].get("conditions", {}),
                "os": m["os"],
                "cpu": m["cpu"],
                "memory_gb": m.get("memory_gb"),
                "gpus": m.get("gpus", []),
                "build": rec["build"],
                "cuda": rec["build"].get("cuda"),
                "libraries": rec["libraries"],
                "ebgeometry": rec["libraries"].get("EBGeometry", {}).get("version", "?"),
                "file": rec["_file"],
            }
        )

        for r in rec["results"]:
            rates = {str(t["threads"]): t["median"] for t in r["throughput"]}
            # A GPU result has one throughput, at threads 0 (the device); it is shown where the CPU's "every thread" is.
            gpu = r.get("device", "cpu") == "gpu"
            results.append(
                {
                    "run": i,
                    "benchmark": r["benchmark"],
                    "input": r["input"]["name"],
                    "size": r["input"]["size"],
                    "query": r["query"],
                    "queries": r.get("queries"),
                    "unit": r.get("unit", "queries"),
                    "precision": r["precision"],
                    "device": "gpu" if gpu else "cpu",
                    "contender": r["contender"],
                    "configuration": r["configuration"]["name"],
                    "params": r["configuration"].get("params", {}),
                    "baseline": r["baseline"],
                    "build_ms": r["build_ms"][0]["median"] if r["build_ms"] else None,
                    "rate1": None if gpu else rates.get("1"),
                    "rateN": rates.get("0") if gpu else rates.get(str(rec["run"]["threads"])),
                    "memory": r.get("memory_bytes"),
                    "status": r["answers"]["status"],
                }
            )

    suites = sorted({r["suite"] for r in runs}, key=version_key)
    return {"suites": suites, "runs": runs, "results": results}


def machine_pages(data):
    folder = os.path.join(HERE, "machines", "m")
    os.makedirs(folder, exist_ok=True)

    for old in glob.glob(os.path.join(folder, "*.rst")):
        os.remove(old)

    seen = {}

    for run in data["runs"]:
        seen[run["machine"]] = run  # the latest run names the machine

    for mid, run in seen.items():
        title = run["label"] or run["cpu"]["model"]
        title = f"{title} ({mid})"
        with open(os.path.join(folder, f"{mid}.rst"), "w", encoding="utf-8") as f:
            f.write(":orphan:\n\n")
            f.write(f"{title}\n{'=' * len(title)}\n\n")
            f.write(f".. raw:: html\n\n   <div class=\"bench-machine\" data-machine=\"{mid}\"></div>\n")


def main():
    data = flatten(load())
    out = os.path.join(HERE, "_static", "generated")
    os.makedirs(out, exist_ok=True)

    with open(os.path.join(out, "data.json"), "w", encoding="utf-8") as f:
        json.dump(data, f, separators=(",", ":"))

    # The same data as a script, loaded with the page before bench.js: the charts are drawn as soon as the page is,
    # and the site also works opened from disk, where a browser does not fetch files.
    with open(os.path.join(out, "data.js"), "w", encoding="utf-8") as f:
        f.write("window.BENCH_DATA = ")
        json.dump(data, f, separators=(",", ":"))
        f.write(";\n")

    machine_pages(data)
    print(f"generate.py: {len(data['runs'])} runs, {len(data['results'])} results")


if __name__ == "__main__":
    main()
