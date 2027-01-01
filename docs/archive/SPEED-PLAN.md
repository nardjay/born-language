# Born speed plan

> **Historical design note.** This was the speed plan written before Born 1.2.0. It is kept for history and does not describe current status. For current numbers see `benchmarks/RESULTS.md`; for current direction see `ROADMAP.md`.

Goal ni Xay: **Born must really be fast, not slow.** Speed muna.
Self-hosting (compiler written in Born itself) comes after everything
else is done.

## Where we are now (Born 1.1.0, 2027-01-01)

Same machine (AMD EPYC VM), median of 11 runs, outputs verified first.
Full numbers in `benchmarks/RESULTS.md`.

| Workload | Born | C (gcc -O2) | C++ (g++ -O2) | Born / C |
|---|---:|---:|---:|---:|
| fib(30) recursive | 7.71 ms | 3.64 ms | 3.60 ms | 2.12x slower |
| loop 10M sum | 7.54 ms | 1.54 ms | 1.47 ms | C skips the loop* |
| compile fib program | 3.92 ms | 114.46 ms | 164.74 ms | 30-42x faster |
| binary size | 77 KB | 16 KB | 16 KB | bigger |

\* The loop sum is known at compile time, so gcc/g++ compute the answer
during compilation and emit no loop at all. Born runs the loop. That
row compares optimizers, not loop speed. A fair loop test needs a
bound the compiler cannot know ahead (see Phase 0).

Already done in 1.1.0: constant folding, inlining small functions,
lean call frames, register-direct arguments, immediate operands,
loop rotation, dead-function elimination. Same-session A/B: fib
12.6 ms -> 7.54 ms (about 1.67x faster). Compile time stayed fast.

## Honest target

- fib(30): from 2.12x C down toward **1.0-1.3x C**. Matching gcc -O2
  exactly is not promised; closing most of the gap is the goal.
- Fair loop (unknown bound): Born within **1.0-1.2x C**.
- Compile time: stay **under 10 ms** for the fib program. Speed of
  the generated program must not kill Born's compile-speed win.
- Binary size: shrink toward **under 32 KB** for small programs by
  only including runtime parts the program uses.
- No benchmark cheating. Every optimization must be general: it must
  help real programs, not recognize the benchmark source. Numbers are
  published win or lose.

## Phase 0 — Measure right first

Before optimizing more, fix the measuring:

1. Add fair workloads where the compiler cannot know the answer:
   - loop with bound from program input/argument
   - fib with n from input
   - string building, list push/sum, record field access
   - nested loops, function-call heavy code
   Same algorithm in Born, C, C++. Outputs verified before timing.
2. Read the generated machine code for fib in Born vs gcc side by
   side. List exactly what gcc does that Born does not (inlining one
   recursive branch, register choices, branch layout, frame shape).
   Optimize from evidence, not guesses.
3. Same-session A/B for every change: old compiler vs new compiler,
   interleaved runs, so machine load cannot fake a win or a loss.

## Phase 1 — Call and recursion speed (the fib gap)

1. Tail-call optimization: a call in `ret f(...)` position becomes a
   jump, no new stack frame. Helps deep recursion everywhere.
2. Better inlining rules: revisit partial inlining of recursive
   functions with measured heuristics (1.1.0 tried it, it was slower;
   only ship if A/B proves a win). Inline small multi-statement
   functions, not only single-`ret` ones, when safe.
3. Register allocation upgrade: keep hot locals/params in registers
   across calls where possible, fewer stack spills, avoid saving
   registers the function does not touch.
4. Branch layout: put the common path first, align hot loops,
   compare-and-jump fusion where the code generator still does extra
   moves.

## Phase 2 — Loop and math speed

1. Loop strength reduction: replace repeated multiply/index math
   inside loops with cheaper increment forms.
2. Induction-variable and bounds-check hoisting: checks that are
   provably safe outside the loop move out; checks that are not
   provable stay. Correctness first, always.
3. Common subexpression elimination inside a block: compute once,
   reuse.
4. Copy propagation and dead-store elimination after folding.

## Phase 3 — Runtime and size

1. Split the runtime so a program only includes what it uses
   (no net/json/fs code in a hello-world). Target under 32 KB.
2. Faster string/list internals where benchmarks show cost:
   growth policy, length caching, avoiding copies.
3. Startup cost: measure empty-program run time Born vs C; trim
   runtime init.

## Phase 4 — Prove it

1. Full test suite passes (86/86 now; add tests for every new
   optimization's edge cases: side effects, overflow wrap,
   div-by-zero still errors, deep recursion, break/continue).
2. Examples compile and run; Windows born.exe rebuilt and verified
   under Wine; physical PC test by Xay.
3. Benchmarks re-run with the same method, results published in
   `benchmarks/RESULTS.md` and README, honest gap stated.
4. Release zip + push to github.com/nardjay/born-language.

## After speed: self-hosting

Only when the speed work above is done and proven:

1. Check what Born still lacks to write a compiler in Born
   (likely: multi-file programs, better string tools, byte access).
   Add only what is needed, keep the language clean.
2. Rewrite the compiler in Born, piece by piece, tests green at
   every step. The C++ compiler compiles the Born compiler; then the
   Born compiler compiles itself; outputs must match.
3. C++ version stays in the repo history as the bootstrap.

## Rules for every phase

- Correctness beats speed. A faster wrong program is a bug.
- No optimization ships without same-session A/B proof.
- Compile time and binary size are part of "fast", not afterthoughts.
- If a phase does not move the numbers, say so plainly and stop
  spending time there.

## Status after Born 1.2.0 (2027-01-01)

Phases 0-4 executed. Shipped: fair stdin benchmarks; tail-call
optimization; multi-statement inlining; bounded recursive expansion
(depth 2); CSE, copy propagation, dead-store elimination; div/mod by
constant without `idiv`; register allocation by use count with
callee-saved temporaries; for-list length hoisting when the body
cannot change the list; split runtime (only reachable runtime chunks
are included). Rejected on measurement: recursive expansion depth 3
(fib(32) 18.69 ms vs depth 2 at 11.29 ms in the same session).

Results: fair loop 1.00x C, list 1.00x, call-heavy 1.30x, string
0.70x, record 0.50x, startup 0.97x, compile 4.33 ms (under 10 ms),
small binary about 8.4 KB (under 32 KB). Recursive fib is still
about 2x slower than C; the 1.0-1.3x fib target was not reached.
Full tables in `benchmarks/RESULTS.md`. No Mac, no Android work was
done, per Xay. Self-hosting remains later.
