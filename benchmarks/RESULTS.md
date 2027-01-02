# Born benchmark results

Measured 2027-01-02 00:28 UTC by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

Note (2.7.0): these are the 2.6.0 native measurements (see
"Machine" below). Born 2.7.0 adds the WebAssembly target; the
native benchmarks were not re-measured for that release, and wasm
performance is not compared against C/C++ here. The stated wasm
figure is the playground compiler compiling a hello program in
about 272 ms in the browser/Node (README.md, LIMITATIONS.md).

## Results

Median wall time over 11 timed runs per program (plus 1 discarded warm-up run each), milliseconds. Lower is faster. Ratio is relative to C.

| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 1.81 | 16.20 | 16.04 | 0.11x |
| loop-input (sum 0..n-1, n=50M from stdin) | 16.24 | 54.91 | 32.63 | 0.30x |
| nested loops (3000x3000, n from stdin) | 32.77 | 33.04 | 32.89 | 0.99x |
| call-heavy (20M small calls, n from stdin) | 215.33 | 215.72 | 234.79 | 1.00x |
| list push/sum (2M, n from stdin) | 43.38 | 76.85 | 64.78 | 0.56x |
| string building (8000 concats, n from stdin) | 64.68 | 385.72 | 365.73 | 0.17x |
| record access (1M records, n from stdin) | 164.92 | 164.91 | 115.10 | 1.00x |
| empty program (startup) | 1.57 | 1.64 | 1.62 | 0.96x |
| loop10m (sum 0..9,999,999, constant) | 3.69 | 1.71 | 1.67 | 2.16x |
| fib30 (recursive fib(30), constant) | 1.64 | 7.85 | 7.89 | 0.21x |
| compile fib program | 8.23 | 227.52 | 274.69 | 0.04x |

Spread of the timed runs (min - max, ms):

| Workload | Born | C | C++ |
|---|---|---|---|
| fib-input (fib(32), n from stdin) | 1.66 - 3.15 | 7.86 - 33.91 | 7.88 - 35.48 |
| loop-input (sum 0..n-1, n=50M from stdin) | 16.02 - 64.58 | 32.33 - 69.58 | 32.16 - 75.75 |
| nested loops (3000x3000, n from stdin) | 32.28 - 118.83 | 32.34 - 76.90 | 19.05 - 65.23 |
| call-heavy (20M small calls, n from stdin) | 200.18 - 350.59 | 214.98 - 306.04 | 215.23 - 292.99 |
| list push/sum (2M, n from stdin) | 32.33 - 64.90 | 64.54 - 184.06 | 64.47 - 115.57 |
| string building (8000 concats, n from stdin) | 64.57 - 117.97 | 315.50 - 534.59 | 315.33 - 560.68 |
| record access (1M records, n from stdin) | 114.75 - 249.83 | 114.76 - 241.73 | 114.71 - 214.94 |
| empty program (startup) | 1.54 - 1.68 | 1.60 - 1.72 | 1.56 - 1.66 |
| loop10m (sum 0..9,999,999, constant) | 3.66 - 24.14 | 1.62 - 3.78 | 1.62 - 3.80 |
| fib30 (recursive fib(30), constant) | 1.60 - 1.92 | 5.00 - 15.81 | 7.78 - 8.04 |
| compile fib program | 8.01 - 56.12 | 164.98 - 324.15 | 215.30 - 339.95 |

Binary sizes (bytes):

| Program | Born | C | C++ |
|---|---:|---:|---:|
| fib-input | 29,464 | 16,104 | 16,112 |
| loop-input | 29,464 | 16,072 | 16,080 |
| nested | 29,464 | 16,072 | 16,072 |
| calls | 29,464 | 16,072 | 16,072 |
| list | 29,464 | 16,160 | 16,160 |
| string | 29,496 | 16,160 | 16,168 |
| record | 33,560 | 16,160 | 16,168 |
| empty | 25,352 | 15,776 | 15,776 |
| loop | 25,352 | 15,968 | 15,968 |
| fib | 25,352 | 15,992 | 16,000 |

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

- Date: 2027-01-02 00:28 UTC
- System: Linux htch-runtime 7.0.0-58-generic x86_64
- CPU: AMD EPYC 9D64 88-Core Processor
- Born compiler: Born 2.6.0
- gcc: gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- g++: g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- Python (timing harness): 3.12.3

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
```
