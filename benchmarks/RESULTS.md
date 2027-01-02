# Born benchmark results

Measured 2027-01-02 06:34 UTC by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

## Results

Median wall time over 11 timed runs per program (plus 1 discarded warm-up run each), milliseconds. Lower is faster. Ratio is relative to C.

| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 1.53 | 7.66 | 7.75 | 0.20x |
| loop-input (sum 0..n-1, n=50M from stdin) | 16.05 | 32.12 | 32.24 | 0.50x |
| nested loops (3000x3000, n from stdin) | 15.86 | 15.86 | 15.99 | 1.00x |
| call-heavy (20M small calls, n from stdin) | 164.70 | 164.75 | 164.83 | 1.00x |
| list push/sum (2M, n from stdin) | 16.22 | 32.31 | 32.40 | 0.50x |
| string building (8000 concats, n from stdin) | 32.25 | 164.63 | 164.97 | 0.20x |
| record access (1M records, n from stdin) | 64.75 | 64.57 | 64.59 | 1.00x |
| empty program (startup) | 1.39 | 1.45 | 1.49 | 0.96x |
| loop10m (sum 0..9,999,999, constant) | 3.54 | 1.49 | 1.46 | 2.37x |
| fib30 (recursive fib(30), constant) | 1.60 | 3.75 | 3.81 | 0.43x |
| compile fib program | 8.07 | 114.58 | 164.82 | 0.07x |

Spread of the timed runs (min - max, ms):

| Workload | Born | C | C++ |
|---|---|---|---|
| fib-input (fib(32), n from stdin) | 1.41 - 2.82 | 7.52 - 7.85 | 7.61 - 15.88 |
| loop-input (sum 0..n-1, n=50M from stdin) | 15.95 - 32.10 | 31.95 - 32.77 | 32.05 - 64.23 |
| nested loops (3000x3000, n from stdin) | 15.71 - 16.04 | 15.61 - 32.04 | 15.67 - 32.12 |
| call-heavy (20M small calls, n from stdin) | 164.41 - 214.98 | 164.52 - 215.10 | 164.61 - 215.40 |
| list push/sum (2M, n from stdin) | 16.03 - 32.22 | 32.03 - 32.39 | 32.24 - 32.99 |
| string building (8000 concats, n from stdin) | 32.14 - 66.40 | 114.51 - 164.92 | 114.60 - 265.17 |
| record access (1M records, n from stdin) | 64.24 - 114.91 | 64.38 - 64.77 | 64.36 - 64.97 |
| empty program (startup) | 1.29 - 1.54 | 1.34 - 1.98 | 1.31 - 1.69 |
| loop10m (sum 0..9,999,999, constant) | 3.44 - 3.79 | 1.41 - 1.63 | 1.33 - 1.61 |
| fib30 (recursive fib(30), constant) | 1.41 - 1.70 | 3.51 - 15.84 | 3.55 - 7.94 |
| compile fib program | 7.97 - 8.40 | 114.21 - 116.23 | 114.70 - 166.03 |

Binary sizes (bytes):

| Program | Born | C | C++ |
|---|---:|---:|---:|
| fib-input | 33,896 | 16,104 | 16,112 |
| loop-input | 29,800 | 16,072 | 16,080 |
| nested | 29,800 | 16,072 | 16,072 |
| calls | 29,800 | 16,072 | 16,072 |
| list | 33,896 | 16,160 | 16,160 |
| string | 29,832 | 16,160 | 16,168 |
| record | 33,896 | 16,160 | 16,168 |
| empty | 25,688 | 15,776 | 15,776 |
| loop | 25,688 | 15,968 | 15,968 |
| fib | 29,784 | 15,992 | 16,000 |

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

- Date: 2027-01-02 06:34 UTC
- System: Linux htch-runtime 7.0.0-58-generic x86_64
- CPU: AMD EPYC 9D25 126-Core Processor
- Born compiler: Born 3.0.0
- gcc: gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- g++: g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- Python (timing harness): 3.12.3

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
```
