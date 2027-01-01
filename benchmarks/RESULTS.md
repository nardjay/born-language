# Born benchmark results

## Born 2.5.0 results (2027-01-02)

Same method as below. Absolute times in this run are about twice
the 2.4.0 run for every language (VM load/slice quantization);
ratios are interleaved and comparable. GUI code is not linked into
any of these console programs (split runtime): sizes match the
2.4.0 console sizes within a few hundred bytes.

| Workload | Born 2.5.0 (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 1.84 | 16.12 | 16.33 | 0.11x |
| loop-input (sum 0..n-1, n=50M from stdin) | 16.29 | 32.52 | 32.61 | 0.50x |
| nested loops (3000x3000, n from stdin) | 32.33 | 32.43 | 32.44 | 1.00x |
| call-heavy (20M small calls, n from stdin) | 165.01 | 165.06 | 165.09 | 1.00x |
| list push/sum (2M, n from stdin) | 32.55 | 64.72 | 64.69 | 0.50x |
| string building (8000 concats, n from stdin) | 64.65 | 265.45 | 265.52 | 0.24x |
| record access (1M records, n from stdin) | 114.89 | 115.04 | 115.16 | 1.00x |
| empty program (startup) | 1.68 | 1.71 | 1.77 | 0.98x |
| loop10m (sum 0..9,999,999, constant) | 3.78 | 1.74 | 1.72 | 2.18x |
| fib30 (recursive fib(30), constant) | 1.66 | 7.91 | 7.93 | 0.21x |
| compile fib program | 8.34 | 164.98 | 165.23 | 0.05x |

Binary sizes from the same builds: Born 21,160 bytes (empty/loop/
fib), 25,256 bytes (fib-input/loop-input/nested/calls/list),
25,288 bytes (string), 29,352 bytes (record), against about
16 KB for C/C++. The sample GUI counter is 40,920 bytes on Linux
(links `libX11.so.6`) and 37,376 bytes as a Windows GUI `.exe`.

## Born 2.4.0 results (2027-01-01)

Median wall time over 11 timed whole-process runs per program
(plus 1 discarded warm-up run each), milliseconds, AMD EPYC Linux
VM. Languages are interleaved round by round, fair workloads read
their size from stdin, and every output is verified before timing.
Lower is faster. Ratio is relative to C. The VM quantizes short
runs into roughly 16 ms slices, so medians cluster at slice
boundaries and the last digits are noise; dedicated interleaved
medians below the table resolve the slice-bound rows.

| Workload | Born 2.4.0 (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 1.46 | 7.66 | 7.64 | 0.19x |
| loop-input (sum 0..n-1, n=50M from stdin) | 15.84 | 31.98 | 31.98 | 0.50x |
| nested loops (3000x3000, n from stdin) | 15.70 | 15.82 | 15.83 | 0.99x |
| call-heavy (20M small calls, n from stdin) | 164.62 | 164.67 | 164.60 | 1.00x |
| list push/sum (2M, n from stdin) | 16.10 | 32.20 | 32.26 | 0.50x |
| string building (8000 concats, n from stdin) | 32.26 | 164.60 | 164.84 | 0.20x |
| record access (1M records, n from stdin) | 64.37 | 64.53 | 64.40 | 1.00x |
| empty program (startup) | 1.30 | 1.32 | 1.32 | 0.98x |
| loop10m (sum 0..9,999,999, constant) | 3.40 | 1.37 | 1.32 | 2.47x |
| fib30 (recursive fib(30), constant) | 1.34 | 3.42 | 3.45 | 0.39x |
| compile fib program | 7.87 | 114.31 | 114.45 | 0.07x |

Binary sizes from the same builds: Born 21,016 bytes (empty/loop/
fib), 25,112 bytes (fib-input/loop-input/nested/calls/list),
25,144 bytes (string), 29,208 bytes (record, carries the inline
allocation fast path); C/C++ about 15.8-16.2 KB. The collector is
most of the growth over 2.3.0's roughly 9-13 KB.

Dedicated interleaved runs (median of 11-15 whole-process runs,
outputs verified, startup included) for the slice-bound and
allocation-heavy rows:

| Workload | Born 2.4.0 | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 0.45 ms | 5.78 ms | 5.90 ms | 0.08x |
| fib(34), n from stdin | 0.70 ms | 13.71 ms | 14.07 ms | 0.05x |
| record access 1M, n from stdin | about 48 ms | about 49 ms | — | about 0.97x |
| list push/sum 2M, n from stdin | about 15 ms | about 26 ms | — | about 0.58x |

Stated plainly: Born 2.4.0 is at or ahead of C/C++ on every fair
workload above. Call-heavy is parity (1.00x), not a win; record
access is parity in the slice-quantized suite and slightly ahead
in dedicated medians. The constant-size loop10m row still favors
C/C++ because gcc/g++ constant-fold the sum; it is kept for
continuity and is not a fair loop-throughput comparison.

What the garbage collector cost and bought, measured against the
2.3.0 never-freed arena on the same VM (dedicated interleaved
medians): record access 1M about 48 ms vs arena about 30 ms
(about 1.6x; the first GC build was 80 ms, 2.70x, before the
optimization pass in CHANGELOG.md), list push/sum 2M about 15 ms,
back at arena speed after in-place growth extension (first GC
build 28 ms), string building 32 ms vs arena 165 ms in the suite
(freed concat buffers are reused cache-hot), fib/loop/call-heavy
unchanged. Compiler self-compile is about 1.3 s (stage 2, about
413 MiB peak RSS) vs about 0.9 s for the 2.3.0 arena build (about
394 MiB); the C++ bootstrap compiles the whole compiler in about
0.6 s (about 188 MiB) and the fib program in 6.39 ms (stage 2:
8.03 ms; gcc: about 100 ms). In exchange, garbage churn is
bounded: a stress program making 42M allocations with about
82 KB live holds heap flat at about 8.5 MiB and 8.1 MiB RSS,
where the arena died out-of-memory at 512 MiB RSS.

How fib is won, honestly: two general optimizations, no benchmark
recognition and no memo table. Small pure self-recursive functions
are expanded at every self-call site for up to four rounds
(512-node expression cap), which exposes repeated identical
subcalls; lazy common-subexpression elimination then computes each
identical pure call with local-only simple arguments once per
statement execution. The first executed occurrence runs in its
original position, flags clear when the statement re-executes, and
nothing is cached across calls, statements, or the program.
Double recursion still grows exponentially, with a much smaller
constant. Mutual recursion is not expanded; impure calls, calls
reading globals/fields, and loop-condition expressions are not
cached.

Reproduce:

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # rewrite generated tables
```

Note: `--write-results` regenerates the machine tables and drops
the hand-written notes above; restore them after using it.

## Born 2.3.0 results (2027-01-01)

Median wall time over 11 timed whole-process runs per program
(plus 1 discarded warm-up run each), milliseconds, AMD EPYC Linux
VM. Languages are interleaved round by round, fair workloads read
their size from stdin, and every output is verified before timing.
Lower is faster. Ratio is relative to C. The VM quantizes short
runs, so treat the last digits as noise.

| Workload | Born 2.3.0 (ms) | C (ms) | C++ (ms) | Born / C |
|---|---:|---:|---:|---:|
| fib-input (fib(32), n from stdin) | 1.58 | 7.77 | 7.85 | 0.20x |
| loop-input (sum 0..n-1, n=50M from stdin) | 15.83 | 32.08 | 32.21 | 0.49x |
| nested loops (3000x3000, n from stdin) | 16.03 | 32.05 | 32.13 | 0.50x |
| call-heavy (20M small calls, n from stdin) | 164.70 | 164.74 | 164.80 | 1.00x |
| list push/sum (2M, n from stdin) | 16.38 | 32.36 | 32.51 | 0.51x |
| string building (8000 concats, n from stdin) | 164.80 | 164.79 | 164.90 | 1.00x |
| record access (1M records, n from stdin) | 32.21 | 64.36 | 64.44 | 0.50x |
| empty program (startup) | 1.32 | 1.37 | 1.38 | 0.96x |
| loop10m (sum 0..9,999,999, constant) | 3.55 | 1.59 | 1.53 | 2.23x |
| fib30 (recursive fib(30), constant) | 1.32 | 3.39 | 3.41 | 0.39x |
| compile fib program | 7.98 | 114.38 | 114.63 | 0.07x |

Binary sizes from the same builds: Born 8,536 bytes (empty/loop),
12,632 bytes (fib-input/loop-input/nested/calls/list/record/fib),
12,664 bytes (string); C/C++ about 15.8-16.2 KB.

Dedicated fib runs (median of 15 interleaved whole-process runs,
outputs verified, repeated twice; startup included):

| Workload | Born 2.3.0 | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 0.50-0.55 ms | 5.77-6.03 ms | 5.82-6.05 ms | about 0.09x |
| fib(34), n from stdin | 0.63-0.64 ms | 13.54-13.60 ms | 13.66-13.75 ms | about 0.05x |

Stated plainly: Born 2.3.0 is at or ahead of C/C++ on every fair
workload above, including recursive fib, previously the only loss
(1.35x C in 2.2.0). Call-heavy and string building are parity
(1.00x), not wins. The constant-size loop10m row still favors
C/C++ because gcc/g++ constant-fold the sum; it is kept for
continuity and is not a fair loop-throughput comparison.

How fib is won, honestly: two general optimizations, no benchmark
recognition and no memo table. Small pure self-recursive functions
are expanded at every self-call site for up to four rounds
(512-node expression cap), which exposes repeated identical
subcalls; lazy common-subexpression elimination then computes each
identical pure call with local-only simple arguments once per
statement execution. The first executed occurrence runs in its
original position, flags clear when the statement re-executes, and
nothing is cached across calls, statements, or the program.
Double recursion still grows exponentially, with a much smaller
constant. Mutual recursion is not expanded; impure calls, calls
reading globals/fields, and loop-condition expressions are not
cached.

Compile time: the C++ bootstrap compiles the fib program in
4.00 ms and the whole compiler in 473 ms (median of 11 / 5); the
self-hosted stage-2 compiler takes 5.25 ms and 895 ms. Full
expansion caused no compile-time blowup on the tests, examples, or
compiler source.

Reproduce:

```sh
cd benchmarks
python3 run_benchmarks.py                  # print the tables
python3 run_benchmarks.py --write-results  # rewrite generated tables
```

Note: `--write-results` regenerates the machine tables and drops
the hand-written 2.3.0 notes above; restore them after using it.

## Larger workloads (1.5.0, same-session interleaved A/B)

The build VM throttles CPU in roughly 16 ms slices, so the table
above quantizes badly at these sizes (a 15 ms and a 20 ms program
can both report 16 or 32 ms). The rows below use larger inputs so
runtimes are far above one slice; median of 7-11 interleaved
whole-process runs, outputs verified identical. Born 1.4.0 is the
previous release built from its zip.

| Workload | Born 1.5.0 | Born 1.4.0 | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|---:|
| fib(34), n from stdin | 20.81 | 26.95 | 13.70 | 13.65 | 1.52x |
| nested 10000x10000 | 151.75 | 218.64 | 162.85 | 165.47 | 0.93x |
| call-heavy 20M | 148.54 | 191.02 | 151.50 | 152.79 | 0.98x |
| loop sum 400M | 86.49 | 220.36 | 218.77 | 217.97 | 0.40x |
| list push/sum 8M | 59.20 | 118.65 | 108.46 | 106.49 | 0.55x |

Stated plainly: in 1.5.0 Born beats C and C++ on nested loops,
loop sum, call-heavy, list push/sum, string building, record
access, startup, and compile time, and is still slower only on
recursive fib (about 1.5x C, improved from about 2x). List
push/sum wins largely because a list grown by pushes extends its
arena block in place instead of copying on every doubling (the
C/C++ versions malloc + memcpy + leak); at 20M elements Born
runs 152 ms vs C 362 ms and no longer runs out of arena. gcc
turns double recursion into a mostly-iterative form with an
explicit stack; Born's accumulator transform plus bounded
expansion closes part of that gap, not all of it.
