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
  verified under Wine 12.0-rc2 on Linux (2027-01-01): compiling
  `examples/main.born` with `born.exe` and running the resulting
  `main.exe` (`hello Xay` / `45` / `55`), a multi-file program,
  `born fmt`, `born check --json`, HTTP, and HTTPS against a local
  TLS server (trusted certificate accepted, untrusted rejected).
  They have not yet been run on a physical Windows PC; that final
  check is still to do.
- **Linux execution testing:** the full test suite runs on Linux:
  143 tests passed, 0 failed (103 program cases with exact expected
  stdout/exit code, 36 compile-error cases, 4 formatter/JSON tooling
  tests), 2027-01-01. The compiler is also fuzz-tested
  (`tools/fuzz.py`): malformed source must produce a clean error,
  never a crash or hang.
- **Fixed load address for Windows programs.** Born's PE output has no
  relocation section, so Windows loads it at its preferred image base
  (`0x140000000`). This is normal for a standalone executable; it only
  matters if that address range is already taken in the process, which
  cannot happen for the main executable image.

## Networking

- **`net` speaks HTTP and HTTPS.** `net.get` and `net.post` accept
  `http://` and `https://` URLs. HTTPS is real TLS with certificate
  verification always on: WinHTTP (the Windows OS TLS stack) on
  Windows, and the system OpenSSL on Linux. A certificate that does
  not verify is a failure, never silently accepted.
- **Linux dependency:** a Linux program that uses `net` dynamically
  links `libssl.so.3` (present on most Linux systems). If it is
  missing, the program does not start (loader error). Programs that
  do not use `net` have no library dependencies. Windows programs
  use only operating-system DLLs (`kernel32.dll`, `ws2_32.dll`,
  `winhttp.dll`).
- `net` was verified against local HTTP and HTTPS servers on both
  targets (Linux directly, Windows under Wine), including POST echo,
  connection failure, and untrusted-certificate rejection. External
  internet fetches were not tested from the build VM because that VM
  blocks direct outbound TCP/UDP, so a real public HTTPS endpoint
  has not been proven from this environment; the TLS code path is
  the same one the local tests use. IPv4 only; no proxy support
  (direct connections); no custom headers, cookies, or redirects
  following.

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
- **No list, map, or record comparison.** `==` and ordering
  operators work on numbers, strings, and bools, not on lists,
  maps, or records.
- **Map keys are `str` only** (`map str T`), iteration is insertion
  order, and reading a missing key is a catchable runtime error
  (use `has(m, key)` to test first). `os.args()` returns arguments
  after the program name as byte strings (Windows: ANSI code page,
  simplified quote parsing). Shift counts outside 0..63 are a
  catchable runtime error, never silently masked.
- **Statements are line-oriented.** An expression does not continue
  onto the next line, except inside parentheses, brackets, or braces.
- **Multi-file programs, one namespace.** `import "helper.born"`
  shares functions, types, and constants across files, but all names
  live in one program-wide namespace: two files cannot each define
  the same name. There is no package manager and no versioned
  dependency system. The standard library modules (`fs`, `net`,
  `json`, `math`, `time`, `str`, `os`, `bit`) are built in and brought in with
  `import`; a file must import a module itself to use it.
- **No package manager, no GUI toolkit, no classes or OOP, no
  English-sentence syntax.** These are stated non-goals. Born
  programs are console programs: `out` for output, `ask` for input,
  files through `fs`, HTTP through `net`. Structured data is
  expressed with `type` records and functions.

## Error handling

- Failures are explicit: `try ... else err ... end` handles library
  failures (`fs`/`net`/`json`), division by zero, index out of
  bounds, and `fail "message"`; the program keeps running. The
  `else` block is required, so an error cannot be silently
  swallowed.
- Outside `try`, division by zero, index errors, and `fail` print
  `runtime error: <message>` and exit with code 1; library calls
  return their sentinel value (`""`, `false`, `0`, empty list) and
  `lastError()` holds the message. This keeps 1.2 programs working
  unchanged.
- There are no exception objects, error codes, or stack traces: an
  error is a message string. That is a deliberate small design.
- Integer overflow wraps modulo 2^64, as in C. It is not checked
  (including `INT64_MIN / -1`, which wraps instead of trapping).
  Overflow cannot corrupt memory — indexes stay bounds-checked —
  but it can silently produce wrong numbers. See SECURITY.md.
- **Depth limits.** Source nesting is capped at 256 levels,
  expression depth at 8192, import chains at 512 files, and source
  files at 64 MiB; past those the compiler reports a clean error
  instead of crashing. JSON nesting is capped at 200 levels.
  Unbounded runtime recursion ends with
  `runtime error: stack overflow`, exit code 1.

## Performance, stated plainly

Measured on the build VM (AMD EPYC, Linux, median of 11 runs,
2027-01-01; full method and tables in `benchmarks/RESULTS.md`).
Fair workloads read their size from stdin, so no compiler can
pre-compute the answer:

| Workload | Born 1.3.0 | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 15.64 ms | 7.67 ms | 7.66 ms | 2.04x |
| loop sum 50M, n from stdin | 31.96 ms | 32.00 ms | 31.98 ms | 1.00x |
| nested loops 3000x3000 | 31.90 ms | 15.86 ms | 15.95 ms | 2.01x |
| call-heavy 20M small calls | 214.79 ms | 164.72 ms | 164.73 ms | 1.30x |
| list push/sum 2M | 32.20 ms | 32.30 ms | 32.25 ms | 1.00x |
| string building 8000 concats | 114.64 ms | 164.84 ms | 165.08 ms | 0.70x |
| record access 1M | 32.22 ms | 64.34 ms | 64.44 ms | 0.50x |
| empty program startup | 1.41 ms | 1.36 ms | 1.42 ms | 1.04x |
| compile the fib program | 3.89 ms | 114.33 ms | 114.72 ms | 0.03x |

- The build VM throttles CPU in roughly 16 ms slices, so medians
  cluster at multiples of about 16 ms; read small differences with
  care. Same-session interleaved A/B of 1.3.0 against 1.2.0
  measured no speed change: fib(32) 11.02 -> 11.45 ms, fair loop
  27.78 -> 27.79 ms, call-heavy 190.20 -> 190.19 ms, nested loops
  18.26 -> 18.49 ms, compile fib 2.88 -> 2.99 ms (all within
  noise). 1.3 added features without regressing speed.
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
  under 10 ms, and small programs are about 8.7 KB.
- Compiling is about 29x faster than gcc and g++ on this program.
- Born executables include only the runtime parts they use: about
  8.7 KB for small programs, 17.1 KB for programs that read stdin,
  about 21.2 KB for list/string/record benchmark programs, against
  about 16 KB for the C/C++ benchmark programs. The 1.3
  error-handling runtime added about 0.3 KB to small programs.
