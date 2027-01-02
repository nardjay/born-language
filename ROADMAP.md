# Born roadmap

Direction from Xay (2027-01-01): Born must really be fast, not slow.
Order set by Xay: complete the language for self-hosting first, then
recursion speed, then self-hosting.

Status labels are used literally below: **Done** means shipped in a
release, **Committed** means Xay has approved it as direction, and
**Idea** means a candidate that has not been approved or scheduled.

## Done

### Born 1.0.0 — full language

- Own syntax: `start/end`, `fun/var/fix`, `if/for/while`, `out/ask`,
  list, `type`, `import fs/net/json/math/time`
- Compiler direct to native x86-64 machine code, Windows `.exe`
  primary, Linux supported, same semantics
- Spec, examples, tests, benchmarks, MIT license
- Open source: github.com/nardjay/born-language

### Born 1.1.0 — first speed pass

- Constant folding, inlining, lean call frames, register-direct
  arguments, immediate operands, loop rotation, dead-function
  elimination
- 86/86 tests. fib same-session 12.6 ms -> 7.54 ms (about 1.67x)
- Compile 3.92 ms vs C 114 ms / C++ 165 ms (30-42x faster)
- Still about 2.1x slower than C on fib(30). Not done with speed.

### Born 1.2.0 — second speed pass

Detail in `docs/archive/SPEED-PLAN.md` (historical design note).

- Fair benchmarks (size from stdin): fair loop 1.00x C, list 1.00x,
  call-heavy 1.30x, string 0.70x, record 0.50x, startup 0.97x
- Tail-call optimization, multi-statement inlining, bounded
  recursive expansion, CSE, copy propagation, dead stores,
  div/mod by constant, register allocation by use,
  for-list length hoisting, split runtime
- Same-session A/B vs 1.1.0: fib(32) 19.31 -> 11.05 ms,
  call-heavy 340 -> 198 ms, nested 34.96 -> 18.81 ms
- Executables 77 KB -> about 8.4 KB small / 16.8 KB with stdin
- Compile 4.33 ms vs C 114 ms / C++ 165 ms, still under 10 ms
- 94/94 tests, Windows verified under Wine
- Honest gap: recursive fib still about 2x slower than C; the
  1.0-1.3x fib target was not reached. Fair loop target reached.

### Born 1.3.0 — completeness pack

- Multi-file programs: `import "helper.born"` shares functions,
  types, and constants across files, with clear missing, circular,
  and duplicate-definition errors
- Explicit error handling: `try ... else err ... end`, `fail`, and
  `lastError()`, backward compatible outside `try`
- HTTPS in `net`: WinHTTP on Windows, system OpenSSL
  (`libssl.so.3`) on Linux, certificate verification always on
- String tools: new `str` module (split, join, trim, contains,
  replace, upper, lower, startsWith, endsWith)
- Tooling in one binary: `born fmt` and `--json` diagnostics
- `TUTORIAL.md`, reorganized README, `CHANGELOG.md`,
  `CONTRIBUTING.md`, a prepared GitHub Actions workflow (in the
  release zip, not yet added to the GitHub repository, so CI does
  not run on GitHub yet), runtime-blob consistency
  check, and historical labels on the design-plan documents
- 125/125 tests: 89 program cases, 32 compile-error cases, and
  4 formatter/JSON tooling tests
- Benchmarks re-run with no speed regression: fair loop and list
  remain 1.00x C, string 0.70x, record 0.50x, call-heavy 1.30x,
  recursive fib about 2.04x C, compile 3.89 ms
- Windows compiler and programs verified under Wine, including
  multi-file, formatter, JSON diagnostics, HTTP, and local HTTPS;
  physical Windows PC verification is still outstanding

### Born 1.3.1 — safety audit and hardening

- Own safety audit (compiler fuzzing with sanitizers, runtime
  edge-case testing, code review) plus external documentation
  audits; every reproduced issue fixed with regression tests
- Remote chunked-encoding segfault, URL CRLF/NUL/port injection,
  `INT64_MIN / -1` crash, NaN comparison, range-at-INT64_MAX hang,
  float-parse hang, JSON strictness, and compiler depth/CSE/write
  robustness fixed; stack overflow is a clean runtime error
- `SECURITY.md` added; README/Tutorial claims corrected (CI
  workflow prepared in the zip but not yet in the GitHub
  repository; no published GitHub Release yet); test runner runs
  natively on Windows; `tools/fuzz.py` fuzz harness
- 135/135 tests, 1,200 fuzz cases clean, no speed regression

### Born 1.4.0 — complete for self-host

- `map str T` hash map (insertion-ordered keys), `import os`
  (args/env/exit/stderr/cwd), `import bit` (and/or/xor/not/shifts),
  byte-exact `fs` IO plus size/isDir/mkdir/path tools, `sort(list)`,
  `str.byte/char/slice/indexOf/repeat`
- Proof program `examples/selfhost-ready.born`; 143/143 tests;
  map 100k insert+lookup about 43 ms; no speed regression
- This was the completeness step only: no recursion-speed work and
  no self-host rewrite yet, per Xay's order

### Born 1.5.0 — recursion and all-workload speed

- Accumulator transform, self-tail-call loops, shrink-wrapped
  base cases, loop unrolling, induction-variable strength
  reduction, accumulator reassociation, div/mod magic hoisting
  and unsigned magic, inline push fast path; all general, all
  measured same-session against 1.4.0 and gcc/g++ -O2
- Every fair workload except recursive fib now beats C/C++ on
  larger runs; fib improved from about 2x to about 1.5x C
  (honest remaining gap, see benchmarks/RESULTS.md)
- 148/148 tests; this was the recursion-speed step in Xay's
  order (complete, then recursion speed, then self-host)

### Born 2.0.0 — self-hosted

- The compiler is written in Born (`src-born/`); the C++ compiler
  is the bootstrap. Stage 2 == stage 3 byte-identical
  (2,162,008 bytes, SHA-256 `2f517bad...`); Windows stage binary
  verified under Wine, including compiling the whole compiler
  under Wine to a byte-identical result
- 154/154 tests with each compiler; 1,200 fuzz cases clean
  against the Born compiler; compile speed about equal to the
  C++ compiler (whole compiler 443.56 ms vs 434.35 ms median)
- `fs.chmod` added to both compilers; per-file module imports
  enforced by both (the one breaking change)
- Honest gaps: Born-generated loop code is 2.45x slower than
  C++-generated (no accumulator reassociation yet in the Born
  code generator); recursive fib is still about 1.5x C. See
  LIMITATIONS.md

### Born 2.1.0 — loop parity + production pack

- Born-generated code matches C++-generated within noise on
  every benchmark (loop gap closed); stage 2 == stage 3
  byte-identical
- `net` custom headers, bounded redirects (downgrade refused),
  `net.status()`/`net.header()`; Windows try-unwind and C++
  float-accumulator bugs fixed
- 166/166 tests with each compiler. Remaining production gaps:
  physical PC verification, CI/Release (maintainer steps),
  arena/no GC, byte strings, IPv4-only, fib about 1.3-1.5x C

### Born 2.2.0 — runtime in Born, zero C

- Runtime rewritten in Born (`runtime-born/`, about 5,200 lines);
  C runtime retired to `docs/archive/runtime-c-2.1.c` (not built)
- `import raw` runtime-only intrinsics + `born emit-runtime`;
  normal programs cannot import `raw`
- Both compilers emit byte-identical runtime chunks; shipped
  blobs generated by born-born; stage 2 == stage 3
- 168/168 tests with each compiler, HTTPS trusted/untrusted,
  1,200 fuzz cases clean, Wine-verified Windows self-compile
- Remaining production gaps unchanged: physical PC verification,
  CI/Release (maintainer steps), arena/no GC, byte strings,
  IPv4-only, fib about 1.3-2x C depending on workload size

### Born 2.3.0 — win the fib benchmark

- Full recursive expansion (every self-call site, up to four
  rounds, 512-node cap) plus lazy pure-call CSE within one
  statement execution, in both compilers; no benchmark
  special-casing and no cross-call memo table
- Recursive fib, the last fair workload behind C, is now ahead:
  fib(32) 0.20x C in the median-of-11 suite and 0.50-0.55 ms vs
  C 5.77-6.03 ms in dedicated median-of-15 runs; fib(34)
  0.63-0.64 ms vs C 13.54-13.60 ms. Every other fair workload is
  at or ahead of C/C++ in the same suite
- 169/169 tests with each compiler, 1,200 fuzz cases clean,
  stage 2 == stage 3 byte-identical, Wine-verified Windows build
- Remaining production gaps: physical PC verification, CI/Release
  (maintainer steps), arena/no GC, byte strings, IPv4-only

### Born 2.4.0 — garbage collection

- Conservative non-moving mark-sweep GC in the Born runtime
  replaces the never-freed 512 MiB arena: segregated free lists,
  splitting/coalescing, no-scan classification, interior-pointer
  resolution via block-start bitmap, cycles collected, iterative
  marking. `import gc` exposes collect/statistics; `raw.gcCollect`
  is the runtime-only intrinsic behind it
- Optimization pass so the collector does not hand back benchmark
  wins: inline record-allocation fast path in both compilers,
  exact-class pop + bounded bump in the allocator, deferred
  block-start bitmap, list/map/buffer growth extending in place,
  audited zero-fill removal, mark/sweep micro-optimizations.
  Record access stays ahead of C (about 48 vs 49 ms dedicated
  medians; about 1.6x the arena time), list push/sum is back at
  arena speed and about 0.5x C, string building is about 0.20x C
  in the suite; self-compile is about 1.3 s vs about 0.9 s arena
- 176/176 tests with each compiler (7 new GC tests), 1,200 fuzz
  cases clean against stage 2, stage 2 == stage 3 byte-identical,
  runtime chunks byte-identical between compilers. Stress: 42M
  allocations, about 82 KB live, heap flat at about 8.5 MiB,
  8.1 MiB RSS (arena: out-of-memory at 512 MiB RSS)
- Remaining production gaps: physical PC verification, CI/Release
  (maintainer steps), 512 MiB heap cap with stop-the-world pauses,
  byte strings, IPv4-only

### Born 2.5.0 — GUI window and widgets

- `import gui`: one dark window, label/button/input/checkbox/list
  widgets in absolute pixels, poll-event model (no closures in
  Born): `gui.poll()` + `gui.clicked(id)` / `gui.changed(id)`.
  Native Win32 on Windows (GUI-subsystem exe), X11 on Linux
  (`libX11.so.6` linked only by GUI programs; console programs
  stay static, split runtime preserved). Sample app in
  `examples/apps/gui-counter/` with screenshots
- Compiler groundwork in both compilers: 5-argument module calls,
  `raw.call` up to 16 arguments, generalized Linux dynamic
  linking, Windows stack parameters in platform-ABI entry (latent
  bug GUI exposed), PE GUI subsystem when `gui` is imported.
  GC trigger tightened to max(8 MiB, live bytes) so the larger
  compiler self-compiles inside the 512 MiB heap
- 179/179 tests with each compiler, 1,200 fuzz cases clean,
  stage 2 == stage 3 byte-identical, fair benchmarks at or ahead
  of C, Linux Xvfb + Windows Wine rendering/event verification
- Remaining production gaps: physical PC verification, CI/Release
  (maintainer steps), GUI v1 limits (one window, no layout/images,
  ASCII text input), byte strings, IPv4-only

### Born 2.6.0 — threads and HTTP server

- `import thread`: true OS threads (Linux `clone` + futex, fully
  static, no pthread; Windows `CreateThread` + `WaitOnAddress`),
  spawn/join with per-thread errors (uncaught worker failure is
  rethrown by `join`), mutexes, bounded int channels. The GC is
  stop-the-world: allocation serializes once threads exist, and a
  collection stops every thread (Linux signal handler copying
  ucontext registers and parking; Windows `SuspendThread` +
  `GetThreadContext`) and scans each stack and registers as roots.
  `gui` is enforced main-thread only; stdout/stdin are serialized;
  `net` response state is per-thread.
- `import server`: HTTP/1.1 server, keep-alive, chunked bodies,
  `Expect: 100-continue`, strict limits (16 KiB headers, 1 MiB
  body, 10 s timeouts, malformed answered 400). Plain HTTP only;
  HTTPS server not yet. Sample concurrent JSON API in
  `examples/apps/api-server/`, load-tested with 50 parallel
  clients.
- Compiler groundwork in both compilers: spawn checker special
  case (bare `fun(int) int` name), threading raw intrinsics
  (`cas`/`atomicAdd`/`callPtr`/`fence`/`pause`/`tid`/`cloneCall`/
  `winThreadEntry`), inline record allocation disabled for
  `import thread` programs, generated runtime data hex-encoded so
  the self-compile stays well inside the heap. Also fixed a latent
  Windows stack-alignment bug for platform calls with an odd
  argument count, exposed by Wine thread testing.
- 192/192 tests with each compiler, fuzz clean, stage 2 == stage 3
  byte-identical, single-thread benchmarks at or ahead of C/C++
  (no regression), Linux race-stress and server load runs, Windows
  thread/GC/server programs under Wine.
- Remaining production gaps: physical PC verification, CI/Release
  (maintainer steps), HTTPS server, shared-data races are the
  program's responsibility, byte strings, IPv4-only.


### Born 2.7.0 — WebAssembly target and playground

- `born build --target wasm` in both compilers, byte-identical
  `.wasm` + host `.html` output (one known exception: the
  compiler itself to wasm differs in 2 bytes from a pre-existing
  Born-lexer float-literal rounding difference). Born-written wasm runtime
  (`runtime-born/main-wasm.born`: core + fs/os + json +
  platform-wasm) with the GC, `try`/`fail`, and a shadow stack;
  JavaScript is host glue only (`env` imports: stdout/stdin,
  clock, math, in-memory virtual FS, args/env).
- The compiler itself compiled to wasm (`born.wasm`,
  4,513,128 bytes) powers the website playground: lazy download,
  compiles hello in the browser/Node in about 272 ms, presets,
  share-by-URL-hash, stdin box for `ask`. Hello-world module:
  54,711 bytes.
- Console core only on wasm: `net`/`gui`/`thread`/`server` are
  exact compile errors (`module 'net' is not supported on the
  wasm target`); `fs`/`os` are a virtual in-memory file system;
  sleep is a capped host busy-wait in the playground; recursion
  is host-stack limited; an infinite loop freezes the tab (no
  worker yet).
- 192/192 native tests under both compilers, fuzz 1,200 clean
  (seed 20270101); wasm 118/119 applicable
  program cases under Node (23 skipped as unsupported, 1
  deep-recursion case needs a larger Node host stack); stage 2
  == stage 3 byte-identical (3,238,944 bytes). Fib compile
  median 21.5 ms (Born) vs 8.6 ms (C++ bootstrap) vs about
  165 ms (C); self-compile about 1.93 s.

## Committed direction

- **Speed stays a priority.** Future work must not regress runtime
  speed, compile time, or executable size without an explicit,
  measured reason. As of 2.6.0 (the measured native build) every fair benchmark workload is at
  or ahead of C/C++ on the build VM; keep it that way.
- **Windows and Linux, x86-64 only for now.** No Mac and no Android
  until Xay changes that decision.
- **Clean and small.** New features must fit Born's own syntax and
  avoid bloat, duplicate ways to do the same thing, and Rust-copy
  design.
- **Production hardening.** Physical Windows PC verification
  and a published release (CI is done: GitHub Actions runs the
  Linux suite and Windows build/smoke on every push, first
  green run 2027-01-02), then only measured, clean
  additions. Self-hosting is done, in Xay's order: complete
  (1.4.0), recursion speed (1.5.0), then self-host (2.0.0),
  loop parity + production pack (2.1.0), runtime in Born (2.2.0),
  fib benchmark win (2.3.0), garbage collection (2.4.0),
  GUI window/widgets (2.5.0),
  threads + HTTP server (2.6.0),
  WebAssembly target + playground (2.7.0),
  namespaces + packages (2.8.0).

### Born 2.8.0 — namespaces and packages

- Namespaced imports (`import "mathx.born" as mathx`, `pub`
  exports, private by default) and package imports
  (`import "mathx"`); plain imports unchanged.
- `born.toml` manifest, git (tag/branch/rev) and path
  dependencies, `born init/add/install`, `born.lock` with commit
  + SHA-256 hashes verified on build, offline cache builds, no
  central registry, no code execution on install.
- `os.run` / `os.capture` (direct process execution, no shell).
- 206/206 native tests under both compilers, fuzz 1,200 clean,
  stage 2 == stage 3 byte-identical, namespaces in the
  playground compiler.
- CI added after 2.8.0: GitHub Actions (Linux + Windows) runs
  on every push; first green run 2027-01-02. Remaining
  production gaps: physical PC verification and a published
  GitHub Release (maintainer steps).

## Ideas, not committed

These are candidates only. They need Xay's approval and a design
that keeps Born clean before they become roadmap commitments:

- More real sample applications beyond examples and microbenchmarks
- Benchmark memory measurements and results from independent
  machines
- Splitting the single-file compiler into modules behind tests,
  as its own careful change rather than a cosmetic reorganization
- Additional platform support only if there is real user need and
  testing capacity

## Born 2.0 — self-hosting (done)

1. ~~Add only what Born still lacks to write a compiler in Born~~
   (done in 1.4.0)
2. ~~Rewrite the compiler in Born, piece by piece, tests green~~
   (done in 2.0.0, `src-born/`)
3. ~~C++ compiler builds Born compiler; Born compiler builds
   itself; outputs must match. That is the proof.~~ (done:
   stage 2 == stage 3 byte-identical)
4. C++ version stays as the bootstrap compiler in the repo

## Not for now (Xay, 2027-01-01)

- No Mac, no Android for now ("wag muna ang mac at android").
  Born stays Windows + Linux, x86-64 natively, plus the
  WebAssembly target (2.7.0) for the browser console core.
- Editor tools only if Xay asks later. (GUI shipped in 2.5.0
  after Xay approved it on 2027-01-02.)

## Rules all the way

- Correctness beats speed; a faster wrong program is a bug
- Honest benchmarks, published win or lose
- Easy to write stays: new features must keep Born clean
- Small and no bloat; remove useless parts instead of hiding them
- Every release: tests pass, Windows verified, GitHub pushed
