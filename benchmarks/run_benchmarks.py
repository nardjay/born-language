#!/usr/bin/env python3
"""Reproducible Born vs C vs C++ benchmarks.

Workloads (identical algorithms in each language):
  Fair workloads take their size from stdin, so no compiler can
  pre-compute the answer: fib-input, loop-input, nested loops,
  call-heavy, list push/sum, string building, record access, and
  empty-program startup. The original loop10m/fib30 rows (constant
  size) and compile time are kept for continuity; gcc/g++ constant-
  fold the loop10m sum, so that row is not a loop-speed comparison.

Method:
  * C is built with `gcc -O2`, C++ with `g++ -O2`, Born with
    `born build --target linux`.
  * Every program's output is verified against the expected value
    before any timing happens. A mismatch aborts the run.
  * Each workload is timed over repeated whole-process runs using
    time.perf_counter() around subprocess.run(). One warm-up run per
    program is discarded. Languages are interleaved round by round
    so machine load drift is shared across them instead of landing
    on whichever language ran last.
  * The reported figure is the median wall time in milliseconds;
    min and max are reported alongside it.
  * Binary sizes are recorded from the same builds.

Usage:
  python3 run_benchmarks.py                  # print the markdown tables
  python3 run_benchmarks.py --write-results  # also write RESULTS.md
  python3 run_benchmarks.py --runs 15        # more repetitions (min 7)
  python3 run_benchmarks.py --json-out base.json
                                             # also save a JSON snapshot
  python3 run_benchmarks.py --compare base.json
                                             # rerun and diff Born medians
                                             # against a saved snapshot
  python3 run_benchmarks.py --born ../born-born2
                                             # benchmark another compiler

One command reruns everything and, with --compare, prints a
per-workload Born median diff against the baseline snapshot
(negative = faster now). Compare only snapshots from the same
machine; the snapshot records machine and compiler versions so
a mismatch is visible.

The Born compiler is expected at ../born relative to this file. If it
is missing, it is rebuilt from ../src/born.cpp before benchmarking
(that rebuild is not part of any timed measurement).
"""

import argparse
import json
import platform
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

BENCH_DIR = Path(__file__).resolve().parent
ROOT_DIR = BENCH_DIR.parent
BORN = ROOT_DIR / "born"

WORKLOADS = [
    # (key, label, source stem, stdin, expected stdout)
    ("fib-input", "fib-input (fib(32), n from stdin)", "fib-input",
     "32\n", "2178309"),
    ("loop-input", "loop-input (sum 0..n-1, n=50M from stdin)",
     "loop-input", "50000000\n", "1249999975000000"),
    ("nested", "nested loops (3000x3000, n from stdin)", "nested",
     "3000\n", "431999815"),
    ("calls", "call-heavy (20M small calls, n from stdin)", "calls",
     "20000000\n", "1790014900657"),
    ("list", "list push/sum (2M, n from stdin)", "list",
     "2000000\n", "999000000"),
    ("string", "string building (8000 concats, n from stdin)", "string",
     "8000\n", "40000"),
    ("record", "record access (1M records, n from stdin)", "record",
     "1000000\n", "497999997"),
    ("empty", "empty program (startup)", "empty", "", ""),
    ("loop", "loop10m (sum 0..9,999,999, constant)", "loop", "",
     "49999995000000"),
    ("fib", "fib30 (recursive fib(30), constant)", "fib", "", "832040"),
]
LANGUAGES = ["Born", "C", "C++"]
SOURCE_EXT = {"Born": ".born", "C": ".c", "C++": ".cpp"}


def build_command(language, source, output):
    if language == "Born":
        return [str(BORN), "build", str(source), "-o", str(output),
                "--target", "linux"]
    if language == "C":
        return ["gcc", "-O2", "-o", str(output), str(source)]
    return ["g++", "-O2", "-o", str(output), str(source)]


def run_checked(command, **kwargs):
    result = subprocess.run(command, capture_output=True, text=True,
                            timeout=300, **kwargs)
    if result.returncode != 0:
        raise SystemExit(
            f"command failed ({result.returncode}): {' '.join(map(str, command))}\n"
            f"stdout: {result.stdout}\nstderr: {result.stderr}")
    return result


def ensure_born_compiler():
    if BORN.is_file():
        return
    source = ROOT_DIR / "src" / "born.cpp"
    if not source.is_file():
        raise SystemExit(f"Born compiler not found at {BORN} and no source at {source}")
    print(f"Born compiler missing; rebuilding from {source}", file=sys.stderr)
    run_checked(["g++", "-O2", "-std=c++17", "-o", str(BORN), str(source)])


def time_command(command, stdin=""):
    """Wall time of one whole-process run, in milliseconds."""
    start = time.perf_counter()
    result = subprocess.run(command, input=stdin.encode(),
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, timeout=300)
    elapsed_ms = (time.perf_counter() - start) * 1000.0
    if result.returncode != 0:
        raise SystemExit(f"timed command failed ({result.returncode}): {command}")
    return elapsed_ms


def summarise(samples):
    return {
        "median": statistics.median(samples),
        "min": min(samples),
        "max": max(samples),
        "samples": samples,
    }


def cpu_model():
    try:
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or "unknown"


def first_line(command):
    try:
        out = run_checked(command).stdout.strip().splitlines()
        return out[0] if out else "unknown"
    except SystemExit:
        return "unknown"


def machine_details():
    uname = platform.uname()
    return {
        "date_utc": datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M UTC"),
        "uname": f"{uname.system} {uname.node} {uname.release} {uname.machine}",
        "cpu": cpu_model(),
        "python": platform.python_version(),
        "born_version": first_line([str(BORN), "--version"]),
        "gcc_version": first_line(["gcc", "--version"]),
        "gpp_version": first_line(["g++", "--version"]),
    }


def fmt_ms(value):
    return f"{value:.2f}"


def ratio(value, reference):
    return f"{value / reference:.2f}x" if reference else "n/a"


def markdown_tables(runtime, compile_time, sizes, runs):
    lines = []
    lines.append(f"Median wall time over {runs} timed runs per program "
                 f"(plus 1 discarded warm-up run each), milliseconds. "
                 f"Lower is faster. Ratio is relative to C.")
    lines.append("")
    lines.append("| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |")
    lines.append("|---|---:|---:|---:|---:|")
    for key, label, _stem, _stdin, _expected in WORKLOADS:
        r = runtime[key]
        lines.append(
            f"| {label} | {fmt_ms(r['Born']['median'])} | "
            f"{fmt_ms(r['C']['median'])} | {fmt_ms(r['C++']['median'])} | "
            f"{ratio(r['Born']['median'], r['C']['median'])} |")
    lines.append(
        f"| compile fib program | {fmt_ms(compile_time['Born']['median'])} | "
        f"{fmt_ms(compile_time['C']['median'])} | "
        f"{fmt_ms(compile_time['C++']['median'])} | "
        f"{ratio(compile_time['Born']['median'], compile_time['C']['median'])} |")
    lines.append("")
    lines.append("Spread of the timed runs (min - max, ms):")
    lines.append("")
    lines.append("| Workload | Born | C | C++ |")
    lines.append("|---|---|---|---|")
    for key, label, _stem, _stdin, _expected in WORKLOADS:
        r = runtime[key]
        lines.append(
            f"| {label} | {fmt_ms(r['Born']['min'])} - {fmt_ms(r['Born']['max'])} | "
            f"{fmt_ms(r['C']['min'])} - {fmt_ms(r['C']['max'])} | "
            f"{fmt_ms(r['C++']['min'])} - {fmt_ms(r['C++']['max'])} |")
    lines.append(
        f"| compile fib program | "
        f"{fmt_ms(compile_time['Born']['min'])} - {fmt_ms(compile_time['Born']['max'])} | "
        f"{fmt_ms(compile_time['C']['min'])} - {fmt_ms(compile_time['C']['max'])} | "
        f"{fmt_ms(compile_time['C++']['min'])} - {fmt_ms(compile_time['C++']['max'])} |")
    lines.append("")
    lines.append("Binary sizes (bytes):")
    lines.append("")
    lines.append("| Program | Born | C | C++ |")
    lines.append("|---|---:|---:|---:|")
    for key, label, stem, _stdin, _expected in WORKLOADS:
        s = sizes[key]
        lines.append(f"| {stem} | {s['Born']:,} | {s['C']:,} | {s['C++']:,} |")
    return "\n".join(lines)


def results_document(runtime, compile_time, sizes, runs, machine):
    tables = markdown_tables(runtime, compile_time, sizes, runs)
    return f"""# Born benchmark results

Measured {machine['date_utc']} by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

## Results

{tables}

## Workloads

Identical algorithms in Born, C, and C++ (one `.born`/`.c`/`.cpp`
triple per workload in this directory). Fair workloads read their
size from stdin, so no compiler can pre-compute the answer:

- **fib-input** — recursive fib(32), n from stdin.
- **loop-input** — sum 0..n-1, n=50,000,000 from stdin.
- **nested** — 3000x3000 nested loops, `(i*31+j) % 97` summed.
- **calls** — 20M calls to a small multi-statement function.
- **list** — push 2M ints into a list, then sum by iteration.
- **string** — 8000 concatenations of `"born!"`, print length.
  The C/C++ version does the same naive realloc-and-copy each time.
- **record** — create 1M records in a list, sum fields.
  The C/C++ version heap-allocates each record the same way.
- **empty** — empty program; whole-process startup cost.
- **loop10m / fib30** — original constant-size rows, kept for
  continuity. gcc/g++ constant-fold the loop10m sum (see below).
- **compile** — time to compile the fib program: `born build` vs
  `gcc -O2` vs `g++ -O2`.

## Method

- C built with `gcc -O2`, C++ with `g++ -O2`, Born with
  `born build --target linux` (native Linux ELF).
- Outputs verified before timing: every program printed exactly the
  expected value. Timing only started after verification passed.
- {runs} timed whole-process runs per program, plus 1 discarded warm-up
  run each. Each run is timed with Python `time.perf_counter()` around
  `subprocess.run()`, so process start-up and printing are included.
  Languages are interleaved round by round so machine load drift is
  shared across them. The headline figure is the median.
- Compile time is the same method applied to the compiler invocation,
  recompiling the fib source on every run.
- Binary sizes are the file sizes of the built executables.

## Reading the loop row

The loop bound is known at compile time, so an optimizing compiler can
evaluate the sum during compilation and emit the constant instead of a
loop. The C and C++ loop figures therefore largely reflect process
start-up, while the Born figure includes executing the loop. Read that
row as a compiler-optimization comparison, not as raw loop throughput.
The fib row runs the same recursive computation in all three languages.

## Machine

- Date: {machine['date_utc']}
- System: {machine['uname']}
- CPU: {machine['cpu']}
- Born compiler: {machine['born_version']}
- gcc: {machine['gcc_version']}
- g++: {machine['gpp_version']}
- Python (timing harness): {machine['python']}

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
python3 run_benchmarks.py --json-out base.json   # save a snapshot
python3 run_benchmarks.py --compare base.json    # rerun + diff vs snapshot
```
"""



def compare_table(current, baseline):
    lines = ["", "## Born median vs baseline", "",
             f"Baseline: {baseline['machine'].get('born_version', '?')} on "
             f"{baseline['machine'].get('cpu', '?')} "
             f"({baseline['machine'].get('date_utc', '?')})",
             f"Current:  {current['machine'].get('born_version', '?')} on "
             f"{current['machine'].get('cpu', '?')} "
             f"({current['machine'].get('date_utc', '?')})", "",
             "| Workload | Baseline (ms) | Current (ms) | Change |",
             "|---|---:|---:|---:|"]
    rows = [(key, baseline["runtime_ms"].get(key, {}).get("Born"),
             current["runtime_ms"].get(key, {}).get("Born"))
            for key in current["runtime_ms"]]
    rows.append(("compile fib",
                 baseline.get("compile_ms", {}).get("Born"),
                 current["compile_ms"].get("Born")))
    for key, base, cur in rows:
        if base is None or cur is None:
            lines.append(f"| {key} | - | - | (missing) |")
        else:
            change = (cur - base) / base * 100.0 if base else 0.0
            lines.append(f"| {key} | {base:.2f} | {cur:.2f} | {change:+.1f}% |")
    lines.append("")
    lines.append("Negative change = faster now. Whole-process medians on a "
                 "shared machine move a few percent run to run; treat "
                 "small changes as noise.")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--runs", type=int, default=11,
                        help="timed runs per program (default 11, minimum 7)")
    parser.add_argument("--write-results", action="store_true",
                        help="write RESULTS.md next to this script")
    parser.add_argument("--json-out", metavar="PATH",
                        help="also write a JSON snapshot of this run")
    parser.add_argument("--compare", metavar="PATH",
                        help="JSON snapshot from --json-out to diff against")
    parser.add_argument("--born", metavar="PATH",
                        help="Born compiler to benchmark (default ../born)")
    args = parser.parse_args()
    if args.runs < 7:
        parser.error("--runs must be at least 7")

    if args.born:
        global BORN
        BORN = Path(args.born).resolve()
        if not BORN.is_file():
            parser.error(f"--born compiler not found: {BORN}")
    ensure_born_compiler()
    machine = machine_details()

    with tempfile.TemporaryDirectory(prefix="born-benchmarks-") as tmp:
        tmp = Path(tmp)
        binaries = {}   # (workload key, language) -> Path
        sizes = {}      # workload key -> language -> bytes

        # Build everything, then verify outputs before any timing.
        for key, _label, stem, _stdin, _expected in WORKLOADS:
            sizes[key] = {}
            for language in LANGUAGES:
                source = BENCH_DIR / f"{stem}{SOURCE_EXT[language]}"
                output = tmp / f"{stem}-{language.replace('+', 'p')}"
                run_checked(build_command(language, source, output))
                binaries[(key, language)] = output
                sizes[key][language] = output.stat().st_size

        for key, label, _stem, stdin, expected in WORKLOADS:
            for language in LANGUAGES:
                out = run_checked([str(binaries[(key, language)])],
                                  input=stdin).stdout.strip()
                if out != expected:
                    raise SystemExit(
                        f"output mismatch: {label} in {language} printed "
                        f"{out!r}, expected {expected!r}. Not timing.")
                print(f"verified {label} [{language}] -> {out}", file=sys.stderr)

        # Runtime: one warm-up each, then interleaved timed rounds.
        runtime = {}
        for key, _label, _stem, stdin, _expected in WORKLOADS:
            for language in LANGUAGES:
                time_command([str(binaries[(key, language)])], stdin)  # warm-up
            samples = {language: [] for language in LANGUAGES}
            for _ in range(args.runs):
                for language in LANGUAGES:
                    samples[language].append(
                        time_command([str(binaries[(key, language)])], stdin))
            runtime[key] = {language: summarise(samples[language])
                            for language in LANGUAGES}

        # Compile time for the fib program, interleaved the same way.
        fib_sources = {language: BENCH_DIR / f"fib{SOURCE_EXT[language]}"
                       for language in LANGUAGES}
        compile_outputs = {language: tmp / f"fib-compile-{language.replace('+', 'p')}"
                           for language in LANGUAGES}
        for language in LANGUAGES:  # warm-up compiles, discarded
            time_command(build_command(language, fib_sources[language],
                                       compile_outputs[language]))
        compile_samples = {language: [] for language in LANGUAGES}
        for _ in range(args.runs):
            for language in LANGUAGES:
                compile_samples[language].append(time_command(
                    build_command(language, fib_sources[language],
                                  compile_outputs[language])))
        compile_time = {language: summarise(compile_samples[language])
                        for language in LANGUAGES}

    print(markdown_tables(runtime, compile_time, sizes, args.runs))

    snapshot = {
        "machine": machine,
        "runs": args.runs,
        "runtime_ms": {key: {lang: runtime[key][lang]["median"]
                             for lang in LANGUAGES} for key in runtime},
        "compile_ms": {lang: compile_time[lang]["median"]
                       for lang in LANGUAGES},
        "sizes": sizes,
    }
    if args.json_out:
        Path(args.json_out).write_text(json.dumps(snapshot, indent=2) + "\n")
        print(f"\nwrote {args.json_out}", file=sys.stderr)
    if args.compare:
        baseline = json.loads(Path(args.compare).read_text())
        print(compare_table(snapshot, baseline))

    if args.write_results:
        document = results_document(runtime, compile_time, sizes,
                                    args.runs, machine)
        target = BENCH_DIR / "RESULTS.md"
        target.write_text(document)
        print(f"\nwrote {target}", file=sys.stderr)


if __name__ == "__main__":
    main()
