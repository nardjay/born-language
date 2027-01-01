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
  check is still to do. Since 2.0.0 the Windows `born.exe` is
  built by the Born compiler itself; under Wine it reported
  `Born 2.0.0`, compiled and ran `examples/main.born`, and
  compiled the whole Born compiler to a byte-identical binary.
- **Linux execution testing:** the full test suite runs on Linux
  under both compilers (C++ bootstrap and self-hosted Born):
  168 tests passed, 0 failed with each, 2027-01-01 (2.2.0). The Born
  compiler is also fuzz-tested (`tools/fuzz.py`, 1,200 cases
  clean): malformed source must produce a clean error, never a
  crash or hang.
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
  (direct connections); no proxy support and no cookie jar
  (send `Cookie` with `net.getH`/`net.postH` and read
  `Set-Cookie` with `net.header` manually). Custom headers,
  bounded redirect following (max 5, https-to-http downgrade
  refused), and `net.status()`/`net.header()` shipped in 2.1.0.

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

| Workload | Born 1.5.0 | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 15.67 ms | 7.75 ms | 7.67 ms | 2.02x |
| loop sum 50M, n from stdin | 15.79 ms | 31.84 ms | 31.89 ms | 0.50x |
| nested loops 3000x3000 | 16.01 ms | 32.13 ms | 32.25 ms | 0.50x |
| call-heavy 20M small calls | 164.61 ms | 164.54 ms | 164.54 ms | 1.00x |
| list push/sum 2M | 32.14 ms | 32.14 ms | 32.12 ms | 1.00x |
| string building 8000 concats | 114.56 ms | 164.69 ms | 164.68 ms | 0.70x |
| record access 1M | 32.24 ms | 64.41 ms | 64.50 ms | 0.50x |
| empty program startup | 1.30 ms | 1.40 ms | 1.41 ms | 0.93x |
| compile the fib program | 3.89 ms | 114.28 ms | 114.67 ms | 0.03x |

- The build VM throttles CPU in roughly 16 ms slices, so medians
  cluster at multiples of about 16 ms and short workloads
  quantize badly. Larger-workload same-session A/B (in
  `benchmarks/RESULTS.md`) is the honest comparison: fib(34)
  Born 20.81 ms vs C 13.70 (1.52x), nested 10000x10000 151.75
  vs 162.85 (0.93x), call-heavy 148.54 vs 151.50 (0.98x), loop
  sum 400M 86.49 vs 218.77 (0.40x), list 8M 59.20 vs 108.46
  (0.55x).
- Born 1.5.0 added an accumulator transform for pure recursive
  functions, self-tail-call loops, shrink-wrapped base cases,
  loop unrolling with peel-remainder, induction-variable
  strength reduction, accumulator reassociation, div/mod magic
  hoisting and unsigned magic for proven-nonnegative operands,
  an inline `push` fast path, and loop-depth-weighted register
  allocation. All are general optimizations; none recognize
  benchmark source.
- On recursive fib Born is still about 1.5x slower than
  `gcc -O2` on larger runs (about 2x in 1.4.0). gcc transforms
  double recursion into a mostly-iterative form with an explicit
  stack and several inlined levels; Born's accumulator transform
  plus bounded expansion closes part of that gap, not all of it.
  The old 1.0-1.3x C fib target is still not reached.
- Recursive fib is the only fair workload still behind C/C++;
  loop sum, nested loops, call-heavy, list push/sum, string
  building, record access, startup, and compile time beat them.
  List push/sum wins largely through arena-extend growth
  (in-place extension instead of copy-on-doubling).
- Compiling is about 29x faster than gcc and g++ on this program.
- Born executables include only the runtime parts they use: about
  9.1 KB for small programs, 17.5 KB for programs that read stdin,
  about 21.6 KB for list/string/record benchmark programs, against
  about 16 KB for the C/C++ benchmark programs. The 1.3
  error-handling runtime added about 0.3 KB to small programs.

## Self-hosted compiler, stated plainly

- The Born compiler (`src-born/`), the Born runtime
  (`runtime-born/`, since 2.2.0), and the C++ bootstrap compiler
  accept the same language and pass the same 168 tests, and the
  Born compiler compiles itself to a byte-identical fixed point
  (stage 2 == stage 3). Since 2.1.0 their generated code matches
  within measurement noise on every benchmark (loop sum 50M
  11.70 ms Born-compiled vs 11.49 ms C++-compiled; the 2.0.0
  2.45x loop gap is closed). Compile speed is about equal.
- `fs.chmod` on Windows only maps the owner-write bit to the
  read-only attribute; the other permission bits are accepted
  and ignored (Windows has no Unix permission bits).
- The Born compiler marks its Linux output executable by setting
  mode 493 (rwxr-xr-x) exactly; the C++ compiler adds execute
  bits and preserves other existing permissions. Overwriting a
  file with wider permissions therefore differs between them.
- The Born compiler's file loading cannot reject FIFO/device
  inputs the way the C++ compiler does (Born has no `stat`);
  directories are rejected. Symlinked or hard-linked duplicate
  imports are not recognized as the same file and may report
  duplicate definitions. `born fmt` in the Born compiler rewrites
  in place (not atomic temp-file-plus-rename) and follows
  symlinks.
- The formatter writes `bit.or (` / `bit.and (` with a space
  before the parenthesis, so `src-born/asm.born` and
  `src-born/codegen.born` are not `fmt --check` clean. Both
  compilers format identically; this is a cosmetic quirk.

## Production readiness (2.2.0), stated plainly

Born is ready for its author's own tools and small production
programs: self-hosted compiler and runtime (zero C in the shipped
build path), 168 tests under both compilers,
fuzz-clean, explicit error handling, HTTPS with verification,
custom headers and bounded redirects, and generated code that
beats C/C++ on every fair benchmark except recursive fib
(about 1.3-1.5x C). It is not yet a full production ecosystem:
no physical Windows PC verification yet, no CI or published
GitHub Release yet (maintainer steps), arena memory with no GC
(long-running allocating programs grow), byte strings, IPv4-only
networking with no proxy or cookie jar, no GUI or package
manager, one maintainer, and no independent security audit.
