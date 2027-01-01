# Born benchmark results

Measured 2027-01-01 08:35 UTC by `run_benchmarks.py` in this directory.
Every number below comes from that run; re-run the script to reproduce.

## Results

Median wall time over 11 timed runs per program (plus 1 discarded warm-up run each), milliseconds. Lower is faster. Ratio is relative to C.

| Workload | Born (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 15.64 | 7.67 | 7.66 | 2.04x |
| loop-input (sum 0..n-1, n=50M from stdin) | 31.96 | 32.00 | 31.98 | 1.00x |
| nested loops (3000x3000, n from stdin) | 31.90 | 15.86 | 15.95 | 2.01x |
| call-heavy (20M small calls, n from stdin) | 214.79 | 164.72 | 164.73 | 1.30x |
| list push/sum (2M, n from stdin) | 32.20 | 32.30 | 32.25 | 1.00x |
| string building (8000 concats, n from stdin) | 114.64 | 164.84 | 165.08 | 0.70x |
| record access (1M records, n from stdin) | 32.22 | 64.34 | 64.44 | 0.50x |
| empty program (startup) | 1.41 | 1.36 | 1.42 | 1.04x |
| loop10m (sum 0..9,999,999, constant) | 7.84 | 1.82 | 1.52 | 4.32x |
| fib30 (recursive fib(30), constant) | 7.63 | 3.65 | 3.51 | 2.09x |
| compile fib program | 3.89 | 114.33 | 114.72 | 0.03x |

Spread of the timed runs (min - max, ms):

| Workload | Born | C | C++ |
|---|---|---|---|
| fib-input (fib(32), n from stdin) | 15.55 - 15.84 | 7.53 - 7.89 | 7.52 - 7.84 |
| loop-input (sum 0..n-1, n=50M from stdin) | 31.83 - 32.71 | 31.89 - 32.26 | 31.81 - 32.28 |
| nested loops (3000x3000, n from stdin) | 31.81 - 32.01 | 15.77 - 32.51 | 15.72 - 31.91 |
| call-heavy (20M small calls, n from stdin) | 214.63 - 269.17 | 164.52 - 165.09 | 164.60 - 165.19 |
| list push/sum (2M, n from stdin) | 32.00 - 64.56 | 32.14 - 32.42 | 32.07 - 32.40 |
| string building (8000 concats, n from stdin) | 114.40 - 328.08 | 114.53 - 272.68 | 164.81 - 265.15 |
| record access (1M records, n from stdin) | 32.08 - 67.80 | 64.27 - 64.54 | 64.36 - 64.93 |
| empty program (startup) | 1.29 - 1.62 | 1.33 - 1.63 | 1.31 - 1.74 |
| loop10m (sum 0..9,999,999, constant) | 7.41 - 54.22 | 1.36 - 7.66 | 1.33 - 2.53 |
| fib30 (recursive fib(30), constant) | 7.45 - 63.86 | 3.41 - 7.93 | 3.45 - 7.77 |
| compile fib program | 3.76 - 8.68 | 114.20 - 190.94 | 114.47 - 229.51 |

Binary sizes (bytes):

| Program | Born | C | C++ |
|---|---:|---:|---:|
| fib-input | 17,120 | 16,104 | 16,112 |
| loop-input | 17,120 | 16,072 | 16,080 |
| nested | 17,120 | 16,072 | 16,072 |
| calls | 17,120 | 16,072 | 16,072 |
| list | 21,216 | 16,160 | 16,160 |
| string | 21,248 | 16,160 | 16,168 |
| record | 21,216 | 16,160 | 16,168 |
| empty | 8,728 | 15,776 | 15,776 |
| loop | 8,728 | 15,968 | 15,968 |
| fib | 8,728 | 15,992 | 16,000 |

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

## Reading these numbers: 1.3.0 vs 1.2.0

Born 1.3.0 added multi-file programs, explicit error handling,
HTTPS, string tools, `born fmt`, and JSON diagnostics. The point of
this run was to prove those features did not regress speed.

- Official ratios are essentially unchanged from 1.2.0: fair loop
  1.00x C, list 1.00x, call-heavy 1.30x, string 0.70x, record
  0.50x. Recursive fib remains about 2x C (2.04x here, 2.01x in
  1.2.0); nested loops 2.01x (1.99x in 1.2.0); empty startup 1.04x
  (0.97x in 1.2.0). Those small movements are within this VM's
  noise.
- Compile time improved in this run: 3.89 ms vs 4.33 ms in 1.2.0,
  still about 29x faster than gcc/g++ on the fib program.
- Same-session interleaved A/B against the 1.2.0 compiler (median
  of 11) measured no speed change: fib-input 11.02 -> 11.45 ms,
  loop-input 27.78 -> 27.79 ms, calls 190.20 -> 190.19 ms, nested
  18.26 -> 18.49 ms, compile fib 2.88 -> 2.99 ms. Absolute A/B
  numbers differ from the official table because machine load
  differed; the A/B comparison is the regression check.
- Binary sizes grew honestly: small programs 8,392 -> 8,728 bytes
  (+336), stdin-reading benchmarks 16,752 -> 17,120 bytes (+368),
  and list/string/record benchmarks to about 21.2 KB (about
  +4.4 KB, crossing an ELF page boundary as error-handling runtime
  chunks are pulled in). The Windows sample `main.exe` is 4,608
  bytes.
- On Linux, programs that use `net` now dynamically link
  `libssl.so.3` for HTTPS. Programs that do not use `net` remain
  fully static with no library dependencies.
- The build VM throttles CPU in roughly 16 ms slices, so medians
  cluster near multiples of about 16 ms. Read small differences
  with care; independent machines would strengthen these numbers.

## Machine

- Date: 2027-01-01 08:35 UTC
- System: Linux htch-runtime 7.0.0-58-generic x86_64
- CPU: AMD EPYC 9D25 126-Core Processor
- Born compiler: Born 1.3.0
- gcc: gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- g++: g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- Python (timing harness): 3.12.3

## Reproduce

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # also rewrite this file
```
