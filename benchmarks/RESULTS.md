# Born benchmark results

Measured 2027-01-01 07:38 UTC by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

## Results

Median wall time over 11 timed runs per program (plus 1 discarded warm-up run each), milliseconds. Lower is faster. Ratio is relative to C.

| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| loop10m (sum 0..9,999,999) | 16.05 | 2.08 | 1.76 | 7.70x |
| fib30 (recursive fib(30)) | 16.00 | 8.03 | 7.95 | 1.99x |
| compile fib program | 8.15 | 165.09 | 165.24 | 0.05x |

Spread of the timed runs (min - max, ms):

| Workload | Born | C | C++ |
|---|---|---|---|
| loop10m (sum 0..9,999,999) | 15.93 - 32.24 | 1.84 - 4.13 | 1.67 - 3.88 |
| fib30 (recursive fib(30)) | 15.85 - 16.12 | 7.83 - 8.21 | 7.88 - 8.57 |
| compile fib program | 6.21 - 8.26 | 164.77 - 215.03 | 165.02 - 224.97 |

Binary sizes (bytes):

| Program | Born | C | C++ |
|---|---:|---:|---:|
| loop | 77,232 | 15,968 | 15,968 |
| fib | 77,232 | 15,992 | 16,000 |

## Workloads

Identical algorithms in Born, C, and C++ (`loop.*` and `fib.*` in this
directory):

1. **loop10m** — sum 0 to 9,999,999 in a loop and print the result
   (`49999995000000`).
2. **fib30** — recursive `fib(30)` and print the result (`832040`).
3. **compile** — time to compile the fib program: `born build` vs
   `gcc -O2` vs `g++ -O2`.

## Method

- C built with `gcc -O2`, C++ with `g++ -O2`, Born with
  `born build --target linux` (native Linux ELF).
- Outputs verified before timing: all six programs printed exactly the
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

- Date: 2027-01-01 07:38 UTC
- System: Linux htch-runtime 7.0.0-58-generic x86_64
- CPU: AMD EPYC 9D64 88-Core Processor
- Born compiler: Born 1.0.0
- gcc: gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- g++: g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- Python (timing harness): 3.12.3

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
```
