# Born Changelog

All notable changes to Born. Versions follow semantic versioning
(see README.md): within a major version, existing programs keep
compiling with the same meaning.

## 2.8.0 — namespaces and packages

- **Namespaces** (SPEC section 3.2): `import "mathx.born" as mathx`
  exports only the module's `pub` functions, constants, variables,
  and record types through the alias — `mathx.describe(21)`,
  `mathx.Vec { x: 3, y: 4 }`, `list mathx.Vec`,
  `thread.spawn(mathx.worker, 1)`. Everything not `pub` is private
  and using it (or an unknown member) is a clear compile error. A
  module is its entry file plus the files it plain-imports; plain
  `import "helper.born"` is unchanged, so existing programs keep
  working. Two libraries can now both export `describe`.
- **Packages** (SPEC section 3.3): `born.toml` manifest,
  dependencies by git URL (tag/branch/rev) or local path,
  `born init`, `born add <git-url>[@ref]` / `born add --path <dir>`,
  `born install [--offline]`, and `born build` with no file builds
  the manifest package. Git dependencies are fetched with the
  system `git` into a cache (`$BORN_CACHE`, else `~/.born/cache`);
  `born.lock` records each package's commit and a SHA-256 hash of
  its files, verified before every build. No central registry, and
  installing never runs package code. Transitive dependencies
  resolve flat; conflicting sources for one name are an error.
  Example: `examples/packages/` (mathx + textx + app).
- **`os.run` / `os.capture`**: run a program directly (argv list,
  no shell), return its exit code or capture its stdout. This is
  also how the package manager drives `git`. On the wasm target
  both fail cleanly (no processes in the browser sandbox).
- Namespaces work on the wasm target and in the playground
  compiler (`born.wasm`, 4,844,785 bytes); package imports need a
  file system and report `unknown package` in the browser.
- 206 tests pass with both compilers (145 program cases, 50
  compile-error cases, 7 package tests, 4 tooling; was 192), fuzz
  1,200 clean, stage 2 == stage 3 byte-identical, benchmarks
  spot-checked with no native regression, Windows `born.exe`
  verified under Wine including a namespace + `os.capture`
  program. Physical Windows PC verification is still to do.

## 2.7.0 — WebAssembly target and playground

- **`born build --target wasm`** (SPEC section 13.2): Born compiles
  to a real WebAssembly module plus a small host `.html` page.
  Both compilers (Born and the C++ bootstrap) implement the
  backend and emit byte-identical `.wasm` and host-page output for
  the same source, with one known exception below. The module exports `memory` and
  `main() -> i32`, imports only the `env` host surface it uses
  (stdout/stdin, exit, clock, sleep, sin/cos/pow, virtual-FS
  `fs_*`, args/env/cwd), and links only the runtime parts the
  program uses: a hello-world module is 54,711 bytes.
- **Same runtime, in wasm.** `runtime-born/main-wasm.born` (core +
  `fs`/`os` + `json` + `platform-wasm.born`) is the Born-written
  runtime compiled for wasm: the mark-sweep garbage collector
  (512 MiB heap inside linear memory, 64 MiB initial / 576 MiB
  max), a 16 MiB shadow stack holding locals/temps/GC roots,
  `try`/`fail` via a checked fail flag, and `return_call` tail
  calls. JavaScript is host glue only — there is no JavaScript
  implementation of Born.
- **Playground.** The website gains
  [playground.html](https://born-language.vercel.app/playground.html):
  `born.wasm` (4,513,128 bytes) is the Born compiler itself
  compiled for the wasm target, downloaded lazily on first Run.
  It compiles your source in the browser (hello in about 272 ms,
  browser/Node measurement) and runs the module it produced;
  nothing is sent to a server. Preset examples, a share link
  encoding the code in the URL hash, and a standard-input box for
  `ask` are included.
- **Unsupported on wasm, plainly:** `net`, `gui`, `thread`, and
  `server` fail at compile time with the exact error
  `module 'net' is not supported on the wasm target` (name
  substituted) in both compilers. `fs`/`os` run on the host's
  in-memory virtual file system (empty on every playground run;
  `os.name()` returns `"wasm"`), `ask` reads host stdin, and
  `time.sleep` is a host busy-wait capped at 5 seconds per sleep
  in the playground. Recursion depth is limited by the host call
  stack as well as Born's shadow stack (mapped to the clean
  stack-overflow error, exit 1), and an infinite loop freezes the
  playground tab — no Web Worker isolation yet.
- **Proof:** 192/192 native tests pass under both the C++
  bootstrap and the Born stage-2 compiler, fuzz 1,200 cases clean
  (seed 20270101); on wasm,
  118 of 119 applicable program cases pass under Node with exact
  expected output, 23 `net`/`gui`/`thread`/`server` cases are
  skipped, and the one failure is a deep-recursion case exceeding
  Node's default host stack (129-deep recursion passes with
  `--stack-size=8192`). Stage 2 == stage 3 byte-identical
  (3,238,944 bytes, SHA-256
  `5d077fd46524dee7f2fd115ccd2e3a0cb50b9e34fe9f39cebad35b328aca8b2f`);
  the compiler compiled to wasm compiles hello and the output
  runs. Known gap: compiling the compiler itself to wasm differs
  in 2 bytes between the C++ and Born compilers, from a
  pre-existing Born-lexer float-literal rounding difference
  (`9223372036854775808.0`, off by 1 ulp). Compile speed, honestly:
  fib program median 21.5 ms (Born compiler) vs 8.6 ms (C++
  bootstrap) vs about 165 ms (C), about 0.13x C — the runtime
  tables decoded on every build grew with gui/thread/server/wasm;
  self-compile about 1.93 s. Benchmark spot-check: fib/list/
  string/startup win, loop/nested/calls/record parity-ish under
  load; the full native tables in README/LIMITATIONS/RESULTS.md
  remain the 2.6.0 measurements, not re-measured for this
  release. Physical Windows PC verification is still to do, as
  before.

## 2.6.0 — threads and HTTP server

- **`import thread`** (SPEC section 10.11): true OS threads.
  `thread.spawn(worker, arg)` takes the bare name of a
  `fun(int) int` function (Born has no closures; anything else is
  a compile error in both compilers) and returns a thread id;
  `thread.join(id)` returns the worker's result;
  `thread.detach(id)` gives up joining so the runtime reaps the
  thread when it finishes (a thread-per-client server would
  otherwise fill the 255-slot table with finished handlers —
  found by sustained load testing; detached results/errors are
  discarded). Also
  `thread.sleep`/`yield`/`id`, non-recursive mutexes
  (`thread.mutex`/`lock`/`unlock`; relocking your own mutex or
  unlocking one you do not hold is a catchable failure), and
  bounded int channels (`thread.channel(cap)` 1..65536,
  `send`/`recv`/`close`; receiving from a closed, drained channel
  is a catchable failure). At most 255 workers at once, 8 MiB
  stack each with a guard page.
- **Per-thread errors.** `try`/`else`, `fail`, `lastError()`, and
  the `net` response state (`net.status()`/`net.header()`) belong
  to the calling thread, so concurrent `net` requests do not
  serialize or mix responses. An uncaught failure inside a worker
  unwinds only that thread; `thread.join` rethrows it in the
  joining thread. `gui` calls from a worker are a catchable
  failure (main-thread only); stdout writes and `ask` are
  serialized once threads exist. `start` returning exits the
  process even if workers still run — join what matters. Shared
  globals/heap mutation is the program's responsibility via
  mutex/channel; the GC stays safe regardless.
- **Thread-safe GC, no pthread, still static on Linux.** Linux
  threads are raw `clone` + mmap stacks + futex waits; Windows
  uses `CreateThread` + `WaitOnAddress`/`WakeByAddress`
  (imported from `kernelbase.dll`, which Wine implements, instead
  of the `kernel32.dll` stubs). Allocation takes a spinlock only
  once a thread has ever been spawned, so single-threaded
  programs pay one flag check; the inline record-allocation fast
  path is disabled in programs that import `thread`. Collection
  is stop-the-world: the collector stops every other registered
  thread — Linux via a `SIGUSR1` handler on an alt stack that
  copies the interrupted registers and parks on a futex,
  Windows via `SuspendThread` + `GetThreadContext` — scans each
  stopped thread's registers and stack plus the globals, sweeps,
  then resumes them. A heap pointer held only in a worker's
  local or register survives collection.
- **`import server`** (SPEC section 10.12): HTTP/1.1 server.
  `server.listen(port)` binds `0.0.0.0`; `server.accept` blocks;
  `server.next(client)` parses one request (loop it for
  keep-alive; `Connection: close` honored; pipelining handled);
  `server.method`/`path`/`body`/`header` read it;
  `server.respond(client, status, contentType, body)` answers
  once (HEAD body suppressed, `Content-Length` kept);
  `server.closeClient`/`server.close` close. Chunked request
  bodies and `Expect: 100-continue` are supported. Limits: header
  block 16 KiB / 128 headers (431), body 1 MiB (413), malformed
  request line/headers/framing 400 with the connection closed
  (including ambiguous `Content-Length`/chunked combinations),
  10-second receive/send timeouts. Plain HTTP only — no HTTPS
  server yet; the `net` client TLS is unchanged. One thread per
  client is the intended shape.
- **Sample app:** `examples/apps/api-server/` — concurrent JSON
  API (`GET /`, mutex-guarded `GET /api/count`, `POST /api/echo`,
  404 JSON), thread per client. Load test on the build VM: 50
  parallel clients x 20 keep-alive requests, all 1,000 responses
  correct, counter values exactly 1..250 with no duplicates,
  about 1,180 requests/second; sustained 10 rounds (10,000
  requests) all correct with RSS plateauing at about 12.3 MiB.
- **Compiler/runtime groundwork, both compilers in lockstep:**
  spawn checker special case and call-edge reachability, new raw
  intrinsics (`cas`, `atomicAdd`, `callPtr`, `fence`, `pause`,
  `tid`, `cloneCall`, `winThreadEntry`) plus a third tiny
  compiler-emitted stub (12-byte Windows thread entry; SPEC
  13.1), per-thread try/error/net state in a runtime slot table.
  Generated runtime data (`src-born/runtime-data.born`) is now
  hex-encoded string chunks decoded per target instead of
  int-list literals: the self-hosted compiler shrank from about
  18 MB to about 2.4 MB and its self-compile no longer approaches
  the 512 MiB heap. Also fixed two latent bugs thread testing
  exposed: loop div/mod-by-constant magic hoisting now treats
  module calls as calls in the C++ compiler (matching Born), and
  Windows platform/raw calls with an odd argument count now keep
  the stack 16-byte aligned at the call (Wine faulted on the old
  padding in `WakeByAddressAll`/`ResumeThread` paths), and the
  Linux clone flags now include `CLONE_CHILD_SETTID` — without it
  the clear-tid word was never set, so `join` could free a worker
  stack while the worker was still exiting on it (intermittent
  segfault under race stress, caught by re-running it). The same
  stress re-run caught two more: the join reap futex must use the
  shared (not private) futex key to match the kernel's
  clear-child-tid wake, and the Linux main-thread slot now
  records a stack low bound so a worker-triggered collection
  scans the main stack instead of freeing objects only main
  locals referenced. Per-thread state also had a speed trap:
  `clearError` resolved the current thread slot on every library
  call, and the Born compiler building a program made about
  740,000 `gettid` syscalls (build time about 790 ms for a small
  program, self-compile about 16 s); with a no-threads fast path
  those are about 20 ms and about 1.4 s.
- **Proof:** 192/192 tests under both compilers (8 new program
  cases: spawn/join, detach slot recycling, mutex counter exact total, channel sum,
  worker fail + join rethrow, multi-thread GC stress with shared
  list/map/record/cycle checksum, HTTP server self-test, error
  cases; 5 new compile-error cases), fuzz 1,200 clean, stage 2 ==
  stage 3 byte-identical, race stress (8 threads x 3,000 mutex
  increments with allocation and explicit GC, 5,000-value channel)
  exact 20/20 runs, single-thread fair benchmarks at or ahead of
  C/C++ with no regression (fib 0.12x, loop 0.50x, list 0.50x,
  string 0.24x, nested/calls/record parity), Windows thread,
  mutex/channel, GC-stress, and API-server programs verified under
  Wine (host `curl` against the Wine server); a physical Windows
  PC run is still to do.
- **Limits, plainly:** shared-data races are yours to prevent;
  no unbuffered channel or non-blocking receive; caps of 255
  workers / 4096 mutexes / 256 channels / 64 servers / 256
  clients; worker stack overflow exits the process; closing a
  listener may not wake a blocked `accept`; server is HTTP-only
  on all interfaces. See LIMITATIONS.md.

## 2.5.0 — GUI window and widgets

- **`import gui`** (SPEC section 10.10): one dark-themed window with
  custom-drawn label, button, text input, checkbox, and list
  widgets, positioned in pixels. Born has no closures, so events
  use a poll model: `gui.poll()` waits for the next event, then
  `gui.clicked(id)` / `gui.changed(id)` say what happened. Tab
  cycles focus; Space/Enter activate; the list scrolls with the
  wheel and arrow keys; resize and close are reported through the
  same loop. At most 256 widgets; bad ids and calls before
  `gui.window` are catchable library failures.
- **Platforms, no toolkit, no C:** Windows uses native Win32
  (`user32`/`gdi32`) and GUI programs build as GUI-subsystem
  executables (no console window); Linux uses X11 (`libX11.so.6`,
  linked only by programs that import `gui` — console programs
  stay fully static and carry no GUI runtime code, split runtime
  preserved). Widget text and list items are GC-rooted.
- **Compiler fixes the GUI needed, both compilers in lockstep:**
  module calls with five arguments, `raw.call` with up to 16
  arguments (Windows `CreateFontA` takes 14, X11 window creation
  9), Linux dynamic linking generalized from libssl-only to any
  set of system libraries, Windows platform-ABI entry now reads
  stack parameters (5th and beyond; Linux 7th and beyond) — a
  latent bug GUI widget creation exposed — and the PE subsystem
  is GUI when a program imports `gui`, console otherwise.
- **GC tuning:** collection now triggers at max(8 MiB, live bytes)
  instead of twice live, and bump allocation stays within
  max(8 MiB, 2x live). The larger 2.5.0 compiler otherwise ran
  its own self-compile out of the 512 MiB heap; with the tighter
  trigger it self-compiles in about 2.5 s at about 444 MiB RSS,
  and the fair benchmarks stay at or ahead of C.
- **Sample app:** `examples/apps/gui-counter/` (counter, name
  input, checkbox, list) with Linux and Windows builds and
  screenshots. Verified on Linux under Xvfb (rendering plus
  synthetic click/type/select events) and on Windows under Wine
  (rendering, button clicks, typing, list selection); a physical
  Windows PC run is still to do.
- **Proof:** 179/179 tests under both compilers (new GUI case
  covering widget state, GC rooting, and catchable errors, safe
  headless or with a display; two new compile-error cases), fuzz
  1,200 clean against stage 2, stage 2 == stage 3 byte-identical
  (`2a5b3ce6b751490c0499e645b8d300737a61c678847863768e8a7f3d820af5e5`),
  fair benchmarks at or ahead of C/C++ (fib 0.11x, loop 0.50x,
  list 0.50x, string 0.24x, nested/calls/record parity).
- **GUI v1 limits, plainly:** one window, absolute pixel positions
  (no layout engine), one font size, no images/menus/dialogs,
  printable-ASCII text input (UTF-8 typing not yet), X11 core
  fonts on Linux. See LIMITATIONS.md.

## 2.4.0 — garbage collection

- **Conservative mark-sweep GC.** The 512 MiB bump arena that never
  freed is replaced by a non-moving collector in the Born runtime:
  16-byte block headers, segregated free lists (exact classes to
  512 bytes, 1.5x steps above) with splitting and sweep
  coalescing, bump allocation for fresh space, and zero-filled
  reused blocks where the caller does not overwrite (audited per
  call site), so allocation semantics are unchanged. Roots are
  all registers, the stack, user globals, and runtime globals;
  interior pointers (string bytes, list elements) mark their
  containing block via a block-start bitmap. Cycles are collected;
  marking is iterative, so deep structures and deep recursion are
  safe. Blocks whose contents provably hold no heap pointers
  (strings, scalar lists/records, OS buffers) are marked no-scan.
  Collection triggers when bytes allocated since the last
  collection exceed max(8 MiB, twice the live bytes), and on
  allocation failure (collect, retry, then the existing clean,
  catchable out-of-memory error).
- **`import gc`** exposes `gc.collect()`, `gc.liveBytes()`,
  `gc.heapUsed()`, `gc.collections()`, and `gc.allocations()`.
  `raw.gcCollect` is the runtime-only intrinsic behind it.
- **Optimization pass (general, measured).** The first GC build
  regressed allocation-heavy workloads (record creation 2.70x the
  arena time, list push/sum 1.81x, self-compile about 1.4x). The
  final build recovers most of it: inline record-allocation fast
  path in generated code (both compilers; exact size-class pop or
  bounded bump against the collector state, `rt_alloc2` fallback),
  exact-class pop and bounded bump preference in the allocator
  (bump only while heap in use stays within max(8 MiB, 4x live
  bytes), so garbage churn reuses free space and stays bounded),
  deferred block-start bitmap (set in bulk at collection instead
  of a read-modify-write per allocation), list/map/buffer growth
  extending in place when the block is newest or has a free
  neighbor, audited zero-fill removal (record fields, strings,
  scalar list elements, map slots/entries, sort scratch), and
  mark/sweep micro-optimizations (bitmap-word caching, single
  flag tests, no clear-range call for single-block dead runs).
  Threshold experiments were measured and rejected: a 4x-live
  trigger and a 16 MiB floor did not help record access, and a
  tighter 2x bump bound made record access and self-compile
  slower, so the trigger stays max(8 MiB, 2x live).
- **Proof:** 176/176 tests under both compilers (7 new GC tests:
  garbage with live data, cycles, deep structure/recursion,
  try/OOM across collection, global/input roots, mark-epoch
  regression, map/string pressure), fuzz 1,200 clean against
  stage 2, stage 2 == stage 3 byte-identical
  (`0cd062c3485c3f04b209fa0bbbe9e45b6524569248540f998324aa2aa727fea1`),
  runtime chunks byte-identical between compilers. A stress
  program making 42M allocations (strings, lists, maps, cyclic
  records) with about 82 KB live completes with heap flat at
  about 8.5 MiB and 8.1 MiB RSS; the 2.3.0 arena dies
  out-of-memory at 512 MiB RSS on the same program.
- **Honest costs:** against the arena on the same VM, record
  access 1M is about 1.6x the arena time (about 48 ms vs about
  30 ms dedicated medians) while staying ahead of C (about
  49 ms); list push/sum 2M is back at arena speed (about 15 ms,
  about 0.5x C); string building is much faster than the arena
  (32 ms vs 165 ms in the median-of-11 suite; reuse beats fresh
  pages); fib/loop/call-heavy are unchanged. Compiler
  self-compile is about 1.3 s vs about 0.9 s for the arena build
  at higher peak RSS (about 413 vs 394 MiB) because the compiler
  keeps a large live graph. Small programs grow from about
  9-13 KB to about 21-29 KB (the collector). Conservative
  scanning can retain some garbage through stale stack/heap
  words, pauses are stop-the-world and proportional to live
  data, fragmentation can make a large allocation fail while
  free bytes remain, and the 512 MiB heap is a hard cap.
  Windows cross-builds; not yet verified on physical Windows.

## 2.3.0 — win the fib benchmark

- **Full recursive expansion.** A small pure self-recursive
  function whose final statement is `ret` is now expanded at
  *every* self-call site, for up to four rounds, stopping before a
  round if the expression would exceed 512 nodes. The previous
  optimizer expanded only the rightmost self-call. Expansion is
  general: it does not recognize fib or any other benchmark, and
  the same transform applies to trib-style and other tree
  recursion. Mutual recursion is not expanded; the existing
  accumulator and self-tail-call transforms remain self-recursion
  only.
- **Lazy pure-call CSE.** Identical calls to a pure function with
  scalar return type and local-only simple arguments, repeated
  within one statement's expressions, are computed once. The first
  occurrence to execute fills a frame cache slot; later occurrences
  in that same statement execution load it. Flags are cleared each
  time the statement executes, loop conditions are excluded, and
  there is no memo table across calls, statements, or the program.
  Lazy evaluation preserves semantics: a duplicated call in an
  untaken short-circuit branch still does not run, side-effect
  order is unchanged, arguments reading globals or fields are not
  cached, and pure functions cannot `fail`, so `try` unwinding is
  unaffected. Deep recursion still ends in the clean
  stack-overflow error.
- **Leaner code generation** in both compilers: simple-expression
  fast path, direct temp-register arithmetic/comparison, affine
  compare folding (`(local +/- imm) cmp imm`), immediate compares,
  and a third temp register where the register budget allows.
- **Benchmarks** (AMD EPYC VM, median of 11 interleaved
  whole-process runs, size from stdin, outputs verified): fib(32)
  1.58 ms vs C 7.77 ms (0.20x), loop 0.49x, nested 0.50x, calls
  1.00x, list 0.51x, string 1.00x, record 0.50x, startup 0.96x,
  compile fib 0.07x. A dedicated median-of-15 fib run, repeated
  twice, measured fib(32) 0.50-0.55 ms vs C 5.77-6.03 ms and
  fib(34) 0.63-0.64 ms vs C 13.54-13.60 ms. Recursive fib was the
  last fair workload behind C; it is now ahead. Double recursion
  still grows exponentially, with a much smaller constant.
- 169/169 tests with each compiler (126 program + 39 error + 4
  tooling), including a new pure-call CSE/tree/mutual/try test;
  1,200 fuzz cases clean (seed 20270101); stage 2 == stage 3
  byte-identical (2,607,680 bytes); C++ and Born compilers emit a
  byte-identical fib executable; Windows `born.exe`/`main.exe`
  verified under Wine (`Born 2.3.0`, `hello Xay` / `45` / `55`,
  api-client help). Physical Windows PC run still pending.
- Compile time checked: stage 2 compiles the fib program in
  5.25 ms and the whole compiler in 895 ms (C++ bootstrap 4.00 ms
  and 473 ms). Full expansion did not cause a compile-time blowup
  on the test suite, examples, or compiler source.

## 2.2.0 — runtime in Born, zero C

- **The runtime is now written in Born.** `runtime-born/`
  (about 5,200 lines: core, fs-os, json, net, and per-platform
  Linux/Windows files) implements everything the C runtime did:
  arena allocator, strings/lists/maps, fs, net including HTTPS
  via the OS TLS stack (OpenSSL on Linux, WinHTTP on Windows,
  certificate verification always on), json, math/time, os, try
  unwinding, stack-overflow handling, and float
  formatting/parsing, with the same semantics and error messages.
  The C runtime is retired to `docs/archive/runtime-c-2.1.c`
  (historical reference, not built). No C is in the build path of
  the shipped compiler or of Born programs; the C++ compiler
  remains only as the emergency bootstrap, and Python is
  build/test tooling only.
- **`import raw` intrinsics (runtime-only).** Raw load/store,
  syscall, OS-library call, bit operations, x87 math, and
  try-frame capture/throw, enabled only by the new
  `born emit-runtime` command. Normal programs importing `raw`
  are rejected at compile time. Documented in SPEC.md 13.1. The
  only non-Born code in a shipped program is two compiler-emitted
  stubs (Linux signal restorer, 9 bytes; Windows stack-overflow
  handler, 111 bytes) plus OS libraries.
- **Pipeline:** `tools/gen_runtime.py --born <compiler>` runs
  `emit-runtime` on `runtime-born/` and regenerates
  `src/runtime_blobs.h` and `src-born/runtime-data.born`
  deterministically. The C++ bootstrap and born-born emit
  byte-identical runtime JSON; the shipped blobs are generated
  by born-born.
- **Bugs found by the port, fixed in both compilers:**
  platform-ABI float returns from `rt_*` functions missed the
  xmm0 conversion on inline `ret` paths (float parsing returned
  garbage); `raw.tryEnter` assumed an rbp frame that lean frames
  do not have (try unwinding looped); Linux `raw.call` used an
  indirect call through the PLT stub address instead of a direct
  call (HTTPS segfaulted). Regression tests added
  (float parse/format, raw rejection).
- 168/168 tests with each compiler (125 program + 39 error + 4
  tooling), including local HTTPS trusted/untrusted; 1,200 fuzz
  cases clean; stage 2 == stage 3 byte-identical (2,659,376
  bytes); Windows `born.exe` (Born-built) verified under Wine:
  version, `main.exe`, api-client help, try and float programs,
  and a full self-compile under Wine byte-identical to the
  shipped `born.exe`. Physical Windows PC run still pending.
- Benchmarks (median of 11, same VM): no regression beyond the
  VM's coarse time-slice quantization — loop/nested/list/record
  at or ahead of C, fib still about 2x C on the small workload,
  startup about 1.4 ms, compile far ahead of C/C++.

## 2.1.0 — loop parity + production pack

- **Loop parity:** the Born code generator now has accumulator
  reassociation, unsigned magic division, and the conditional
  power-of-two division trick (induction-variable strength
  reduction was already equivalent). Born-generated code matches
  C++-generated within noise on every benchmark; the 2.0.0 loop
  gap (2.45x) is closed (loop sum 50M 11.70 vs 11.49 ms).
  Stage 2 == stage 3 byte-identical (2,544,048 bytes).
- **Net production features:** `net.getH`/`net.postH` custom
  headers (`map str str`, injection rejected before sending),
  bounded redirect following (max 5, https-to-http downgrade
  refused, credentials dropped on origin change), and
  `net.status()`/`net.header()` response access. No cookie jar;
  manual Cookie/Set-Cookie documented.
- **Windows try-unwind fix:** caught errors drifted the stack by
  the 32-byte shadow space, corrupting locals on the next loop
  iteration. Fixed in both compilers, regression tests added,
  Wine-verified.
- **C++ float-accumulator miscompile fix:** accumulator
  reassociation now requires an `int` accumulator (the Born
  compiler already did); regression test added.
- **Sample app:** `examples/apps/api-client/` — weather, exchange
  rates, and a generic JSON GET in one Born file (no-key HTTPS
  endpoints, `try/else` errors). Verified against a local
  HTTP/HTTPS fixture server on Linux and Windows/Wine; public
  endpoints unverified from the build VM (outbound blocked).
- **Windows HTTP fix:** `setsockopt` was imported from
  `kernel32.dll` instead of `ws2_32.dll` in both compilers, so
  plain-HTTP programs crashed on Windows. Found by running the
  sample app under Wine; fixed in `src/born.cpp` and
  `src-born/codegen.born`.
- Historical plans archived under `docs/archive/`.
- 166/166 tests with each compiler; 1,200 fuzz cases clean
  against the Born compiler.

## 2.0.0 — self-hosted

The Born compiler is now written in Born (`src-born/`, about
12,000 lines plus generated runtime data). The C++ compiler
(`src/born.cpp`) remains as the bootstrap that builds it first.
Both compilers accept the same language, pass the same 154 tests,
and produce the same diagnostics; the Born compiler compiling
itself reaches a byte-identical fixed point (stage 2 == stage 3,
SHA-256 `2f517bad...`, 2,162,008 bytes; Windows stage binary
2,215,936 bytes, verified under Wine including a full
self-compile under Wine). Bootstrap instructions and the speed
table are in README.md ("Self-hosting").

- **`fs.chmod(path, mode) bool`** (both compilers). Mode is a
  decimal permission number 0..4095 (`493` = rwxr-xr-x,
  `420` = rw-r--r--, `384` = rw-------); Born has no octal
  literals. Failure follows the usual rule: raises inside `try`,
  returns `false` outside with `lastError()` set. On Windows only
  the owner-write bit (128) maps, to the read-only attribute;
  other bits are accepted and ignored. The Born compiler uses it
  to mark its Linux output executable.
- **Per-file module imports are now enforced by both compilers**
  (the Born checker already did this; the C++ compiler now
  matches). A file must `import fs` itself to use `fs`, even if
  another file imports it. This is the one breaking change and
  the reason for the major bump; the error message names the
  missing `import` line.
- **Compiler bug fixes found by self-hosting**, each with a
  regression test: record literals whose field values are field
  accesses were miscompiled by the Born code generator;
  comparison results passed as the first two arguments could be
  corrupted (`setcc` byte-register encoding, both compilers);
  scaled-index addressing with certain registers (`rbp`/`r13`
  base, `rsp`/`r12` index) encoded wrongly in both assemblers;
  induction-variable strength reduction hoisted expressions
  using locals declared inside the loop (both optimizers);
  `WinHttpSetTimeouts` was classified into the wrong DLL by the
  C++ compiler (now `winhttp.dll`, as in the Born compiler).
- **Speed, stated plainly.** The Born compiler compiles about as
  fast as the C++ one (whole-compiler compile 443.56 ms vs
  434.35 ms median; small programs slightly faster). Generated
  code matches on fib (1.01x) and list (1.06x) but loop-sum code
  is 2.45x slower because the Born code generator does not yet
  do accumulator reassociation; see LIMITATIONS.md for the full
  gap list. Correctness is unaffected: 154/154 tests with each
  compiler, 1,200 fuzz cases clean against the Born compiler.
- Migration from 1.5.0: add any missing per-file `import` lines
  (the compiler error tells you which). Nothing else changes.

## 1.5.0 — recursion and all-workload speed

General compiler optimizations only; no benchmark special-casing,
no semantic changes. Same-session interleaved A/B against Born
1.4.0 and `gcc/g++ -O2` (larger workloads, since the build VM
quantizes short runs into ~16 ms slices; see
`benchmarks/RESULTS.md`):

- **Accumulator transform.** A pure `int` function returning
  `f(a) + e` or `f(a) * e` is rewritten through a helper carrying
  an accumulator, so one recursive branch becomes a loop. Integer
  `+`/`*` regrouping is exact under wrap arithmetic. Impure
  functions (globals, try/fail, IO) are never transformed.
- **Self tail calls iterate in place** (parameter locals reload,
  jump to body top; frame stays), and general tail calls accept
  any argument count. **Shrink-wrapped base cases**: a leading
  `if p < imm ret <simple>` is tested in argument registers
  before any frame setup.
- **Loop unrolling by 4** (peel-remainder) for small for-range
  and for-list bodies, **induction-variable strength reduction**
  (`i*31+j` becomes one incrementing register), and
  **accumulator reassociation** (`acc += inv + k*i` collapses
  over a group of 4).
- **Div/mod by constant**: magic constants hoisted into registers
  across call-free loops (and across inlined `push`), unsigned
  magic when the operand is a proven-nonnegative loop variable,
  `(x % 2^k) == 0` as a low-bits test, leaner sign correction.
- **Inline `push` fast path** plus **arena-extend list growth**
  (a list grown by pushes extends its arena block in place
  instead of copying on every doubling; halves arena use and
  removes the large-list out-of-memory failure), for-list length/elements hoisting, loop-depth-weighted
  register allocation, parameter-weighted allocation, constant
  reassociation in folding, `*3/*5/*9` as single `lea`, comparison
  materialization with `setcc`, conditional expressions evaluated
  straight into the assignment target register.
- Results (large workloads): nested loops 218.6 -> 151.8 ms
  (C 162.9, beats C/C++), loop sum 400M 220.4 -> 86.5 ms
  (C 218.8), fib(34) 27.0 -> 20.8 ms (C 13.7, still about 1.5x),
  call-heavy 191.0 -> 148.5 ms (C 151.5, beats C/C++), list
  push/sum 8M 118.7 -> 59.2 ms (C 108.5, about 0.55x).
  String/record/startup/compile already beat C and still do.
  Recursive fib is the only workload still behind C.
- Rejected on measurement: accumulator transform alone or before
  expansion (slower), recursive expansion depth 4-5 (no gain),
  expanding accumulator helpers further (no gain).
- 148/148 tests (5 new: accumulator/mutual recursion, side-effect
  order, try inside recursion, unroll edges, clean stack
  overflow). Safety behavior from 1.3.1 unchanged.

## 1.4.0 — complete for self-host

Everything Born lacked to write its own compiler in Born, added
cleanly; no recursion-speed or self-host rewrite work in this
release (Xay's order: complete, then recursion speed, then
self-host).

- **`map str T` hash map.** `var m map str int = map()`, `m[key]`
  read (missing key is a catchable runtime error) and write,
  `m[key] += v`, `has(m, key)`, `erase(m, key)`, `keys(m)`,
  `len(m)`, and `for k in m` in deterministic insertion order.
  100k inserts + 100k lookups run in about 43 ms on the build VM.
- **`import os`.** `os.args()` (arguments after the program name),
  `os.env(name)`, `os.exit(code)`, `os.err(text)` (stderr),
  `os.name()`, `os.cwd()`.
- **`import bit`.** `bit.and/or/xor/not/shl/shr/ushr` on `int`;
  functions, not operators, so logical `and/or/not` keep one
  meaning. Shift counts outside 0..63 are a catchable error;
  `shr` is arithmetic, `ushr` logical.
- **Byte-exact file IO.** `fs.readBytes`/`writeBytes`/`appendBytes`
  move `list int` bytes (0..255, validated) exactly, NUL bytes
  included, plus `fs.size`, `fs.isDir`, `fs.mkdir`, and path tools
  `fs.join`/`dirname`/`basename`.
- **`sort(list)`** built in: stable, in place, for `list int`,
  `list float` (NaN last), `list str`, and `list bool`.
- **String tools.** `str.byte`, `str.char`, `str.slice` (clamped),
  `str.indexOf`, `str.repeat`. For building large text, push parts
  into a `list str` and `str.join` once (linear); repeated `+=`
  concatenation copies each time.
- **Proof:** `examples/selfhost-ready.born` uses args, a map symbol
  table, bit packing, and byte IO together. 143/143 tests
  (103 program cases, 36 compile-error cases, 4 tooling).

## 1.3.1 — safety audit and hardening

- **Remote-crash fix.** A hostile HTTP server could segfault a Born
  client with an oversized chunked-encoding size. Chunk sizes are
  now overflow-checked; malformed chunk framing, bad status lines,
  and short `Content-Length` bodies are catchable errors, and
  responses have an overall 30-second deadline.
- **URL and path validation.** URLs with control characters (CRLF
  request injection), NUL bytes, overflowing ports, or invalid
  hosts are rejected. `fs`/`net` paths containing NUL are rejected
  instead of silently truncating to a different file.
- **No more arithmetic crashes.** `INT64_MIN / -1` wraps instead of
  SIGFPE; float division by `-0.0` is division by zero; NaN
  comparisons are all false except `!=`; an inclusive range ending
  at `INT64_MAX` terminates; unbounded recursion ends with a clean
  `runtime error: stack overflow`. Windows programs now reserve an
  8 MiB stack, matching Linux recursion depth.
- **Compiler robustness.** Deeply nested or chained source, deep
  import chains, huge files, NUL bytes, directories/FIFOs as
  input, and out-of-memory during compilation all produce clean
  errors instead of crashes or hangs. A compile-time blowup in the
  optimizer (CSE on huge expressions) is capped. Write failures
  are reported (no silent success on a full disk); `born fmt`
  writes via a temp file and never corrupts a rejected file;
  `--json` always emits valid JSON, including for CLI errors; the
  compiler refuses to overwrite its own source file.
- **Library strictness.** `json.get*` validates the whole document
  (trailing garbage now fails, matching `json.valid`), long JSON
  keys are handled without a fixed buffer, `fs.read` on a
  directory is an error, `float("1e2147483647")` returns `inf`
  immediately instead of hanging, and every successful library
  call clears `lastError()`. DNS responses are validated
  (randomized transaction ID, source and ID checked).
- **Docs made truthful.** README/Tutorial no longer claim a
  running CI or a published release zip: the workflow is prepared
  in the zip pending addition to the repository, and there is no
  GitHub Release yet (build from source or use a maintainer zip
  with SHA-256 checksums). New `SECURITY.md`. Test runner builds
  for the host OS, so it runs natively on Windows. New bounded
  fuzz harness: `python3 tools/fuzz.py`.
- 135/135 tests (97 program cases, 34 compile-error cases,
  4 tooling), plus 1,200 fuzz cases with no crashes, hangs,
  corruption, or invalid JSON. No speed regression (see
  LIMITATIONS.md).

## 1.3.0 — completeness pack

- **Multi-file programs.** `import "helper.born"` shares functions,
  types, and constants across files. Only the main file has `start`.
  Missing, circular, and duplicate definitions are compile errors
  naming the files. Single-file programs work unchanged.
- **Explicit error handling.** `try ... else err ... end` handles
  failures (library calls, division by zero, index out of bounds);
  `fail "message"` raises one; `lastError()` reports the most recent
  library failure. Outside `try`, library calls keep their 1.2
  sentinel returns (`""`, `false`, `0`) — no breaking change.
- **HTTPS in `net`.** Real TLS with certificate verification always
  on: WinHTTP on Windows, system OpenSSL (`libssl.so.3`, dynamically
  linked) on Linux. HTTP keeps working. Programs that do not use
  `net` still have no library dependencies.
- **String tools.** New `str` module: `split`, `join`, `trim`,
  `contains`, `replace`, `upper`, `lower`, `startsWith`,
  `endsWith`. Byte-string semantics.
- **Tooling in one binary.** `born fmt` canonical formatter
  (idempotent, `--check` mode) and `--json` machine-readable
  diagnostics for `build`/`check`/`fmt`.
- **Docs and project health.** `TUTORIAL.md`, reorganized README,
  `CONTRIBUTING.md`, this changelog, a prepared GitHub Actions
  workflow (in the release zip; not yet added to the GitHub
  repository), runtime-blob consistency check
  (`tools/check_runtime.py`), historical labels on the design-plan
  documents. (External audit items folded in; the compiler is not
  split into modules in this release.)
- **Tests.** 125 tests (89 program cases, 32 compile-error cases,
  4 tooling tests), including local HTTPS with trusted and
  untrusted certificates, optimizer/semantics regression cases,
  overflow, and nested scopes.
- **Speed.** No regression: same-session A/B against 1.2.0 is
  identical within noise (fib, loop, calls, nested); compile time
  about the same. Small programs grew from about 8.4 KB to about
  8.7 KB for the error-handling runtime.

## 1.2.0 — second speed pass

- Fair benchmarks (size from stdin): fair loop 1.00x C, list 1.00x,
  call-heavy 1.30x, string 0.70x, record 0.50x, startup 0.97x.
- Tail-call optimization, multi-statement inlining, bounded
  recursive expansion, CSE, copy propagation, dead stores,
  div/mod by constant without `idiv`, register allocation by use,
  for-list length hoisting, split runtime.
- Executables about 77 KB → about 8.4 KB small / 16.8 KB with stdin.
- Compile 4.33 ms vs C 114 ms / C++ 165 ms.
- 94/94 tests, Windows verified under Wine.
- Honest gap: recursive fib still about 2x slower than C.

## 1.1.0 — first speed pass

- Constant folding, inlining, lean call frames, register-direct
  arguments, immediate operands, loop rotation, dead-function
  elimination.
- 86/86 tests. fib same-session 12.6 ms → 7.54 ms (about 1.67x).
- Compile 3.92 ms vs C 114 ms / C++ 165 ms.

## 1.0.0 — full language

- Own syntax: `start/end`, `fun/var/fix`, `if/for/while`, `out/ask`,
  lists, `type` records, `import fs/net/json/math/time`.
- Compiler direct to native x86-64 machine code, Windows `.exe`
  primary, Linux supported, same semantics.
- Spec, examples, tests, benchmarks, MIT license.
- Open source: github.com/nardjay/born-language.
