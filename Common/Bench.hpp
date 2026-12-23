// SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
//
// SPDX-License-Identifier: GPL-3.0-or-later

// What every benchmark program shares: the common command-line options, timing (a warm-up, then
// repetitions, reported as median, min and max), the thread harness, a fixed random sequence, and the
// results each program writes with --json. Nothing here includes EBGeometry or a comparison library.
//
// A program's results are a list of Bench::Result, written as
//   {"benchmark": "<name>", "results": [ ... ]}
// The driver (bench.py) adds the machine, the build and the libraries, and merges the programs' files
// into one results file (see Docs/ResultsFormat.md).

#ifndef BENCHMARKS_COMMON_BENCH_HPP
#define BENCHMARKS_COMMON_BENCH_HPP

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <sched.h>
#endif

namespace Bench {

// ---------------------------------------------------------------------------------------------
// Options every program takes
// ---------------------------------------------------------------------------------------------

struct Options
{
  std::string json;            // write the results here (empty: do not)
  bool        quick   = false; // small sizes and few repetitions: a check that everything runs
  int         reps    = 5;     // timed repetitions after one warm-up
  int         threads = 0;     // threads of the multi-threaded runs; 0 = std::thread::hardware_concurrency()
  int         pinCpu  = -1;    // pin single-thread runs to this CPU (-1: no pinning; Linux only)

  // Arguments that are not common options, for the program to parse.
  std::vector<std::string> rest;
};

inline const char*
commonUsage()
{
  return "  --json FILE    write the results to FILE\n"
         "  --quick        small sizes and 2 repetitions: checks that everything runs, measures nothing\n"
         "  --reps R       timed repetitions after one warm-up (default 5)\n"
         "  --threads N    threads of the multi-threaded runs (default: every hardware thread)\n"
         "  --pin-cpu C    pin the single-thread runs to CPU C (Linux)\n";
}

// Parses the common options; anything else is left in Options::rest. --quick sets reps to 2 unless
// --reps is given.
inline Options
parse(int argc, char** argv)
{
  Options o;
  bool    repsGiven = false;

  for (int i = 1; i < argc; i++) {
    const std::string a    = argv[i];
    auto              next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", a.c_str());
        std::exit(1);
      }
      return argv[++i];
    };

    if (a == "--json") {
      o.json = next();
    }
    else if (a == "--quick") {
      o.quick = true;
    }
    else if (a == "--reps") {
      o.reps    = std::stoi(next());
      repsGiven = true;
    }
    else if (a == "--threads") {
      o.threads = std::stoi(next());
    }
    else if (a == "--pin-cpu") {
      o.pinCpu = std::stoi(next());
    }
    else {
      o.rest.push_back(a);
    }
  }

  if (o.quick && !repsGiven) {
    o.reps = 2;
  }

  if (o.threads <= 0) {
    o.threads = int(std::thread::hardware_concurrency());
  }

  o.reps = std::max(1, o.reps);

  return o;
}

// ---------------------------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------------------------

inline double
now()
{
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Stats
{
  double median = 0.0;
  double min    = 0.0;
  double max    = 0.0;
};

inline Stats
stats(std::vector<double> a_values)
{
  if (a_values.empty()) {
    return Stats{};
  }

  std::sort(a_values.begin(), a_values.end());
  const std::size_t n = a_values.size();
  const double      m = (n % 2) ? a_values[n / 2] : 0.5 * (a_values[n / 2 - 1] + a_values[n / 2]);

  return Stats{m, a_values.front(), a_values.back()};
}

// Seconds of each of a_reps timed calls of a_f, after one untimed warm-up call.
template <class F>
std::vector<double>
timeRuns(const int a_reps, F&& a_f)
{
  std::vector<double> seconds;

  for (int r = -1; r < a_reps; r++) {
    const double t0 = now();
    a_f();
    const double t1 = now();

    if (r >= 0) {
      seconds.push_back(t1 - t0);
    }
  }

  return seconds;
}

// Milliseconds per call: median, min, max.
template <class F>
Stats
timeMs(const int a_reps, F&& a_f)
{
  std::vector<double> ms = timeRuns(a_reps, a_f);

  for (auto& t : ms) {
    t *= 1.0e3;
  }

  return stats(ms);
}

// Items per second, for a call that processes a_items items: median, min, max.
template <class F>
Stats
timeRate(const int a_reps, const std::size_t a_items, F&& a_f)
{
  std::vector<double> rates = timeRuns(a_reps, a_f);

  for (auto& t : rates) {
    t = double(a_items) / t;
  }

  return stats(rates);
}

// ---------------------------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------------------------

// Pin the calling thread (and the threads it spawns later) to one CPU, or release it (a_cpu < 0).
// Does nothing outside Linux.
inline void
pin([[maybe_unused]] const int a_cpu)
{
#if defined(__linux__)
  cpu_set_t set;
  CPU_ZERO(&set);

  if (a_cpu >= 0) {
    CPU_SET(a_cpu, &set);
  }
  else {
    for (int c = 0; c < CPU_SETSIZE; c++) {
      CPU_SET(c, &set);
    }
  }

  sched_setaffinity(0, sizeof(set), &set);
#endif
}

// Items [0, a_n) in chunks of a_chunk; chunk c goes to thread c % a_threads (static, round-robin, so
// that the threads share easy and hard regions alike). a_f(begin, count) is called for each chunk.
// With one thread, everything runs on the caller.
template <class F>
void
parallelChunks(const std::size_t a_n, const int a_threads, const std::size_t a_chunk, F&& a_f)
{
  const std::size_t chunks = (a_n + a_chunk - 1) / a_chunk;

  auto work = [&](const int a_tid) {
    for (std::size_t c = std::size_t(a_tid); c < chunks; c += std::size_t(a_threads)) {
      const std::size_t b = c * a_chunk;
      a_f(b, std::min(a_n, b + a_chunk) - b);
    }
  };

  if (a_threads <= 1) {
    work(0);
    return;
  }

  std::vector<std::thread> pool;
  pool.reserve(std::size_t(a_threads));

  for (int t = 0; t < a_threads; t++) {
    pool.emplace_back(work, t);
  }

  for (auto& t : pool) {
    t.join();
  }
}

// ---------------------------------------------------------------------------------------------
// Random numbers
// ---------------------------------------------------------------------------------------------

// splitmix64: a fixed, platform-independent random sequence (unlike the standard distributions), so
// that every machine draws the same inputs.
struct Rng
{
  uint64_t s;

  uint64_t
  next()
  {
    uint64_t z = (s += 0x9e3779b97f4a7c15ull);
    z          = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z          = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
  }

  // Uniform in [0, 1).
  double
  uniform()
  {
    return double(next() >> 11) * 0x1.0p-53;
  }

  // Standard normal (Box-Muller).
  double
  normal()
  {
    const double u = 1.0 - uniform(); // (0, 1]
    const double v = uniform();
    return std::sqrt(-2.0 * std::log(u)) * std::cos(6.283185307179586 * v);
  }
};

// ---------------------------------------------------------------------------------------------
// Results
// ---------------------------------------------------------------------------------------------

// One comparison of a library's answers with a reference.
struct Check
{
  std::string                        reference;       // "brute-force", or the reference library's configuration
  std::size_t                        checked     = 0; // answers compared
  std::size_t                        mismatches  = 0; // answers that differ, explained or not
  std::size_t                        unexplained = 0;
  std::map<std::string, std::size_t> explained; // mismatch class -> count
};

// One measured throughput. On a GPU, threads is 0: the whole device.
struct Rate
{
  int   threads = 1;
  Stats stats;
};

// One build time.
struct Build
{
  int   threads = 1;
  Stats stats;
};

// One result: a library, in one configuration, doing one query on one input.
struct Result
{
  std::string benchmark;     // the task, e.g. "nearest-neighbor"
  std::string input;         // e.g. "uniform-cube", "armadillo"
  std::size_t inputSize = 0; // points, triangles, ...
  uint64_t    seed      = 0;
  std::string query;          // e.g. "nearest-k1"
  std::string precision;      // "float" or "double"
  std::string device = "cpu"; // where the queries ran: "cpu", or "gpu" (whose rates are at threads 0: the device)
  std::string unit;           // what throughput counts per second: "queries", "rays"
  std::size_t queries = 0;

  std::string                                      contender;     // the library
  std::string                                      configuration; // its configuration's name
  std::vector<std::pair<std::string, std::string>> params;        // code-selecting parameters
  bool baseline = false; // EBGeometry's default configuration: what the others are compared with

  std::vector<Build>         builds;
  std::vector<Rate>          rates;
  std::optional<std::size_t> memoryBytes;
  std::vector<Check>         checks;

  // "ok": no mismatches; "explained": only mismatches of accepted classes; "fail": any other.
  std::string
  status() const
  {
    bool any = false;

    for (const auto& c : checks) {
      if (c.unexplained > 0) {
        return "fail";
      }

      any = any || c.mismatches > 0;
    }

    return any ? "explained" : "ok";
  }
};

inline std::string
quote(const std::string& a_s)
{
  std::string out = "\"";

  for (const char c : a_s) {
    switch (c) {
    case '"': {
      out += "\\\"";

      break;
    }
    case '\\': {
      out += "\\\\";

      break;
    }
    case '\n': {
      out += "\\n";

      break;
    }
    default: {
      if (static_cast<unsigned char>(c) < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
        out += buf;
      }
      else {
        out += c;
      }
    }
    }
  }

  return out + "\"";
}

inline std::string
number(const double a_x)
{
  if (!std::isfinite(a_x)) {
    return "null";
  }

  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.6g", a_x);
  return buf;
}

inline std::string
statsJson(const Stats& a_s)
{
  return "\"median\": " + number(a_s.median) + ", \"min\": " + number(a_s.min) + ", \"max\": " + number(a_s.max);
}

inline std::string
toJson(const Result& r)
{
  std::ostringstream os;

  os << "    {\n";
  os << "      \"benchmark\": " << quote(r.benchmark) << ",\n";
  os << "      \"input\": {\"name\": " << quote(r.input) << ", \"size\": " << r.inputSize << ", \"seed\": " << r.seed
     << "},\n";
  os << "      \"query\": " << quote(r.query) << ", \"queries\": " << r.queries << ", \"unit\": " << quote(r.unit)
     << ",\n";
  os << "      \"precision\": " << quote(r.precision) << ",\n";
  os << "      \"device\": " << quote(r.device) << ",\n";
  os << "      \"contender\": " << quote(r.contender) << ",\n";
  os << "      \"configuration\": {\"name\": " << quote(r.configuration) << ", \"params\": {";

  for (std::size_t i = 0; i < r.params.size(); i++) {
    os << (i ? ", " : "") << quote(r.params[i].first) << ": " << quote(r.params[i].second);
  }

  os << "}},\n";
  os << "      \"baseline\": " << (r.baseline ? "true" : "false") << ",\n";
  os << "      \"build_ms\": [";

  for (std::size_t i = 0; i < r.builds.size(); i++) {
    os << (i ? ", " : "") << "{\"threads\": " << r.builds[i].threads << ", " << statsJson(r.builds[i].stats) << "}";
  }

  os << "],\n";
  os << "      \"throughput\": [";

  for (std::size_t i = 0; i < r.rates.size(); i++) {
    os << (i ? ", " : "") << "{\"threads\": " << r.rates[i].threads << ", " << statsJson(r.rates[i].stats) << "}";
  }

  os << "],\n";
  os << "      \"memory_bytes\": " << (r.memoryBytes ? std::to_string(*r.memoryBytes) : std::string("null")) << ",\n";
  os << "      \"answers\": {\"status\": " << quote(r.status()) << ", \"checks\": [";

  for (std::size_t i = 0; i < r.checks.size(); i++) {
    const Check& c = r.checks[i];
    os << (i ? ", " : "") << "{\"reference\": " << quote(c.reference) << ", \"checked\": " << c.checked
       << ", \"mismatches\": " << c.mismatches << ", \"unexplained\": " << c.unexplained << ", \"explained\": {";

    std::size_t j = 0;

    for (const auto& [k, n] : c.explained) {
      os << (j++ ? ", " : "") << quote(k) << ": " << n;
    }

    os << "}}";
  }

  os << "]}\n";
  os << "    }";

  return os.str();
}

// Writes {"benchmark": ..., "results": [...]} to a_file. Returns false if the file cannot be written.
inline bool
write(const std::string& a_file, const std::string& a_benchmark, const std::vector<Result>& a_results)
{
  std::ofstream f(a_file);

  if (!f) {
    return false;
  }

  f << "{\n  \"benchmark\": " << quote(a_benchmark) << ",\n  \"results\": [\n";

  for (std::size_t i = 0; i < a_results.size(); i++) {
    f << toJson(a_results[i]) << (i + 1 < a_results.size() ? ",\n" : "\n");
  }

  f << "  ]\n}\n";

  return bool(f);
}

// ---------------------------------------------------------------------------------------------
// The terminal report
// ---------------------------------------------------------------------------------------------

// "4.27 M/s" for a rate in items per second.
inline std::string
rateString(const double a_perSecond)
{
  char buf[32];

  if (a_perSecond >= 1.0e9) {
    std::snprintf(buf, sizeof(buf), "%.2f G/s", a_perSecond * 1.0e-9);
  }
  else if (a_perSecond >= 1.0e6) {
    std::snprintf(buf, sizeof(buf), "%.2f M/s", a_perSecond * 1.0e-6);
  }
  else {
    std::snprintf(buf, sizeof(buf), "%.1f k/s", a_perSecond * 1.0e-3);
  }

  return buf;
}

// The rate of a result at a_threads, if measured.
inline const Rate*
rateAt(const Result& a_r, const int a_threads)
{
  for (const auto& rate : a_r.rates) {
    if (rate.threads == a_threads) {
      return &rate;
    }
  }

  return nullptr;
}

// Prints the results of one comparison group (same benchmark, input, query, precision) as a table:
// build, throughput on 1 and all threads, the ratio to the baseline at all threads, and the answers.
// Results are grouped in the order they first appear.
inline void
report(const std::vector<Result>& a_results, const int a_threads)
{
  std::vector<std::string> keys;

  auto keyOf = [](const Result& r) { return r.input + " / " + r.query + " / " + r.precision; };

  for (const auto& r : a_results) {
    if (std::find(keys.begin(), keys.end(), keyOf(r)) == keys.end()) {
      keys.push_back(keyOf(r));
    }
  }

  for (const auto& key : keys) {
    const Result* base = nullptr;

    for (const auto& r : a_results) {
      if (keyOf(r) == key && r.baseline) {
        base = &r;
      }
    }

    const Result* first = nullptr;

    for (const auto& r : a_results) {
      if (keyOf(r) == key) {
        first = &r;
        break;
      }
    }

    std::printf("\n%s · %s (%zu) · %s · %s, %zu %s\n",
                first->benchmark.c_str(),
                first->input.c_str(),
                first->inputSize,
                first->query.c_str(),
                first->precision.c_str(),
                first->queries,
                first->unit.c_str());
    std::printf("  %-44s %10s %12s %12s %10s   %s\n",
                "",
                "build ms",
                a_threads == 0 ? "" : "1 thread",
                a_threads == 0 ? "GPU" : (std::to_string(a_threads) + " threads").c_str(),
                "vs base",
                "answers");

    for (const auto& r : a_results) {
      if (keyOf(r) != key) {
        continue;
      }

      const Rate* r1 = rateAt(r, 1);
      const Rate* rN = rateAt(r, a_threads);
      const Rate* bN = base ? rateAt(*base, a_threads) : nullptr;

      char ratio[16] = "-";

      if (rN && bN && bN->stats.median > 0.0) {
        std::snprintf(ratio, sizeof(ratio), "%.2fx", rN->stats.median / bN->stats.median);
      }

      char build[16] = "-";

      if (!r.builds.empty()) {
        std::snprintf(build, sizeof(build), "%.1f", r.builds.front().stats.median);
      }

      const std::string name = r.contender + " " + r.configuration + (r.baseline ? " *" : "");

      std::printf("  %-44s %10s %12s %12s %10s   %s\n",
                  name.c_str(),
                  build,
                  r1 ? rateString(r1->stats.median).c_str() : "-",
                  rN ? rateString(rN->stats.median).c_str() : "-",
                  ratio,
                  r.status().c_str());
    }
  }

  if (a_threads == 0) {
    std::printf("\n  * the baseline: \"vs base\" is each configuration's GPU throughput over the baseline's.\n");
  }
  else {
    std::printf("\n  * the baseline: \"vs base\" is each configuration's %d-thread throughput over the baseline's.\n",
                a_threads);
  }
}

} // namespace Bench

#endif
