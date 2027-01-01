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
  86 tests passed, 0 failed (66 program cases with exact expected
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

Measured on the build VM (AMD EPYC 9D64, Linux, median of 11 runs,
2027-01-01; full method in `benchmarks/RESULTS.md`):

| Workload | Born | C (`gcc -O2`) | C++ (`g++ -O2`) |
|---|---:|---:|---:|
| loop 10M sum | 7.54 ms | 1.54 ms | 1.47 ms |
| recursive fib(30) | 7.71 ms | 3.64 ms | 3.60 ms |
| compile the fib program | 3.92 ms | 114.46 ms | 164.74 ms |

- The C/C++ loop figures mostly measure process start-up, because
  `-O2` evaluates the constant-bound sum at compile time; the Born
  figure includes executing the loop. Read that row as an optimizer
  comparison, not raw loop throughput.
- Born 1.1.0 added constant folding, inlining of small non-recursive
  functions, leaner call frames, register-direct arguments, immediate
  operands, loop rotation, and dead-function elimination. In a
  same-session comparison, fib(30) improved from 12.6 ms (1.0.0) to
  7.54 ms (1.1.0) and the 10M loop from 6.07 ms to 5.88 ms; compile
  time stayed about the same. (The 1.0.0 table published earlier was
  measured under heavier machine load, so absolute numbers across
  releases are not directly comparable; the same-session figures are.)
- On fib(30) Born is still about 2.1x slower than `gcc -O2` in wall
  time. Part of that gap is that gcc largely transforms the C recursion
  into iteration (its fib body is mostly a loop), while Born runs
  the recursion as written; Born has no
  recursion-to-iteration transform, no partial inlining (measured,
  did not help), and no advanced optimization passes yet.
- Compiling is about 29x faster than gcc and 42x faster than g++ on
  this program.
- Born executables are about 77 KB (the full standard library runtime
  is included in every program), against about 16 KB for the C/C++
  benchmark programs.
