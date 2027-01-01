# Born benchmark results

Measured 2027-01-01 08:17 UTC by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

## Results

Median wall time over 11 timed runs per program (plus 1 discarded warm-up run each), milliseconds. Lower is faster. Ratio is relative to C.

| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 15.99 | 7.98 | 7.90 | 2.01x |
| loop-input (sum 0..n-1, n=50M from stdin) | 32.04 | 32.07 | 32.02 | 1.00x |
| nested loops (3000x3000, n from stdin) | 31.93 | 16.07 | 31.89 | 1.99x |
| call-heavy (20M small calls, n from stdin) | 214.81 | 164.92 | 164.68 | 1.30x |
| list push/sum (2M, n from stdin) | 32.41 | 32.38 | 32.46 | 1.00x |
| string building (8000 concats, n from stdin) | 114.67 | 164.90 | 164.97 | 0.70x |
| record access (1M records, n from stdin) | 32.44 | 64.49 | 64.65 | 0.50x |
| empty program (startup) | 1.37 | 1.41 | 1.46 | 0.97x |
| loop10m (sum 0..9,999,999, constant) | 7.96 | 1.69 | 1.60 | 4.71x |
| fib30 (recursive fib(30), constant) | 7.80 | 3.85 | 3.73 | 2.03x |
| compile fib program | 4.33 | 114.50 | 165.05 | 0.04x |

Spread of the timed runs (min - max, ms):

| Workload | Born | C | C++ |
|---|---|---|---|
| fib-input (fib(32), n from stdin) | 15.73 - 32.93 | 7.75 - 16.34 | 7.65 - 16.17 |
| loop-input (sum 0..n-1, n=50M from stdin) | 31.86 - 32.50 | 31.89 - 68.96 | 31.73 - 64.20 |
| nested loops (3000x3000, n from stdin) | 31.88 - 32.12 | 15.83 - 32.37 | 15.77 - 32.07 |
| call-heavy (20M small calls, n from stdin) | 214.59 - 215.19 | 164.45 - 214.91 | 164.50 - 165.30 |
| list push/sum (2M, n from stdin) | 32.14 - 64.57 | 32.18 - 64.84 | 32.16 - 33.51 |
| string building (8000 concats, n from stdin) | 114.54 - 164.79 | 164.72 - 165.01 | 164.75 - 217.71 |
| record access (1M records, n from stdin) | 32.24 - 64.64 | 64.40 - 64.69 | 64.47 - 114.70 |
| empty program (startup) | 0.36 - 1.59 | 1.29 - 1.68 | 1.30 - 1.75 |
| loop10m (sum 0..9,999,999, constant) | 7.52 - 17.59 | 1.48 - 5.85 | 1.36 - 5.58 |
| fib30 (recursive fib(30), constant) | 7.62 - 8.05 | 3.70 - 7.95 | 3.52 - 4.44 |
| compile fib program | 3.88 - 8.23 | 114.29 - 116.76 | 114.60 - 166.17 |

Binary sizes (bytes):

| Program | Born | C | C++ |
|---|---:|---:|---:|
| fib-input | 16,752 | 16,104 | 16,112 |
| loop-input | 16,752 | 16,072 | 16,080 |
| nested | 16,752 | 16,072 | 16,072 |
| calls | 16,752 | 16,072 | 16,072 |
| list | 16,752 | 16,160 | 16,160 |
| string | 16,784 | 16,160 | 16,168 |
| record | 16,752 | 16,160 | 16,168 |
| empty | 8,392 | 15,776 | 15,776 |
| loop | 8,392 | 15,968 | 15,968 |
| fib | 8,392 | 15,992 | 16,000 |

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

## Reading these numbers

The build VM throttles CPU in roughly 16 ms slices, so medians
cluster at multiples of about 16 ms and small differences should be
read with care. Same-session interleaved A/B of Born 1.2.0 against
Born 1.1.0 (11 rounds, same binaries' sources, outputs verified):
fib(32) 19.31 -> 11.05 ms, call-heavy 340.24 -> 197.86 ms, nested
loops 34.96 -> 18.81 ms, list 32.90 -> 30.55 ms, record
31.48 -> 30.30 ms, fair loop 28.12 -> 28.62 ms (about unchanged,
already at C speed). Against C in that same session: fib 11.05 vs
6.20 ms, calls 197.86 vs 155.06 ms, nested 18.81 vs 16.30 ms,
loop 28.62 vs 28.52 ms, list 30.55 vs 26.53 ms, record 30.30 vs
51.68 ms, empty startup 0.74 vs 1.24 ms.

## Reading the loop row

The loop bound is known at compile time, so an optimizing compiler can
evaluate the sum during compilation and emit the constant instead of a
loop. The C and C++ loop figures therefore largely reflect process
start-up, while the Born figure includes executing the loop. Read that
row as a compiler-optimization comparison, not as raw loop throughput.
The fib row runs the same recursive computation in all three languages.

## Machine

- Date: 2027-01-01 08:17 UTC
- System: Linux htch-runtime 7.0.0-58-generic x86_64
- CPU: AMD EPYC 9D25 126-Core Processor
- Born compiler: Born 1.2.0
- gcc: gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- g++: g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- Python (timing harness): 3.12.3

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
```
