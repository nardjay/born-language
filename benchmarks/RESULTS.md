# Born benchmark results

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
