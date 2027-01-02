# Born — Limitations

This document states Born's known limits plainly. Born is a serious,
full language with a deliberately focused scope; the limits below are
design decisions and current boundaries, recorded so users can rely on
exactly what Born does and does not do.

## Platform

- **x86-64 only (native).** The compiler emits native x86-64
  machine code. Other architectures (ARM64, 32-bit x86) are not
  supported. Since 2.7.0 there is also a WebAssembly target
  (below), which runs wherever a browser or Node runs.
- **Windows, Linux, and WebAssembly targets.** `born build` targets
  the compiler's host OS by default; `--target windows|linux|wasm`
  selects explicitly. Windows and Linux have the same language
  semantics; wasm is the console core (next section). Other
  operating systems are not supported.
- **Windows execution testing:** Windows `.exe` programs produced by
  Born, and the Windows `born.exe` compiler itself, were executed and
  verified under Wine 12.0-rc2 on Linux (2027-01-01): compiling
  `examples/main.born` with `born.exe` and running the resulting
  `main.exe` (`hello Xay` / `45` / `55`), a multi-file program,
  `born fmt`, `born check --json`, HTTP, and HTTPS against a local
  TLS server (trusted certificate accepted, untrusted rejected).
  They have not yet been run on a physical Windows PC; that final
  check is still to do. For 2.6.0, Wine ran `born.exe --version`
  (`Born 2.6.0`), `main.exe`, the thread mutex/channel and GC
  stress programs, and the sample API server (answered host
  `curl` requests). For 2.5.0, Wine ran `born.exe --version`
  (`Born 2.5.0`) and the sample GUI counter
  (`examples/apps/gui-counter/gui-counter.exe`, a GUI-subsystem
  executable): the window rendered, and synthetic clicks, typing,
  and list selection all worked. For 2.4.0, Wine ran `main.exe`
  (`hello Xay` / `45` / `55`) and the
  GC stress program (42M allocations, heap flat, checksum matching
  Linux). `born.exe` *building* under Wine crashed inside Wine's
  kernelbase in this environment — identically for the shipped
  2.3.0 `born.exe`, so it is an environment issue, not a 2.4.0
  regression — and the Wine self-compile byte-identity check
  could not be repeated here. Since 2.0.0 the Windows `born.exe` is
  built by the Born compiler itself; under Wine it reported
  `Born 2.0.0`, compiled and ran `examples/main.born`, and
  compiled the whole Born compiler to a byte-identical binary.
- **Linux execution testing:** the full test suite runs on Linux
  under both compilers (C++ bootstrap and self-hosted Born):
  206 tests passed, 0 failed with each, 2027-01-02, including
a GUI case run both headless and against an Xvfb display, thread
mutex/channel/GC-stress cases, and an HTTP server self-test. The Born
  compiler is also fuzz-tested (`tools/fuzz.py`, 1,200 cases
  clean): malformed source must produce a clean error, never a
  crash or hang.
- **Fixed load address for Windows programs.** Born's PE output has no
  relocation section, so Windows loads it at its preferred image base
  (`0x140000000`). This is normal for a standalone executable; it only
  matters if that address range is already taken in the process, which
  cannot happen for the main executable image.

## WebAssembly target (since 2.7.0), stated plainly

- **Console core only.** `--target wasm` supports the full core
  language plus `fs`, `os`, `json`, `math`, `time`, `str`, `bit`,
  and `gc`, with the same garbage collector and `try`/`fail`
  semantics as native. `net`, `gui`, `thread`, and `server` are
  compile errors with the exact message
  `module 'net' is not supported on the wasm target` (name
  substituted), in both compilers. There is no browser DOM, canvas,
  or fetch API for Born programs; the host page is stdout/stdin
  glue.
- **Virtual file system.** `fs`/`os` run against the host's file
  system abstraction. In the playground and the generated host
  page that is an in-memory map that starts empty on every run —
  files do not persist and real files are never touched. Under
  `tools/wasm-host.mjs` (Node) it can be the real file system
  relative to the working directory, which is a maintainer/test
  harness, not a sandbox. `os.args()` is the host-provided list
  (no program name), `os.cwd()` is host-provided (`"/"` in the
  playground), `os.name()` returns `"wasm"`.
- **Sizes.** A hello-world module is 54,711 bytes (the split
  runtime still links only what a program uses, but a wasm module
  carries more runtime than a 21-25 KB native program). The
  compiler itself as `born.wasm` is 4,513,128 bytes; the
  playground downloads it lazily on first Run and compiles a hello
  program in about 272 ms (browser/Node measurement).
- **Memory.** Linear memory starts at 64 MiB and grows to at most
  576 MiB: runtime/user data, a 16 MiB shadow stack, an arena, and
  the same 512 MiB GC heap cap as native. Live data beyond the
  heap is the same catchable `out of memory` error.
- **Recursion depth is host-limited.** Each Born call is also a
  host call, so very deep recursion can exhaust the browser/Node
  stack before Born's own checks; the glue maps that to the clean
  `runtime error: stack overflow`, exit code 1. Measured: 118 of
  119 applicable program cases pass on wasm under Node, 23
  `net`/`gui`/`thread`/`server` cases are skipped, and the one
  failure is a deep-recursion case under Node's default stack
  (129-deep recursion passes with `--stack-size=8192`).
- **Sleep and looping.** `time.sleep` is a host busy-wait; the
  playground caps one sleep at 5 seconds. There is no Web Worker
  isolation yet, so an infinite loop freezes the playground tab
  until the browser intervenes. `ask` reads the host stdin (the
  playground's input box); it cannot prompt interactively
  mid-run beyond what was typed there.
- **Verification.** Both compilers emit byte-identical `.wasm`
  and host-page output for the test programs, with one known
  exception: compiling the compiler itself to wasm differs in
  2 bytes between the C++ bootstrap and the Born compiler. The
  cause is pre-existing and not wasm-specific: the Born lexer's
  float-literal parsing rounds `9223372036854775808.0` off by
  1 ulp compared with the C++ compiler, and that literal occurs
  in the compiler source. The wasm test runner
  (`node tools/run_wasm_tests.mjs`) compares exact stdout, exit
  code, and stderr against the native expectations; the compiler
  compiled to wasm compiles hello and the output runs. Browser
  coverage is the playground itself; no separate browser-matrix
  testing has been done.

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

- **Garbage-collected heap (since 2.4.0).** Strings, lists, maps,
  and records live on a 512 MiB heap managed by a conservative,
  non-moving mark-sweep collector in the Born runtime. Unreachable
  objects, including cycles, are reclaimed automatically; there is
  no manual free and no finalizer. Collection triggers when bytes
  allocated since the last collection exceed max(8 MiB, the
  live bytes), on allocation failure (collect, retry, then the
  clean catchable `out of memory` error), or via `gc.collect()`
  (`import gc`, SPEC.md section 10.9).
- **Collector costs, stated plainly.** Pauses are stop-the-world and
  proportional to the live heap (marking plus sweep); there is no
  incremental or generational collection. Conservative scanning can
  retain garbage through stale stack/heap words that look like heap
  pointers, and stale words past a list's length can do the same.
  The collector never moves objects, so fragmentation is real: a
  large allocation can fail while enough total free bytes remain
  split across blocks. The 512 MiB heap is a hard cap — live data
  beyond it is an out-of-memory error, and there is no option to
  raise it. Allocation carries a 16-byte header per block, so a
  million small live records cost about twice their field bytes.
  In exchange, garbage churn is bounded: the reference stress
  program (42M allocations, about 82 KB live) holds heap flat at
  about 8.5 MiB and 8.1 MiB RSS, where the pre-2.4 arena died
  out-of-memory at 512 MiB RSS on the same program.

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
- **Namespaces are per module, plain imports still share.** Since
  2.8.0, `import "mathx.born" as mathx` and package imports
  (`import "mathx"`) export only `pub` names through an alias, so
  libraries cannot collide. Plain `import "helper.born"` is
  unchanged: those files share one program-wide namespace and two
  of them cannot define the same name. A module imported both
  plain and namespaced (or inside two namespaces) is two separate
  instances with separate globals. The standard library modules
  are built in; a file must import a module itself to use it.
- **Packages are git/path only.** `born add/install` resolves
  dependencies from git URLs (tag/branch/rev) or local paths into
  a cache, with a `born.lock` of commits and SHA-256 file hashes
  verified on build. There is no central registry, no version
  solver beyond flat resolution (conflicting sources for one name
  are an error), and fetching needs the system `git`. Installing
  never runs package code. Package imports do not resolve in the
  browser playground (no file system); namespaces do.
- **No classes or OOP, no English-sentence syntax.** These are
  stated non-goals. Structured data is expressed with `type`
  records and functions.

## GUI (since 2.5.0), stated plainly

- **One window, five widgets.** `import gui` opens one dark window
  with label, button, text input, checkbox, and list widgets
  (SPEC section 10.10), positioned in absolute pixels. There is
  no layout engine, no images, no menus or dialogs, no multiple
  windows, and one built-in font size in v1. At most 256 widgets.
- **Poll events, no callbacks.** Born has no closures, so
  `gui.poll()` blocks for the next event and the program checks
  `gui.clicked(id)` / `gui.changed(id)`. There are no timers or
  background redraws: nothing repaints while `poll()` waits, so
  animation is not possible in v1.
- **Platform rendering.** Windows draws with native Win32
  (`user32`/`gdi32`, Segoe UI) and GUI programs are GUI-subsystem
  executables with no console, so `out` has nowhere to go. Linux
  draws with X11 core fonts via `libX11.so.6` (linked only by GUI
  programs; console programs stay static) and assumes a TrueColor
  visual, the norm on current X servers. No Wayland-native path;
  XWayland works through X11.
- **Text input is printable ASCII in v1.** UTF-8 text passed to
  labels and buttons renders as the platform font allows, but
  typing multi-byte characters does not work yet. Strings remain
  byte strings everywhere.
- **Verification:** Linux rendering and synthetic events under
  Xvfb, Windows rendering and synthetic events under Wine. A
  physical Windows PC run and a real Linux desktop run are still
  to do.

## Threads and server (since 2.6.0), stated plainly

- **Shared-data races are the program's responsibility.** Globals
  and heap objects are shared memory; unsynchronized concurrent
  mutation has unspecified results. Use `thread.mutex` or
  `thread.channel`. The garbage collector itself is thread-safe
  regardless: allocation is serialized once threads exist, and
  collection stops every thread and scans its stack and registers.
  A worker that fails while holding a mutex leaves it locked;
  there is no deadlock detection and mutexes are not recursive.
- **Caps:** 255 worker threads at once (8 MiB stack each), 4096
  mutexes per process, 256 channels at once (capacity 1..65536
  ints; no unbuffered channel and no non-blocking receive in
  v1), 64 servers and 256 clients at once.
- **Exit kills workers.** `start` returning, or `os.exit` from any
  thread, exits the process even with workers running. Worker
  stack overflow is the same clean process exit as on the main
  thread, not catchable. `gui` is main-thread only.
- **The server is plain HTTP.** No HTTPS server yet (the `net`
  client does TLS); use a TLS-terminating proxy for public
  exposure. The listener binds `0.0.0.0` — all interfaces — so a
  Born server is reachable from the network, not just localhost.
  Limits: 16 KiB header block, 128 headers, 1 MiB body, 10-second
  receive/send timeouts. One client must be used from one thread
  at a time, and closing a listener from another thread does not
  reliably wake a blocked `server.accept`.
- **Verification:** Linux thread/GC/server tests plus repeated
  race-stress and 50-client load runs on the build VM; Windows
  thread, GC-stress, and API-server programs under Wine. A
  physical Windows PC run is still to do, as for the rest of Born.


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

Measured on the build VM (AMD EPYC, Linux, median of 11
interleaved whole-process runs, 2027-01-02, for the 2.6.0 native
build; full method and tables in `benchmarks/RESULTS.md`. 2.7.0
adds the WebAssembly target and these native numbers were not
re-measured for it; wasm performance is not benchmarked against
C/C++ — the playground compile time above is the stated figure). Fair workloads read their size from
stdin, so no compiler can pre-compute the answer, and outputs are
verified before timing:

| Workload | Born 2.6.0 (measured) | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 1.91 ms | 16.12 ms | 16.37 ms | 0.12x |
| loop sum 50M, n from stdin | 16.20 ms | 32.37 ms | 32.48 ms | 0.50x |
| nested loops 3000x3000 | 32.47 ms | 32.60 ms | 32.60 ms | 1.00x |
| call-heavy 20M calls | 165.15 ms | 165.20 ms | 165.04 ms | 1.00x |
| list push/sum 2M | 32.46 ms | 64.65 ms | 64.81 ms | 0.50x |
| string building 8000 concats | 64.73 ms | 265.56 ms | 265.56 ms | 0.24x |
| record access 1M | 114.90 ms | 114.99 ms | 114.94 ms | 1.00x |
| empty program startup | 1.63 ms | 1.87 ms | 1.80 ms | 0.87x |
| compile the fib program | 8.28 ms | 165.02 ms | 165.44 ms | 0.05x |

- The build VM quantizes short runs into roughly 16 ms slices, so
  medians cluster and the last digits are noise; the nested-loop
  and record rows above are slice-bound for both languages.
  Dedicated interleaved runs (median of 11-15, outputs verified)
  measured fib(32) at 0.45 ms for Born vs 5.78 ms for C and
  5.90 ms for C++, fib(34) at 0.70 ms vs 13.71/14.07 ms, record
  access 1M at about 48 ms vs C about 49 ms, and list push/sum 2M
  at about 15 ms vs C about 26 ms. Whole-process startup is
  included in every number.
- The garbage collector's measured cost, honestly: against the
  2.3.0 never-freed arena on the same VM, record access 1M is
  about 1.6x the arena time (about 48 ms vs about 30 ms) while
  staying ahead of C, list push/sum is back at arena speed (list
  growth extends in place again), string building is about 5x
  faster than the arena in the suite above (freed concat buffers
  are reused cache-hot instead of faulting fresh pages), and the
  compiler's self-compile is about 1.3 s vs about 0.9 s for the
  arena build at higher peak RSS (about 413 vs 394 MiB) — the
  compiler keeps a large live graph, so marking it is real work.
  Allocation-heavy programs with a large live set pay the most;
  garbage churn with a small live set is bounded and fast.
- Born wins recursive fib, previously the only fair workload
  behind C, with two general optimizations: full expansion of
  small pure self-recursive functions at every self-call site (up
  to four rounds, 512-node expression cap), and lazy
  common-subexpression elimination of identical pure calls with
  local-only simple arguments repeated within one statement. The
  cache lasts only for that statement execution; there is no memo
  table across calls or across the program, and no benchmark is
  recognized. Double recursion still grows exponentially, with a
  much smaller constant because repeated subcalls exposed by
  expansion are shared.
- Eligibility limits, stated plainly: expansion and the
  accumulator/tail-call transforms are self-recursion only, so
  mutual recursion is not expanded (mutual tail recursion still
  runs, and duplicated pure mutual calls can still be CSE-shared).
  Pure-call CSE requires a pure callee, scalar return, and
  local-only simple arguments; calls reading globals or fields,
  impure calls, and loop-condition expressions are not cached.
  Lazy evaluation preserves side-effect order and short-circuit
  behavior, pure functions cannot `fail`, and deep recursion still
  ends in the clean stack-overflow error.
- Call-heavy is at parity with C/C++ in this suite (1.00x), not
  ahead; record access is parity in the slice-quantized suite and
  slightly ahead in dedicated medians. The constant-size loop10m row in
  `benchmarks/RESULTS.md` still favors C/C++ because gcc/g++
  constant-fold the sum at compile time; that row is not a fair
  loop-throughput comparison.
- Compiling the fib program was about 14x faster than gcc/g++ in
  the 2.6.0 suite above. For 2.7.0, median compile of the fib
  program is 21.5 ms with the Born compiler vs 8.6 ms with the
  C++ bootstrap vs about 165 ms for C — still about 0.13x C, but
  slower than the old figure because the embedded runtime tables
  the Born compiler hex-decodes on every build grew with the
  gui/thread/server/wasm data. The self-hosted compiler compiles
  the whole compiler in about 1.93 s.
- Born executables include only the runtime parts they use: about
  21 KB for an empty program and about 25 KB for the fib/loop/list
  benchmark programs (29 KB for record, which carries the inline
  allocation fast path), against about 16 KB for the C/C++
  benchmark programs. The collector is most of that growth over
  2.3.0's roughly 9-13 KB.

## Self-hosted compiler, stated plainly

- The Born compiler (`src-born/`), the Born runtime
  (`runtime-born/`, since 2.2.0), and the C++ bootstrap compiler
  accept the same language and pass the same 206 tests, and the
  Born compiler compiles itself to a byte-identical fixed point
  (stage 2 == stage 3). Their generated code matches within
  measurement noise on the benchmarks, and for
  `benchmarks/fib-input.born` the two compilers emit a
  byte-identical executable. The Born compiler compiles more
  slowly than the C++ bootstrap (whole compiler about 1.93 s in
  2.7.0; fib program median 21.5 ms vs 8.6 ms, still about
  0.13x `gcc -O2`). One known cross-compiler difference: the
  Born lexer's float-literal parsing rounds
  `9223372036854775808.0` off by 1 ulp vs the C++ compiler, so
  compiling the compiler itself to wasm differs in 2 bytes
  between the two compilers (pre-existing, not wasm-specific).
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

## Production readiness (2.8.0), stated plainly

Born is ready for its author's own tools and small production
programs: self-hosted compiler and runtime (zero C in the shipped
build path), 206 native tests under both compilers plus 120/121
applicable program cases on the WebAssembly target,
fuzz-clean, explicit error handling, HTTPS with verification,
custom headers and bounded redirects, a garbage collector that
bounds long-running allocating programs, and generated code that
is at or ahead of C/C++ on every fair benchmark workload measured,
including recursive fib. It is not yet a full production ecosystem:
no physical Windows PC verification yet and no published
GitHub Release yet (maintainer steps; CI does run on GitHub
Actions, Linux and Windows on every push, first green
2027-01-02), a 512 MiB heap cap with
stop-the-world pauses proportional to live data, byte strings,
IPv4-only networking with no proxy or cookie jar, a v1 GUI
(one window, five widgets, no layout/images), a git/path-only
package system with no registry or ecosystem yet, one maintainer,
and no independent security audit. The wasm target (2.7.0) is the
console core only: virtual file system, host-limited recursion,
and no worker isolation in the playground yet.
