// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// The benchmark site's charts and tables, drawn from the data generate.py writes (_static/generated/data.js).
// Each page holds placeholders that this fills in:
//   <div class="bench-grid" [data-device="gpu"]>  the landing page's grid of tasks against libraries (CPU or GPU)
//   <div class="bench-comparison" data-benchmark="closest-point" [data-contender="fcpw"]>
//                                                  a task's filters, dot plot and table
//   <div class="bench-machines">                   the index of machines
//   <div class="bench-machine" data-machine="id">  one machine's page
// A comparison is always within one run: each configuration's throughput over the baseline's (EBGeometry's
// default configuration) on the same machine, in the same run, at the same thread count. GPU results are separate
// tasks (gpu-...): their throughput is the device's, and they are never compared with a CPU result. The Kokkos tasks
// (kokkos-..., gpu-kokkos-...) are those of the ArborX benchmark, whose EBGeometry baseline is its own.

(function () {
  "use strict";

  const STATIC = new URL(".", document.currentScript.src);
  const ROOT = new URL("..", STATIC);

  const TASKS = {
    "nearest-neighbor": { title: "Nearest neighbors", page: "comparisons/nearest-neighbor.html" },
    "closest-point": { title: "Closest point on a mesh", page: "comparisons/closest-point.html" },
    "closest-hit": { title: "Closest-hit rays", page: "comparisons/closest-hit.html" },
    "gpu-build": { title: "Builds", page: "comparisons/gpu.html#builds", gpu: true },
    "gpu-nearest-neighbor": { title: "Nearest neighbors", page: "comparisons/gpu.html#nearest-neighbors", gpu: true },
    "gpu-closest-point": { title: "Closest point on a mesh", page: "comparisons/gpu.html#closest-point-on-a-mesh", gpu: true },
    "gpu-closest-hit": { title: "Closest-hit rays", page: "comparisons/gpu.html#closest-hit-rays", gpu: true },
    "kokkos-nearest-neighbor": { title: "Nearest neighbors (Kokkos)", page: "comparisons/kokkos.html#nearest-neighbors" },
    "kokkos-radius": { title: "Radius search (Kokkos)", page: "comparisons/kokkos.html#radius-search" },
    "kokkos-closest-hit": { title: "Closest-hit rays (Kokkos)", page: "comparisons/kokkos.html#closest-hit-rays" },
    "gpu-kokkos-nearest-neighbor": { title: "Nearest neighbors (Kokkos)", page: "comparisons/kokkos.html#on-the-gpu", gpu: true },
    "gpu-kokkos-radius": { title: "Radius search (Kokkos)", page: "comparisons/kokkos.html#on-the-gpu", gpu: true },
    "gpu-kokkos-closest-hit": { title: "Closest-hit rays (Kokkos)", page: "comparisons/kokkos.html#on-the-gpu", gpu: true },
  };

  const isGpu = (task) => !!(TASKS[task] && TASKS[task].gpu);

  // What a result's input is made of: points for the nearest-neighbor and radius tasks and the builds over points,
  // else triangles.
  const POINT_TASKS = ["nearest-neighbor", "gpu-nearest-neighbor", "kokkos-nearest-neighbor", "kokkos-radius",
    "gpu-kokkos-nearest-neighbor", "gpu-kokkos-radius"];
  const sizeUnitOf = (r) =>
    POINT_TASKS.includes(r.benchmark) || (r.benchmark === "gpu-build" && r.unit === "points") ? "points" : "triangles";

  const VENDORS = { GenuineIntel: "Intel", AuthenticAMD: "AMD", Apple: "Apple" };

  // ------------------------------------------------------------------------------------------------
  // Helpers
  // ------------------------------------------------------------------------------------------------

  function el(tag, attrs, ...children) {
    const svg = ["svg", "g", "line", "circle", "text", "rect", "title", "a"].includes(tag) && attrs && attrs._svg;
    const e = svg ? document.createElementNS("http://www.w3.org/2000/svg", tag) : document.createElement(tag);

    for (const [k, v] of Object.entries(attrs || {})) {
      if (k === "_svg" || v === undefined || v === null) continue;
      if (k === "text") e.textContent = v;
      else if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
      else e.setAttribute(k, v);
    }

    for (const c of children.flat()) {
      if (c !== null && c !== undefined) e.append(c);
    }

    return e;
  }

  const S = (tag, attrs, ...children) => el(tag, Object.assign({ _svg: true }, attrs), ...children);

  function median(xs) {
    if (!xs.length) return null;
    const s = [...xs].sort((a, b) => a - b);
    const n = s.length;
    return n % 2 ? s[(n - 1) / 2] : 0.5 * (s[n / 2 - 1] + s[n / 2]);
  }

  function rate(x) {
    if (x === null || x === undefined) return "–";
    if (x >= 1e9) return (x * 1e-9).toFixed(2) + " G/s";
    if (x >= 1e6) return (x * 1e-6).toFixed(2) + " M/s";
    return (x * 1e-3).toFixed(1) + " k/s";
  }

  const ratio = (x) => (x === null || x === undefined ? "–" : x.toFixed(2) + "×");

  // Within 3% of EBGeometry counts as even (the repetitions' noise); beyond it, green is better, orange worse.
  const EVEN = 0.03;

  // The class of a value compared with EBGeometry's: a ratio where above 1 is better (a throughput).
  function tone(r) {
    if (r === null || r === undefined) return null;
    if (r > 1 + EVEN) return "bench-better";
    if (r < 1 - EVEN) return "bench-worse";
    return null;
  }

  function vendor(run) {
    const v = VENDORS[run.cpu.vendor];
    if (v) return v;
    if (/arm|aarch64/i.test(run.cpu.arch)) return "Arm";
    return "Other";
  }

  function versionCompare(a, b) {
    const pa = a.replace(/^v/, "").split(".").map(Number);
    const pb = b.replace(/^v/, "").split(".").map(Number);
    for (let i = 0; i < Math.max(pa.length, pb.length); i++) {
      const d = (pa[i] || 0) - (pb[i] || 0);
      if (d) return d;
    }
    return 0;
  }

  const machineLink = (id) => new URL("machines/m/" + id + ".html", ROOT).href;
  const machineName = (run) => run.label || run.cpu.model;
  const configName = (r) => r.contender + " · " + r.configuration;
  const groupKey = (r) => [r.run, r.benchmark, r.input, r.query, r.precision].join("|");

  function rateOf(r, threads) {
    return threads === "1" ? r.rate1 : r.rateN;
  }

  // Every result's ratio to the baseline of its own run and group, at the given thread setting.
  function withRatios(data, results, threads) {
    const base = new Map();

    for (const r of data.results) {
      if (r.baseline) base.set(groupKey(r), r);
    }

    return results.map((r) => {
      const b = base.get(groupKey(r));
      const x = rateOf(r, threads);
      const y = b ? rateOf(b, threads) : null;
      return Object.assign({ ratio: x && y && r.status !== "fail" ? x / y : null }, r);
    });
  }

  function empty(text) {
    return el("p", { class: "bench-empty", text: text });
  }

  // generated/data.js, loaded before this script, sets window.BENCH_DATA.
  function loadData() {
    return window.BENCH_DATA ? Promise.resolve(window.BENCH_DATA) : Promise.reject("generated/data.js is missing");
  }

  // ------------------------------------------------------------------------------------------------
  // The landing page's grid
  // ------------------------------------------------------------------------------------------------

  function grid(node, data) {
    const gpu = node.dataset.device === "gpu";
    const suite = data.suites[data.suites.length - 1];
    const results = withRatios(
      data,
      data.results.filter((r) => data.runs[r.run].suite === suite && isGpu(r.benchmark) === gpu),
      "all"
    );
    const contenders = [...new Set(results.filter((r) => r.contender !== "EBGeometry").map((r) => r.contender))].sort();

    if (!results.length) {
      node.append(empty(gpu ? "No GPU results yet." : "No results yet. Run the suite and contribute yours: see Contribute."));
      return;
    }

    // One row per library, one column per task: narrow enough for any page width.
    const tasks = Object.entries(TASKS).filter(([task]) => isGpu(task) === gpu);
    const head = el("tr", null, el("th", { text: "" }), tasks.map(([, info]) => el("th", null, el("a", { href: new URL(info.page, ROOT).href, text: info.title }))));
    const rows = contenders.map((c) => {
      const cells = tasks.map(([task, info]) => {
        // Per run and group, the library's best configuration; then the median over them.
        const best = new Map();
        const machines = new Set();

        for (const r of results) {
          if (r.benchmark !== task || r.contender !== c || r.ratio === null) continue;
          const k = groupKey(r);
          best.set(k, Math.max(best.get(k) || 0, r.ratio));
          machines.add(data.runs[r.run].machine);
        }

        if (!best.size) return el("td", { class: "bench-na", text: "" });

        const m = median([...best.values()]);
        return el(
          "td",
          { class: "bench-cell " + (tone(m) || "") },
          el("a", { href: new URL(info.page, ROOT).href, text: ratio(m) }),
          el("span", { class: "bench-small", text: " " + machines.size + (machines.size === 1 ? " machine" : " machines") })
        );
      });
      return el("tr", null, el("th", { text: c }), cells);
    });

    node.append(
      el("table", { class: "bench-table bench-gridtable" }, el("thead", null, head), el("tbody", null, rows)),
      el("p", {
        class: "bench-small",
        text:
          "Each cell: the library's speed relative to EBGeometry's default configuration on the same machine, " +
          (gpu ? "on the same GPU" : "on every thread") +
          ", at its best configuration; the median over every machine, input and query of suite " +
          suite +
          ". A ratio of throughputs (queries or rays per second, higher is better): green, the library is faster " +
          "than EBGeometry (above 1×); orange, slower (below 1×); uncolored, within 3%.",
      })
    );
  }

  // ------------------------------------------------------------------------------------------------
  // A comparison: filters, dot plot, table
  // ------------------------------------------------------------------------------------------------

  function comparison(node, data, index) {
    const task = node.dataset.benchmark;
    const only = node.dataset.contender || null;
    const prefix = index ? "c" + index + "." : "";
    const all = data.results.filter((r) => r.benchmark === task);

    if (!all.length) {
      node.append(empty("No results yet for this comparison."));
      return;
    }

    const runs = data.runs;
    const values = (f) => [...new Set(all.map(f))];
    const ebgVersions = values((r) => runs[r.run].ebgeometry).sort(versionCompare);

    const filters = {
      suite: { label: "Suite", options: values((r) => runs[r.run].suite).sort(versionCompare).reverse() },
      ebg: { label: "EBGeometry", options: ebgVersions.slice().reverse() },
      input: { label: "Input", options: values((r) => r.input) },
      query: { label: "Query", options: values((r) => r.query) },
      precision: { label: "Precision", options: values((r) => r.precision) },
      threads: { label: "Threads", options: isGpu(task) ? ["all"] : ["all", "1"] },
      vendor: { label: "CPU", options: ["any"].concat(values((r) => vendor(runs[r.run])).sort()) },
      isa: { label: "Instruction set", options: ["any", "avx512f", "avx2", "neon"] },
      gpu: { label: "GPU", options: ["any"].concat(values((r) => (runs[r.run].gpus[0] || {}).name || "none").sort()) },
    };

    // The state, from the page's address (so that a filtered view can be linked) or the defaults.
    const state = {};
    const hash = new URLSearchParams(location.hash.slice(1));

    for (const [k, f] of Object.entries(filters)) {
      const v = hash.get(prefix + k);
      state[k] = f.options.includes(v) ? v : f.options[0];
    }

    const bar = el("div", { class: "bench-filters" });
    const plot = el("div", { class: "bench-plot" });
    const table = el("div", { class: "bench-tablewrap" });
    const count = el("span", { class: "bench-count" });
    const share = el("a", { class: "bench-share", href: "#", text: "link to this view" });

    for (const [k, f] of Object.entries(filters)) {
      if (f.options.length < 2 && (k !== "threads" || isGpu(task))) continue;
      const select = el(
        "select",
        {
          onchange: (e) => {
            state[k] = e.target.value;
            draw();
          },
        },
        f.options.map((o) => el("option", { value: o, text: o }))
      );
      select.value = state[k];
      bar.append(el("label", null, el("span", { text: f.label }), select));
    }

    bar.append(count, share);
    const what = el("p", { class: "bench-what" });
    node.append(bar, what, plot, table);

    function draw() {
      const params = new URLSearchParams(location.hash.slice(1));
      for (const k of Object.keys(filters)) params.set(prefix + k, state[k]);
      share.href = "#" + params.toString();

      const chosen = all.filter((r) => {
        const run = runs[r.run];
        return (
          run.suite === state.suite &&
          run.ebgeometry === state.ebg &&
          r.input === state.input &&
          r.query === state.query &&
          r.precision === state.precision &&
          (state.vendor === "any" || vendor(run) === state.vendor) &&
          (state.isa === "any" || (run.cpu.isa || []).includes(state.isa.replace("_", "."))) &&
          (state.gpu === "any" || ((run.gpus[0] || {}).name || "none") === state.gpu)
        );
      });
      const rs = withRatios(data, chosen, state.threads);
      const machines = new Set(rs.map((r) => runs[r.run].machine));
      count.textContent = machines.size + (machines.size === 1 ? " machine" : " machines");

      plot.replaceChildren();
      table.replaceChildren();
      what.replaceChildren();

      if (rs.length) {
        const r0 = rs[0];
        const sizeUnit = sizeUnitOf(r0);
        const threadText = isGpu(task) ? "the GPU of each machine" : state.threads === "1" ? "1 thread" : "every hardware thread of each machine";
        what.append(
          el("strong", { text: "Measured: " }),
          `${r0.queries.toLocaleString("en-US")} ${r0.unit} per repetition on ${r0.input} ` +
            `(${r0.size.toLocaleString("en-US")} ${sizeUnit}), ${r0.precision}, on ${threadText}. ` +
            `Each library's throughput in ${r0.unit} per second (higher is better), divided by EBGeometry's on the ` +
            `same machine: a ratio, with no unit. Above 1× the library is faster than EBGeometry, below 1× slower.`
        );
      }

      if (!rs.length) {
        plot.append(empty("No results for this selection."));
        return;
      }

      const rows = new Map();

      for (const r of rs) {
        if (only && r.contender !== only && !r.baseline) continue;
        const k = configName(r);
        if (!rows.has(k)) rows.set(k, []);
        rows.get(k).push(r);
      }

      drawPlot(plot, [...rows.entries()].filter(([, v]) => !v[0].baseline), runs);
      drawTable(table, [...rows.entries()], runs, state.threads, rs[0].unit);
    }

    draw();
  }

  function drawPlot(node, rows, runs) {
    if (!rows.length) return;

    const ratios = rows.flatMap(([, v]) => v.map((r) => r.ratio)).filter((x) => x);
    let lo = Math.log2(Math.min(0.25, ...ratios.map((x) => x / 1.2)));
    let hi = Math.log2(Math.max(4, ...ratios.map((x) => x * 1.2)));
    lo = Math.floor(lo);
    hi = Math.ceil(hi);

    const W = 820, left = 330, right = 20, rowH = 30, top = 28;
    const H = top + rows.length * rowH + 44;
    const axisY = H - 26; // the tick labels; the directions are below them
    const x = (v) => left + ((Math.log2(v) - lo) / (hi - lo)) * (W - left - right);
    const svg = S("svg", { viewBox: `0 0 ${W} ${H}`, class: "bench-svg", role: "img" });

    for (let e = lo; e <= hi; e++) {
      const v = Math.pow(2, e);
      svg.append(
        S("line", { x1: x(v), x2: x(v), y1: top - 6, y2: axisY - 16, class: e === 0 ? "bench-axis-one" : "bench-axis" }),
        S("text", { x: x(v), y: axisY, class: "bench-tick", "text-anchor": "middle", text: v >= 1 ? v + "×" : "1/" + 1 / v + "×" })
      );
    }

    svg.append(
      S("text", { x: x(1), y: 14, class: "bench-tick", "text-anchor": "middle", text: "EBGeometry (default) = 1×" }),
      S("text", { x: x(1) - 8, y: axisY + 20, class: "bench-direction bench-worse-fill", "text-anchor": "end", text: "slower than EBGeometry" }),
      S("text", { x: x(1) + 8, y: axisY + 20, class: "bench-direction bench-better-fill", "text-anchor": "start", text: "faster than EBGeometry" })
    );

    rows.forEach(([name, rs], i) => {
      const y = top + i * rowH + rowH / 2;
      svg.append(S("text", { x: left - 10, y: y + 4, class: "bench-label", "text-anchor": "end", text: name }));
      svg.append(S("line", { x1: left, x2: W - right, y1: y, y2: y, class: "bench-row" }));

      const valid = rs.filter((r) => r.ratio);
      const m = median(valid.map((r) => r.ratio));

      // The bar: from 1x to the median over machines, green where faster than EBGeometry, orange where slower.
      if (m) {
        const t = tone(m);
        svg.append(
          S("rect", {
            x: Math.min(x(1), x(m)),
            y: y - 8,
            width: Math.max(2, Math.abs(x(m) - x(1))),
            height: 16,
            class: "bench-bar " + (t ? t + "-fill" : "bench-even-fill"),
          }, S("title", { text: `${name}: ${ratio(m)} of EBGeometry's throughput (median over machines)` }))
        );
      }

      valid.forEach((r, j) => {
        const run = runs[r.run];
        const jitter = ((j * 37) % 9) - 4; // a fixed spread, so that equal values stay visible
        const tip =
          `${machineName(run)}\n${run.build.compiler.id} ${run.build.compiler.version}, ${run.date.slice(0, 10)}\n` +
          `${ratio(r.ratio)} of EBGeometry's throughput`;
        svg.append(
          S(
            "a",
            { href: machineLink(run.machine) },
            S("circle", { cx: x(r.ratio), cy: y + jitter, r: 5, class: "bench-dot bench-v-" + vendor(run).toLowerCase() }, S("title", { text: tip }))
          )
        );
      });

    });

    const title = el(
      "div",
      { class: "bench-plot-title" },
      el("strong", { text: "Throughput relative to EBGeometry, on the same machine: higher is better" }),
      el("span", {
        class: "bench-small",
        text:
          " Bars: the median over machines, green where faster than EBGeometry's default configuration, orange where " +
          "slower (within 3%: gray). Dots: each machine. Log scale, so 2× and ½× are as far from 1×.",
      })
    );
    const legend = el(
      "div",
      { class: "bench-legend" },
      el("span", { class: "bench-small", text: "Dots by CPU:" }),
      ["Intel", "AMD", "Apple", "Arm", "Other"].map((v) =>
        el("span", null, el("i", { class: "bench-key bench-v-" + v.toLowerCase() }), v)
      ),
      el("span", { class: "bench-small", text: "Hover a dot for the machine; click it for its page." })
    );

    node.append(title, svg, legend);
  }

  function drawTable(node, rows, runs, threads, unit) {
    const head = el(
      "tr",
      null,
      ["Library · configuration", "Machines", "vs EBGeometry", `Throughput (${unit} per second)`, "Build (ms)", "Answers"].map((h) =>
        el("th", { text: h })
      )
    );
    const baseRows = rows.find(([, rs]) => rs[0].baseline);
    const baseOk = baseRows ? baseRows[1].filter((r) => r.status !== "fail") : [];
    const baseRate = median(baseOk.map((r) => rateOf(r, threads)).filter((x) => x));
    const baseBuild = median(baseOk.map((r) => r.build_ms).filter((x) => x !== null));

    const body = rows.map(([name, rs]) => {
      const ok = rs.filter((r) => r.status !== "fail");
      const ratios = ok.map((r) => r.ratio).filter((x) => x);
      const statuses = ["ok", "explained", "fail"]
        .map((s) => [s, rs.filter((r) => r.status === s).length])
        .filter(([, n]) => n)
        .map(([s, n]) => n + " " + s)
        .join(", ");
      const spread = ratios.length > 1 ? " (" + ratio(Math.min(...ratios)) + "–" + ratio(Math.max(...ratios)) + ")" : "";
      const oneThreadOnly = !rs[0].baseline && !ratios.length && ok.some((r) => r.rate1) && threads !== "1";
      const builds = ok.map((r) => r.build_ms).filter((x) => x !== null);
      const buildMedian = median(builds);
      const rateMedian = median(ok.map((r) => rateOf(r, threads)).filter((x) => x));

      return el(
        "tr",
        { class: rs[0].baseline ? "bench-baseline" : null },
        el("td", { text: name + (rs[0].baseline ? " (baseline)" : "") }),
        el("td", { text: String(new Set(rs.map((r) => runs[r.run].machine)).size) }),
        el("td", { class: rs[0].baseline ? null : tone(median(ratios)), text: rs[0].baseline ? "1.00×" : oneThreadOnly ? "1 thread only" : ratio(median(ratios)) + spread }),
        el("td", { class: rs[0].baseline ? null : tone(rateMedian && baseRate ? rateMedian / baseRate : null), text: rate(rateMedian) }),
        el("td", { class: rs[0].baseline ? null : tone(buildMedian && baseBuild ? baseBuild / buildMedian : null), text: builds.length ? buildMedian.toFixed(1) : "–" }),
        el("td", { class: rs.some((r) => r.status === "fail") ? "bench-fail" : null, text: statuses })
      );
    });

    node.append(
      el(
        "table",
        { class: "bench-table" },
        el(
          "caption",
          null,
          el("strong", { text: "Medians over the machines. " }),
          `vs EBGeometry: throughput over EBGeometry's default configuration's on the same machine (higher is better; ` +
            `in brackets, the lowest and highest machine). Throughput: ${unit} per second (higher is better). Build: ` +
            "milliseconds (lower is better). Green: better than EBGeometry's default configuration; orange: worse; " +
            "uncolored: within 3%. Answers: ok (none differ), explained (only accepted differences, such as a grazing " +
            "ray), fail (shown, never compared)."
        ),
        el("thead", null, head),
        el("tbody", null, body)
      )
    );
  }

  // ------------------------------------------------------------------------------------------------
  // Machines
  // ------------------------------------------------------------------------------------------------

  function latestRuns(data) {
    const latest = new Map();
    data.runs.forEach((run, i) => latest.set(run.machine, Object.assign({ index: i }, run)));
    return [...latest.values()];
  }

  function machines(node, data) {
    const rows = latestRuns(data);

    if (!rows.length) {
      node.append(empty("No machines yet."));
      return;
    }

    const cols = [
      ["Machine", (r) => machineName(r)],
      ["Cores / threads", (r) => `${r.cpu.cores} / ${r.cpu.threads}`],
      ["Memory", (r) => (r.memory_gb ? r.memory_gb + " GB" : "–")],
      ["GPU", (r) => (r.gpus[0] || {}).name || "–"],
      ["OS", (r) => r.os.distribution || r.os.name],
      ["Compiler", (r) => `${r.build.compiler.id} ${r.build.compiler.version}`],
      ["EBGeometry", (r) => r.ebgeometry],
      ["Date", (r) => r.date.slice(0, 10)],
      ["Contributor", (r) => r.github || "–"],
    ];
    let sortCol = 7, sortDir = -1, query = "";
    const search = el("input", {
      type: "search",
      placeholder: "Filter machines…",
      oninput: (e) => {
        query = e.target.value.toLowerCase();
        draw();
      },
    });
    const tableNode = el("div");
    node.append(search, tableNode);

    function draw() {
      const shown = rows
        .filter((r) => !query || cols.some(([, f]) => String(f(r)).toLowerCase().includes(query)))
        .sort((a, b) => String(cols[sortCol][1](a)).localeCompare(String(cols[sortCol][1](b)), undefined, { numeric: true }) * sortDir);
      const head = el(
        "tr",
        null,
        cols.map(([h], i) =>
          el("th", {
            class: "bench-sortable",
            text: h + (i === sortCol ? (sortDir > 0 ? " ▲" : " ▼") : ""),
            onclick: () => {
              sortDir = i === sortCol ? -sortDir : 1;
              sortCol = i;
              draw();
            },
          })
        )
      );
      const body = shown.map((r) =>
        el(
          "tr",
          null,
          cols.map(([, f], i) =>
            el("td", null, i === 0 ? el("a", { href: machineLink(r.machine), text: f(r) }) : f(r))
          )
        )
      );
      tableNode.replaceChildren(el("table", { class: "bench-table" }, el("thead", null, head), el("tbody", null, body)));
    }

    draw();
  }

  function machine(node, data) {
    const id = node.dataset.machine;
    const its = data.runs.map((r, i) => Object.assign({ index: i }, r)).filter((r) => r.machine === id);

    if (!its.length) {
      node.append(empty("No runs of this machine."));
      return;
    }

    // The machines, each named by its latest run, for the machine selector.
    const latest = new Map();
    data.runs.forEach((r) => latest.set(r.machine, r));

    // The state, from the page's address (so that a view can be linked, and survives a change of machine) or the
    // defaults: the latest run and its first comparison.
    const hash = new URLSearchParams(location.hash.slice(1));
    const runKey = (r) => r.file.split("/").pop();
    const state = { input: hash.get("input") || "all", query: hash.get("query") || "all", precision: hash.get("precision") || "all" };
    let current = its.find((r) => runKey(r) === hash.get("run")) || its[its.length - 1];
    state.comparison = hash.get("comparison");

    const bar = el("div", { class: "bench-filters" });
    const contents = el("p", { class: "bench-contents" });
    const details = el("details", { class: "bench-machine-details" });
    const tables = el("div");
    const share = el("a", { class: "bench-share", href: "#", text: "link to this view" });

    node.append(bar, contents, details, tables);

    const select = (label, options, value, onchange) => {
      const s = el(
        "select",
        { onchange: (e) => onchange(e.target.value) },
        options.map(([v, t]) => el("option", { value: v, text: t }))
      );
      s.value = value;
      return el("label", null, el("span", { text: label }), s);
    };

    const groupKey = (x) => {
      const size = `${x.input} (${x.size.toLocaleString("en-US")} ${sizeUnitOf(x)})`;
      return [x.benchmark, size, `${x.query}, ${x.queries.toLocaleString("en-US")} ${x.unit}`, x.precision].join(" · ");
    };
    const title = (task) => (TASKS[task] ? TASKS[task].title + (isGpu(task) ? " (GPU)" : "") : task);
    const values = (xs, f) => [...new Set(xs.map(f))].sort();

    function draw() {
      const r = current;
      const results = withRatios(data, data.results.filter((x) => x.run === r.index), "all");
      const comparisons = Object.keys(TASKS).filter((t) => results.some((x) => x.benchmark === t));

      if (!comparisons.includes(state.comparison)) state.comparison = comparisons[0];

      const inTask = results.filter((x) => x.benchmark === state.comparison);
      const keep = (k, xs) => (state[k] === "all" || xs.includes(state[k]) ? state[k] : "all");
      const inputs = values(inTask, (x) => x.input);
      const queries = values(inTask, (x) => x.query);
      const precisions = values(inTask, (x) => x.precision);
      state.input = keep("input", inputs);
      state.query = keep("query", queries);
      state.precision = keep("precision", precisions);

      const params = new URLSearchParams();
      params.set("run", runKey(r));
      for (const k of ["comparison", "input", "query", "precision"]) params.set(k, state[k]);
      share.href = "#" + params.toString();
      history.replaceState(null, "", "#" + params.toString());

      const all = (xs) => [["all", "all"]].concat(xs.map((v) => [v, v]));
      bar.replaceChildren(
        select("Machine", [...latest.entries()].map(([m, run]) => [m, machineName(run)]), id, (m) => {
          if (m !== id) location.href = machineLink(m) + "#" + new URLSearchParams(
            { comparison: state.comparison, input: state.input, query: state.query, precision: state.precision }).toString();
        }),
        select("Run", its.map((x, i) => [String(i), `${x.date.slice(0, 10)} · EBGeometry ${x.ebgeometry} · suite ${x.suite}`]),
          String(its.indexOf(r)), (v) => { current = its[Number(v)]; draw(); }),
        select("Comparison", comparisons.map((t) => [t, title(t)]), state.comparison, (v) => { state.comparison = v; draw(); }),
        select("Input", all(inputs), state.input, (v) => { state.input = v; draw(); }),
        select("Query", all(queries), state.query, (v) => { state.query = v; draw(); }),
        select("Precision", all(precisions), state.precision, (v) => { state.precision = v; draw(); }),
        share
      );

      // Every comparison of the run, one click away.
      contents.replaceChildren(
        el("span", { class: "bench-small", text: "In this run: " }),
        ...comparisons.flatMap((t, i) => [
          i ? el("span", { class: "bench-small", text: " · " }) : null,
          t === state.comparison
            ? el("strong", { class: "bench-small", text: title(t) })
            : el("a", { href: "#", class: "bench-small", text: title(t), onclick: (e) => { e.preventDefault(); state.comparison = t; draw(); } }),
        ].filter(Boolean))
      );

      const cond = (r.conditions && r.conditions.before) || {};
      const items = [
        ["CPU", `${r.cpu.model} (${r.cpu.vendor}, ${r.cpu.arch})`],
        ["Cores / threads", `${r.cpu.cores} / ${r.cpu.threads}${r.cpu.hybrid ? ", hybrid" : ""}`],
        ["Instruction sets", (r.cpu.isa || []).join(", ") || "–"],
        ["Memory", r.memory_gb ? r.memory_gb + " GB" : "–"],
        ["GPU", r.gpus.map((g) => `${g.name} (driver ${g.driver})`).join(", ") || "–"],
        ["CUDA", r.cuda ? `${r.cuda.compiler.id} ${r.cuda.compiler.version}, toolkit ${r.cuda.toolkit}, ${r.cuda.flags || "default flags"}` : "–"],
        ["OS", r.os.distribution || `${r.os.name} ${r.os.release}`],
        ["Compiler", `${r.build.compiler.id} ${r.build.compiler.version}, ${r.build.flags}`],
        ["Libraries", Object.entries(r.libraries).map(([k, v]) => `${k} ${v.version}`).join(", ")],
        ["Run", `${r.date}, ${r.threads} threads, load ${cond.load ?? "?"}, governor ${cond.governor ?? "?"}`],
        ["Contributor", r.github || "–"],
        ["File", r.file],
      ];
      details.replaceChildren(
        el("summary", { text: `Machine details: ${r.cpu.model}${r.gpus.length ? ", " + r.gpus[0].name : ""}, ${r.date.slice(0, 10)}` }),
        el("dl", { class: "bench-details" }, items.flatMap(([k, v]) => [el("dt", { text: k }), el("dd", { text: v })]))
      );

      const shown = inTask.filter(
        (x) =>
          (state.input === "all" || x.input === state.input) &&
          (state.query === "all" || x.query === state.query) &&
          (state.precision === "all" || x.precision === state.precision)
      );
      const groups = new Map();

      for (const x of shown) {
        const k = groupKey(x);
        if (!groups.has(k)) groups.set(k, []);
        groups.get(k).push(x);
      }

      tables.replaceChildren(
        el("p", {
          class: "bench-small",
          text:
            "In every table: build time in milliseconds (lower is better); throughput in queries or rays per second " +
            "(higher is better); vs EBGeometry, the throughput on every thread over EBGeometry's default " +
            "configuration's in this run (higher is better). Green: better than EBGeometry's default configuration; " +
            "orange: worse; uncolored: within 3%.",
        }),
        ...[...groups.entries()].map(([k, xs]) => {
          const b = xs.find((x) => x.baseline);
          const onGpu = xs[0].device === "gpu";
          return el(
            "div",
            null,
            el("h3", { text: k }),
            el(
              "div",
              { class: "bench-tablewrap" },
              el(
                "table",
                { class: "bench-table" },
                el(
                  "thead",
                  null,
                  el("tr", null, ["Library · configuration", "Build (ms)", onGpu ? "" : `1 thread (${xs[0].unit}/s)`, onGpu ? `GPU (${xs[0].unit}/s)` : `${r.threads} threads (${xs[0].unit}/s)`, "vs EBGeometry", "Answers"].map((h) => el("th", { text: h })))
                ),
                el(
                  "tbody",
                  null,
                  xs.map((x) =>
                    el(
                      "tr",
                      { class: x.baseline ? "bench-baseline" : null },
                      el("td", { text: configName(x) + (x.baseline ? " (baseline)" : "") }),
                      el("td", { class: x.baseline || !b || !x.build_ms ? null : tone(b.build_ms / x.build_ms), text: x.build_ms !== null ? x.build_ms.toFixed(1) : "–" }),
                      el("td", { class: x.baseline || !b || !x.rate1 ? null : tone(x.rate1 / b.rate1), text: rate(x.rate1) }),
                      el("td", { class: x.baseline || !b || !x.rateN ? null : tone(x.rateN / b.rateN), text: rate(x.rateN) }),
                      el("td", { class: x.baseline ? null : tone(x.ratio), text: x.baseline ? "1.00×" : ratio(x.ratio) }),
                      el("td", { class: x.status === "fail" ? "bench-fail" : null, text: x.status })
                    )
                  )
                )
              )
            )
          );
        })
      );
    }

    draw();
  }

  // ------------------------------------------------------------------------------------------------

  document.addEventListener("DOMContentLoaded", () => {
    const nodes = document.querySelectorAll(".bench-grid, .bench-comparison, .bench-machines, .bench-machine");
    if (!nodes.length) return;

    loadData()
      .then((data) => {
        let comparisons = 0;
        nodes.forEach((n) => {
          if (n.classList.contains("bench-grid")) grid(n, data);
          else if (n.classList.contains("bench-comparison")) comparison(n, data, comparisons++);
          else if (n.classList.contains("bench-machines")) machines(n, data);
          else machine(n, data);
        });
      })
      .catch((e) => nodes.forEach((n) => n.append(empty("The results could not be loaded: " + e))));
  });
})();
