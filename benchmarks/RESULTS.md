# Born benchmark results

Measured 2027-01-02 11:43 UTC by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

## Results

Median wall time over 11 timed runs per program (plus 1 discarded warm-up run each), milliseconds. Lower is faster. Ratio is relative to C.

| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 1.46 | 7.63 | 7.67 | 0.19x |
| loop-input (sum 0..n-1, n=50M from stdin) | 16.00 | 32.09 | 32.17 | 0.50x |
| nested loops (3000x3000, n from stdin) | 15.95 | 31.94 | 32.04 | 0.50x |
| call-heavy (20M small calls, n from stdin) | 164.70 | 164.67 | 164.73 | 1.00x |
| list push/sum (2M, n from stdin) | 16.06 | 32.12 | 32.19 | 0.50x |
| string building (8000 concats, n from stdin) | 32.29 | 164.59 | 164.77 | 0.20x |
| record access (1M records, n from stdin) | 64.45 | 64.61 | 64.57 | 1.00x |
| empty program (startup) | 1.42 | 1.42 | 1.43 | 0.99x |
| loop10m (sum 0..9,999,999, constant) | 3.48 | 1.45 | 1.46 | 2.39x |
| fib30 (recursive fib(30), constant) | 1.35 | 3.41 | 3.43 | 0.40x |
| compile fib program | 7.94 | 114.43 | 114.59 | 0.07x |

Spread of the timed runs (min - max, ms):

| Workload | Born | C | C++ |
|---|---|---|---|
| fib-input (fib(32), n from stdin) | 1.33 - 1.78 | 7.57 - 15.70 | 7.50 - 8.52 |
| loop-input (sum 0..n-1, n=50M from stdin) | 15.87 - 16.28 | 32.00 - 32.26 | 32.03 - 64.20 |
| nested loops (3000x3000, n from stdin) | 15.75 - 32.67 | 15.79 - 32.20 | 16.03 - 32.44 |
| call-heavy (20M small calls, n from stdin) | 164.48 - 214.82 | 164.58 - 165.30 | 164.56 - 166.57 |
| list push/sum (2M, n from stdin) | 15.90 - 66.30 | 31.88 - 51.43 | 31.99 - 32.37 |
| string building (8000 concats, n from stdin) | 32.10 - 64.35 | 164.44 - 165.07 | 164.55 - 164.93 |
| record access (1M records, n from stdin) | 64.29 - 66.39 | 64.26 - 114.58 | 64.25 - 65.03 |
| empty program (startup) | 1.32 - 1.57 | 1.37 - 1.59 | 1.35 - 1.64 |
| loop10m (sum 0..9,999,999, constant) | 3.37 - 3.69 | 1.37 - 1.60 | 1.33 - 1.62 |
| fib30 (recursive fib(30), constant) | 1.28 - 1.47 | 3.37 - 3.51 | 3.38 - 7.55 |
| compile fib program | 7.83 - 16.24 | 114.29 - 114.66 | 114.40 - 164.91 |

Binary sizes (bytes):

| Program | Born | C | C++ |
|---|---:|---:|---:|
| fib-input | 33,976 | 16,104 | 16,112 |
| loop-input | 29,880 | 16,072 | 16,080 |
| nested | 29,880 | 16,072 | 16,072 |
| calls | 29,880 | 16,072 | 16,072 |
| list | 33,976 | 16,160 | 16,160 |
| string | 29,912 | 16,160 | 16,168 |
| record | 33,976 | 16,160 | 16,168 |
| empty | 25,768 | 15,776 | 15,776 |
| loop | 25,768 | 15,968 | 15,968 |
| fib | 29,864 | 15,992 | 16,000 |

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
- 11 timed whole-process runs per program, plus 1 discarded warm-up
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

- Date: 2027-01-02 11:43 UTC
- System: Linux htch-runtime 7.0.0-58-generic x86_64
- CPU: AMD EPYC 9D25 126-Core Processor
- Born compiler: Born 3.3.0
- gcc: gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- g++: g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- Python (timing harness): 3.12.3

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
python3 run_benchmarks.py --json-out base.json   # save a snapshot
python3 run_benchmarks.py --compare base.json    # rerun + diff vs snapshot
```
