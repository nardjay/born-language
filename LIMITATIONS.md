# Born — Limitations

This document states Born's known limits plainly. Born is a serious,
full language with a deliberately focused scope; the limits below are
design decisions and current boundaries, recorded so users can rely on
exactly what Born does and does not do.

## Platform

- **x86-64 only.** The compiler emits native x86-64 machine code.
  Other architectures (ARM64, 32-bit x86) are not supported.
- **Windows and Linux targets.** `born build` targets the compiler's
  host OS by default; `--target windows|linux` selects explicitly.
  Both targets have the same language semantics. Other operating
  systems are not supported.
- **Windows execution testing:** Windows `.exe` programs produced by
  Born, and the Windows `born.exe` compiler itself, were executed and
  verified under Wine 12.0-rc2 on Linux (2027-01-01): the full feature
  smoke program, `net` against a local HTTP server, `ask` input, and
  compiling `examples/main.born` with `born.exe` and running the
  resulting `main.exe` (`hello Xay` / `45` / `55`). They have not yet
  been run on a physical Windows PC; that final check is still to do.
- **Linux execution testing:** the full test suite runs on Linux:
  94 tests passed, 0 failed (74 program cases with exact expected
  stdout/exit code, 20 compile-error cases), 2027-01-01.
- **Fixed load address for Windows programs.** Born's PE output has no
  relocation section, so Windows loads it at its preferred image base
  (`0x140000000`). This is normal for a standalone executable; it only
  matters if that address range is already taken in the process, which
  cannot happen for the main executable image.

## Networking

- **`net` speaks plain HTTP only.** `net.get` and `net.post` do not
  support HTTPS URLs; an HTTPS URL returns `""`. A failed request
  returns `""`.
- `net` was verified against a local HTTP server on both targets
  (Linux directly, Windows under Wine), including POST echo and
  connection-failure cases. External internet fetches were not tested
  from the build VM because that VM blocks direct outbound TCP/UDP;
  the DNS and HTTP code paths are the same ones the local tests use.

## Memory

- **Arena allocation, no garbage collector.** Programs allocate from a
  512 MiB arena; memory is reclaimed when the process exits. There is
  no garbage collector and no manual free; this is a stated non-goal.
  A program that allocates without bound in a long-running loop will
  use growing memory, and a program that needs more than the arena
  will fail. In exchange, Born programs have no collector pauses and
  no reference-counting overhead.

## Language boundaries

- **At most 8 parameters** per function.
- **Strings are byte strings.** `len(s)` counts bytes and `s[i]`
  returns the byte at position `i` as a 1-character string. Text
  outside ASCII (for example UTF-8) passes through output and files
  unchanged, but indexing counts bytes, not characters.
- **No list or record comparison.** `==` and ordering operators work
  on numbers, strings, and bools, not on lists or records.
- **Statements are line-oriented.** An expression does not continue
  onto the next line, except inside parentheses, brackets, or braces.
- **Single file programs.** One `.born` file is one program; there is
  no module system for user code yet. The standard library modules
  (`fs`, `net`, `json`, `math`, `time`) are built in and brought in
  with `import`.
- **No package manager, no GUI toolkit, no classes or OOP, no
  English-sentence syntax.** These are stated non-goals. Born
  programs are console programs: `out` for output, `ask` for input,
  files through `fs`, HTTP through `net`. Structured data is
  expressed with `type` records and functions.

## Error handling

- Runtime errors that Born checks — division by zero (int and float)
  and list/string index out of bounds — print a clear message and
  exit with code 1. There is no exception or try/catch mechanism;
  library functions that can fail report it through their return
  value (for example, `fs.read` returns `""` when a file cannot be
  opened, and `fs.write` returns `false`).
- Integer overflow wraps modulo 2^64, as in C. It is not checked.

## Performance, stated plainly

Measured on the build VM (AMD EPYC, Linux, median of 11 runs,
2027-01-01; full method and tables in `benchmarks/RESULTS.md`).
Fair workloads read their size from stdin, so no compiler can
pre-compute the answer:

| Workload | Born 1.2.0 | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 15.99 ms | 7.98 ms | 7.90 ms | 2.01x |
| loop sum 50M, n from stdin | 32.04 ms | 32.07 ms | 32.02 ms | 1.00x |
| nested loops 3000x3000 | 31.93 ms | 16.07 ms | 31.89 ms | 1.99x |
| call-heavy 20M small calls | 214.81 ms | 164.92 ms | 164.68 ms | 1.30x |
| list push/sum 2M | 32.41 ms | 32.38 ms | 32.46 ms | 1.00x |
| string building 8000 concats | 114.67 ms | 164.90 ms | 164.97 ms | 0.70x |
| record access 1M | 32.44 ms | 64.49 ms | 64.65 ms | 0.50x |
| empty program startup | 1.37 ms | 1.41 ms | 1.46 ms | 0.97x |
| compile the fib program | 4.33 ms | 114.50 ms | 165.05 ms | 0.04x |

- The build VM throttles CPU in roughly 16 ms slices, so medians
  cluster at multiples of about 16 ms; read small differences with
  care. Same-session interleaved A/B against Born 1.1.0 measured:
  fib(32) 19.31 -> 11.05 ms, call-heavy 340.24 -> 197.86 ms, nested
  loops 34.96 -> 18.81 ms, list 32.90 -> 30.55 ms, record
  31.48 -> 30.30 ms, fair loop about unchanged (28.12 -> 28.62 ms,
  already at C speed).
- Born 1.2.0 added tail-call optimization, multi-statement inlining,
  bounded recursive expansion (depth 2; depth 3 measured slower and
  was rejected), common subexpression elimination, copy propagation,
  dead-store elimination, division/remainder by constant without
  `idiv`, register allocation by use count, callee-saved temporaries
  for saving across calls, for-list length hoisting when the body
  cannot change the list, and a split runtime.
- On recursive fib Born is still about 2x slower than `gcc -O2`.
  Part of that gap is that gcc largely transforms the C recursion
  into iteration (its fib body is mostly a loop), while Born runs
  the recursion as written; Born has no recursion-to-iteration
  transform. The 1.2 target of fib at 1.0-1.3x C was not reached.
  The fair-loop target (1.0-1.2x C) was reached, compile time stayed
  under 10 ms, and small programs are now about 8.4 KB.
- Compiling is about 26x faster than gcc and 38x faster than g++ on
  this program.
- Born executables include only the runtime parts they use: about
  8.4 KB for small programs, 16.8 KB for programs that read stdin,
  against about 16 KB for the C/C++ benchmark programs. Programs
  using `fs`/`net` include those parts and are larger.
