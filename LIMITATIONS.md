# Born — Limitations

This document states Born's known limits plainly. Born is a serious,
full language with a deliberately focused scope; the limits below are
design decisions and current boundaries, recorded so users can rely on
exactly what Born does and does not do.

## Platform

- **Native x86-64 and ARM64.** The compiler emits native x86-64
  machine code for Windows/Linux and, since 3.1.0, ARM64 machine
  code for Android (below). 32-bit x86 and macOS are not
  supported. Since 2.7.0 there is also a WebAssembly target
  (below), which runs wherever a browser or Node runs.
- **Windows, Linux, Android, and WebAssembly targets.** `born
  build` targets the compiler's host OS by default; `--target
  windows|linux|wasm|android|android-console` selects explicitly.
  Windows, Linux, and Android have the same language semantics
  with the Android gaps stated below; wasm is the console core.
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
  283 tests passed, 0 failed, 1 skipped with each in 3.3.0
  (the UDP loopback case, probe-skipped because this sandbox
  blocks UDP; 284 tests total), 2027-01-02, including
  LSP protocol sessions under both compilers,
a GUI case run both headless and against an Xvfb display, thread
mutex/channel/GC-stress cases, and an HTTP server self-test. The Born
  compiler is also fuzz-tested (`tools/fuzz.py`, 600 cases
  clean per compiler in 3.2.0): malformed source must produce a clean error, never a
  crash or hang.
- **Fixed load address for Windows programs.** Born's PE output has no
  relocation section, so Windows loads it at its preferred image base
  (`0x140000000`). This is normal for a standalone executable; it only
  matters if that address range is already taken in the process, which
  cannot happen for the main executable image.

## Android target (since 3.1.0), stated plainly

- **What you get.** `born build main.born --target android`
  produces a signed APK (ARM64, minSdk 24, targetSdk 34) with
  no Android SDK, Gradle, or Kotlin needed at build time: the
  Born-written compiler emits the ARM64 `.so`, a binary
  `AndroidManifest.xml`, and JAR/v1 + APK Signing Block v2
  signatures itself (RSA-2048/SHA-256).
  `--target android-console` produces an ARM64 ELF for an
  Android shell (`/system/bin/linker64` interpreter).
- **The Java host shell, stated plainly.** The APK is not pure
  Born: it contains a minimal Java Activity shell,
  `com.born.BornActivity` (a `SurfaceView`, a hidden
  `EditText`, and a KB toggle button; `classes.dex` is about
  13,624 bytes, prebuilt and embedded in the compiler's APK
  builder), which hosts the Born ARM64 `libborn.so` over JNI
  (`nativeStart`/`nativeSurface`/`nativeTouch`/`nativeKey`/
  `nativeClose`). The Java is host glue only, like the
  JavaScript in the WebAssembly playground; the app code,
  runtime, GUI rendering, compiler, and APK builder/signing
  are Born. Maintainers regenerate the dex with
  `android-shell/regen.sh` (`javac` + `d8`); Born users never
  need Java or the SDK. Why: the first Android path was a
  pure-Born `NativeActivity` APK with no Java, and it crashed
  on the maintainer's OPPO A18 even as a minimal diagnostic
  build. The root cause was not isolated (no emulator or
  logcat on the build VM), so the Java shell is the default
  and the NativeActivity packaging is kept only as a builder
  option (`apkBuildEx(..., javaShell=false)`).
- **Signing key.** Generated once and kept at
  `~/.born/android.key.pem` (or `$BORN_ANDROID_KEY`) so rebuilds
  keep the same signer and update in place. It is a self-signed
  development key, not a Play Store upload key. On Linux/Android
  the key material comes from `/dev/urandom`; on Windows the
  current fallback is time-seeded and weaker — generate the key
  on Linux/Android and copy it over if that matters to you.
  Deleting the key file makes the next build a different signer
  (uninstall the old app first).
- **What runs.** The full core language, GC, `try`/`fail`,
  `fs`/`os` (in the app's internal storage; the process starts
  there), `json`, `math`, `time`, `str` (including Unicode code
  points), `bit`, `gc`, threads, plain-HTTP `net` client and
  `server`, and the `gui` module mapped to a software-rendered
  `ANativeWindow` surface (dark theme, embedded bitmap font,
  touch as mouse press/move/release, hardware keys, and the
  soft keyboard through the Java shell — see GUI limits
  below). The Android heap is 128 MiB (1 GiB elsewhere since 3.3.0).
  Console
  output inside an APK is mirrored to logcat (tag `Born`);
  `ask` reads EOF there. `os.name()` returns `"android"`.
- **HTTPS does not work on Android yet.** There is no
  app-accessible `libssl` on Android, and Born does not bundle
  its own TLS stack, so `https://` client requests and
  `server.listenTls` fail cleanly with a clear error on this
  target instead of silently downgrading to plaintext. Plain
  HTTP and raw sockets work. The APK requests the `INTERNET` and `POST_NOTIFICATIONS`
  permissions.
- **GUI limits.** The soft keyboard is implemented through
  the Java shell: the KB button toggles the IME, and
  characters and backspace are forwarded to GUI text inputs;
  touch and hardware keys are forwarded too. The keyboard is
  device-tested on an OPPO A18 (see Verification below); the
  3.2.0 notify/audio queue is not yet device-verified.
  Text renders with an embedded 8x16 bitmap font
  (ASCII; other code points draw as `?`). One window, no
  Android views, no background service: a
  `server` in an APK is subject to normal Android background
  freezing/Doze. `os.run`/`os.capture` are degraded by Android's
  W^X policy and generally cannot exec helper programs.
- **Verification, honestly.** The ARM64 console target is tested
  under `qemu-aarch64` against the program test cases (see
  CHANGELOG 3.1.0 for the count). Stage 2 == stage 3 is
  byte-identical; `apksigner` v2 verifies the diagnostic and
  Born Notes APKs; `aapt2` badging reports `com.born.diag` and
  `com.born.bornnotes`; `dexdump` shows `BornActivity` with its
  five native methods; and the `.so` exports the five JNI entry
  points plus the legacy `onCreate`. Physical-device proof:
  Born Notes was installed and opened on the maintainer's OPPO
  A18; the UI works and the soft keyboard works, with no crash.
  Other Android devices are not yet tested.
  The C++ bootstrap compiler cannot build the Android target
  (it says so plainly); the shipped Born-written compiler does.
  ARM64 code is larger and less optimized than x86-64 code
  (stack-slot values, no register allocation yet), so Android
  binaries are bigger and slower than the same program on
  x86-64; no Android benchmark numbers are claimed.

## WebAssembly target (since 2.7.0), stated plainly

- **Console core only.** `--target wasm` supports the full core
  language plus `fs`, `os`, `json`, `math`, `time`, `str`, `bit`,
  `gc`, and `crypto`/`db`/`regex`/`zip`/`csv`/`game`, with the
  same garbage collector and `try`/`fail`
  semantics as native. `net`, `gui`, `thread`, `server`, `audio`, `notify`, and `ffi` are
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
- **Sizes.** A hello-world module is 55,885 bytes (the split
  runtime still links only what a program uses, but a wasm module
  carries more runtime than a 25-34 KB native program). The
  compiler itself as `born.wasm` is 12,370,636 bytes in 3.3.0; the
  playground downloads it lazily on first Run and compiles a hello
  program in about 272 ms (browser/Node measurement).
- **Memory.** Linear memory starts at 128 MiB and grows to at
  most 1104 MiB: runtime/user data, a 16 MiB shadow stack, an
  arena, and the same 1 GiB GC heap cap as native (3.3.0). Live data beyond the
  heap is the same catchable `out of memory` error.
- **Recursion depth is host-limited.** Each Born call is also a
  host call, so very deep recursion can exhaust the browser/Node
  stack before Born's own checks; the glue maps that to the clean
  `runtime error: stack overflow`, exit code 1. Measured in
  3.3.0: 139 of 139 applicable program cases pass on wasm under
  Node with `--stack-size=4096`, and 34 cases importing
  `net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`/`socket`
  or using `os.run`/`os.capture` are skipped.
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
- **Linux dependency:** a Linux program that uses `net` or
  `server.listenTls` dynamically links `libssl.so.3` (present on
  most Linux systems) and `libc.so.6`; programs that use `thread`
  link `libc.so.6` (real pthreads). If a needed library is
  missing, the program does not start (loader error). Plain HTTP
  server programs do not link OpenSSL, and programs that use none
  of `net`/`gui`/`thread`/`listenTls` have no library
  dependencies. Windows programs use only operating-system DLLs
  (`kernel32.dll`, `ws2_32.dll`, `winhttp.dll`, and SChannel for
  the HTTPS server).
- `net` was verified against local HTTP and HTTPS servers on both
  targets (Linux directly, Windows under Wine), including POST echo,
  connection failure, and untrusted-certificate rejection. External
  internet fetches were not tested from the build VM because that VM
  blocks direct outbound TCP/UDP, so a real public HTTPS endpoint
  has not been proven from this environment; the TLS code path is
  the same one the local tests use. IPv6 literals and AAAA/A
  fallback shipped in 2.10.0 (zone ids are rejected); no proxy
  support (direct connections) and no cookie jar
  (send `Cookie` with `net.getH`/`net.postH` and read
  `Set-Cookie` with `net.header` manually). Custom headers,
  bounded redirect following (max 5, https-to-http downgrade
  refused), and `net.status()`/`net.header()` shipped in 2.1.0.

## Memory

- **Garbage-collected heap (since 2.4.0).** Strings, lists, maps,
  and records live on a 1 GiB heap since 3.3.0 (512 MiB before;
  128 MiB on Android)
  managed by a conservative,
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
  split across blocks. The heap cap (1 GiB, 128 MiB on
  Android) is hard — live data
  beyond it is an out-of-memory error, and there is no option to
  raise it. Allocation carries a 16-byte header per block, so a
  million small live records cost about twice their field bytes.
  In exchange, garbage churn is bounded: the reference stress
  program (42M allocations, about 82 KB live) holds heap flat at
  about 8.5 MiB and 8.1 MiB RSS, where the pre-2.4 arena died
  out-of-memory at 512 MiB RSS on the same program.

## Language boundaries

- **At most 8 parameters** per function.
- **Strings are byte strings, with UTF-8 code-point tools.**
  `len(s)` counts bytes and `s[i]` returns the byte at position
  `i` as a 1-character string. Since 2.11.0 `str.charLen`,
  `str.charAt`, `str.codePointAt`, `str.charSlice`, `str.chars`,
  `str.reverse`, and `str.indexOfChar` count Unicode code points
  in UTF-8 text, `str.validUtf8` tests validity, and
  `str.upper`/`str.lower` map ASCII and Latin-1 letters. The
  limits that remain: a character is a code point, not a grapheme
  cluster (combining marks, flags, and ZWJ emoji sequences count
  as several characters, and `str.reverse` moves combining marks
  away from their base letter); there is no normalization, no
  locale or full Unicode case mapping (ß stays ß, Greek and
  other scripts do not change case), and no collation — string
  comparison is byte order. The `char*` tools reject invalid
  UTF-8 with a catchable error instead of replacing it.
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
- **Packages are git/path, named by a registry index.**
  `born add/install` resolves dependencies from git URLs
  (tag/branch/rev, optional monorepo `subdir`) or local paths
  into a cache, with a `born.lock` of commits and SHA-256 file
  hashes verified on build. Since 2.14.0 `born add <name>` and
  `born search` resolve through a single JSON registry index
  (default: `registry/index.json` in the Born repository over
  HTTPS; `[registry] url` or `$BORN_REGISTRY` selects another),
  then write an ordinary git dependency — there is no registry
  server, account, or upload API, publishing is a pull request
  to the index, and the seed index lists only the two example
  packages until real entries land. There is no version solver
  beyond picking the highest listed version (or an exact
  `@version`) and flat resolution (conflicting sources for one
  name are an error), no yank/deprecate mechanism, and fetching
  needs the system `git` plus `curl` or `wget` for an HTTPS
  index. Installing never runs package code. Package imports do
  not resolve in the browser playground (no file system);
  namespaces do.
- **No classes or OOP, no English-sentence syntax.** These are
  stated non-goals. Structured data is expressed with `type`
  records and functions.

## GUI (since 2.5.0), stated plainly

- **One window.** `import gui` opens one dark window with label,
  button, text input, checkbox, list, image, and canvas widgets
  (SPEC section 10.10), positioned in absolute pixels or auto-placed
  by row/col layout containers (2.13.0), plus a custom-drawn menu
  bar. There are no dialogs, no multiple windows, no scrolling
  containers, and one built-in font size. At most 256 widgets
  (containers, menus, items, and timers count) and 64 loaded
  images. Layout is one-dimensional (row or column, padding + gap,
  auto-size, nesting); there is no grid, flex grow/shrink, or
  alignment beyond top-left.
- **Poll events, no callbacks.** Born has no closures, so
  `gui.poll()` waits for the next event and the program checks
  `gui.clicked(id)` / `gui.changed(id)` / `gui.menuClicked(id)` /
  `gui.timerFired(id)` / `gui.key()`. Timers (2.13.0) wake `poll()`
  for animation; missed firings coalesce into one, so a slow frame
  does not cause a catch-up burst. Nothing repaints except when
  the program calls `gui.redraw()` or an event redraws.
- **Images are BMP/PNG only, decoded in Born.** The supported
  subsets and limits are stated in SPEC section 10.10 (no JPEG/GIF/
  WebP, no PNG color-profile or gamma handling — pixels are taken
  as-is, 16-bit samples keep the high byte). Scaling is
  nearest-neighbor, and alpha blends against the window background,
  not against widgets underneath. Canvas drawing is CPU pixels
  (rect/circle/line/text, 1 px lines, no anti-aliasing); it is
  enough for a 2D game, not a GPU renderer.
- **Platform rendering.** Windows draws with native Win32
  (`user32`/`gdi32`, Segoe UI) and GUI programs are GUI-subsystem
  executables with no console, so `out` has nowhere to go. Linux
  draws with X11 core fonts via `libX11.so.6` (linked only by GUI
  programs; console programs stay static) and assumes a TrueColor
  visual, the norm on current X servers. No Wayland-native path;
  XWayland works through X11. Android software-renders on
  `ANativeWindow` inside the Java host shell (touch as mouse,
  hardware keys and soft keyboard forwarded; ASCII bitmap font;
  not yet device-verified — see the Android section above).
- **Text input is printable ASCII in v1.** UTF-8 text passed to
  labels and buttons renders as the platform font allows, but
  typing multi-byte characters does not work yet. Strings remain
  byte strings everywhere.
- **Verification:** Linux rendering and synthetic events under
  Xvfb, Windows rendering and synthetic events under Wine. A
  physical Windows PC run, a real Linux desktop run, and a
  physical Android device run are still to do.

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
- **The server is HTTP/1.1, plain or TLS.** `server.listenTls`
  (2.10.0) serves HTTPS with one PEM certificate chain per
  listener: no HTTP/2 (ALPN `http/1.1` only), no SNI-based
  multi-certificate hosting, no client certificates (mTLS), no
  encrypted private keys, and no hot reload — restart to pick up
  a renewed certificate. Listeners bind all interfaces,
  dual-stack IPv6+IPv4 (`listen6`/`listenTls6` are IPv6 only),
  so a Born server is reachable from the network, not just
  localhost. Limits: 16 KiB header block, 128 headers, 1 MiB
  body, 10-second receive/send timeouts, 30-second request
  deadline, 10-second TLS handshake deadline. One client must be
  used from one thread at a time, and closing a listener from
  another thread does not reliably wake a blocked
  `server.accept`. On Windows, TLS renegotiation closes the
  connection, and an RSA key is held in a Windows-protected key
  container in the user profile for the server's lifetime.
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
interleaved whole-process runs, 2027-01-02, for the 3.0.0 native
build; full method and tables in `benchmarks/RESULTS.md`. Wasm
performance is not benchmarked against C/C++ — the playground
compile time above is the stated figure). Fair workloads read their size from
stdin, so no compiler can pre-compute the answer, and outputs are
verified before timing:

| Workload | Born 3.0.0 (measured) | C (`gcc -O2`) | C++ (`g++ -O2`) | Born/C |
|---|---:|---:|---:|---:|
| fib(32), n from stdin | 1.53 ms | 7.66 ms | 7.75 ms | 0.20x |
| loop sum 50M, n from stdin | 16.05 ms | 32.12 ms | 32.24 ms | 0.50x |
| nested loops 3000x3000 | 15.86 ms | 15.86 ms | 15.99 ms | 1.00x |
| call-heavy 20M calls | 164.70 ms | 164.75 ms | 164.83 ms | 1.00x |
| list push/sum 2M | 16.22 ms | 32.31 ms | 32.40 ms | 0.50x |
| string building 8000 concats | 32.25 ms | 164.63 ms | 164.97 ms | 0.20x |
| record access 1M | 64.75 ms | 64.57 ms | 64.59 ms | 1.00x |
| empty program startup | 1.39 ms | 1.45 ms | 1.49 ms | 0.96x |
| compile the fib program | 8.07 ms | 114.58 ms | 164.82 ms | 0.07x |

- The build VM quantizes short runs into roughly 16 ms slices, so
  medians cluster and the last digits are noise; the nested-loop
  and record rows above are slice-bound for both languages.
  Whole-process startup is included in every number.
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
- Call-heavy and record access are at parity with C/C++ in this
  suite (1.00x), not ahead. The constant-size loop10m row in
  `benchmarks/RESULTS.md` favors C/C++ (Born 3.54 ms vs C
  1.49 ms, 2.37x) because gcc/g++ constant-fold the sum at
  compile time; that row is not a fair loop-throughput
  comparison.
- Compiling the fib program is about 14x faster than gcc in the
  3.0.0 suite above (8.07 vs 114.58 ms, C++ bootstrap). Median
  compile of the fib program is 22.37 ms with the Born compiler
  vs 7.43 ms with the C++ bootstrap — about 0.20x gcc — slower
  than the bootstrap because the embedded runtime tables the
  Born compiler hex-decodes on every build grew with the
  gui/thread/server/wasm data. The self-hosted compiler compiles
  the whole compiler in about 2.34 s.
- Born executables include only the runtime parts they use: about
  25.7 KB for an empty program and about 29.8 KB for the
  fib/loop/list benchmark programs (33.9 KB for record, which
  carries the inline allocation fast path), against about 16 KB
  for the C/C++ benchmark programs. The collector is most of that
  growth over 2.3.0's roughly 9-13 KB.

## Self-hosted compiler, stated plainly

- The Born compiler (`src-born/`), the Born runtime
  (`runtime-born/`, since 2.2.0), and the C++ bootstrap compiler
  accept the same language and pass the same 284 tests, and the
  Born compiler compiles itself to a byte-identical fixed point
  (stage 2 == stage 3). Their generated code matches within
  measurement noise on the benchmarks, and for
  `benchmarks/fib-input.born` the two compilers emit a
  byte-identical executable. The Born compiler compiles more
  slowly than the C++ bootstrap (whole compiler about 2.34 s in
  3.0.0; fib program median 22.37 ms vs 7.43 ms, still about
  0.20x `gcc -O2`). One known cross-compiler difference: the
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

## Editor support (born lsp, since 2.9.0), stated plainly

- Diagnostics are the checker's first error only (the checker
  stops there), published on the file the error belongs to. A
  file with no `start` block is checked as a module, so a main
  file missing its `start` is not flagged in the editor, though
  `born check` on it as a program still reports the missing
  start block.
- Completion, hover, definition, and symbols are lexical scans,
  not full type inference: an inferred local type comes from the
  declaration text, and a name shadowed in a nested block may
  resolve to the outer declaration. No rename, references,
  signature help, or semantic tokens yet.
- Package imports resolve offline; run `born install` first or
  the diagnostic says the package is unknown. The server never
  uses the network.
- The C++ bootstrap has no server of its own: it delegates to a
  Born-built compiler (`$BORN_LSP_COMPILER`, else `born-born2` /
  `born-born` beside it) or exits 2 with build instructions.
- The VS Code extension is not on the Marketplace yet; install
  by copying `editors/vscode/` into the extensions folder.


## Debugger (born debug, since 2.12.0), stated plainly

- The prompt runs inside the program process and shares its
  stdin/stdout: a program using `ask` shares input with the
  prompt, and prompt output interleaves with program output.
  There is no separate debugger process, no attaching to a
  running program, and no restart (`run` is continue). End of
  input at the prompt detaches and runs to completion.
- Variables are snapshots by value, taken before every
  statement: you cannot assign to a variable from the prompt,
  and `print` does not call program functions. Snapshots cap
  strings at 4096 bytes, lists/maps at 64 entries, and nesting
  at depth 8 (with a note when a value was cut).
- An uncaught `fail` or checked runtime error on the main
  thread stops in the debugger; stack overflow and
  out-of-memory do not (no prompt can run then), and a worker
  thread's error is rethrown by `thread.join` as usual instead
  of stopping. With threads there is one prompt: other threads
  pause at their next statement while one is stopped, and
  stepping mode is global, so a step can stop in another
  thread.
- Debug builds skip the optimizer and build a snapshot before
  every statement, so they are larger and slower than release
  builds (hello: 117,816 bytes debug vs 25,400 release).
  `--debug` is native-only, not wasm. The `.bdbg` debug info
  is Born's own JSON format, not DWARF/PDB; `gdb`/`lldb` do
  not read it, and there is no DAP server for editors yet.
- Very large programs can exceed the compiler's 1 GiB heap
  in a debug build: the Born compiler itself (about 35,000
  lines including generated data tables) does not debug-build
  today, while a generated 2,000-function program does in
  about two seconds. Release builds are unaffected.
- The C++ bootstrap has no debugger of its own: it delegates
  `born debug` and `build --debug` to a Born-built compiler
  (`$BORN_COMPILER`, else `$BORN_LSP_COMPILER`, else
  `born-born2` / `born-born` beside it) or exits 2 with build
  instructions. Through either entry point the debug
  executable and `.bdbg` are byte-identical.

## Library pack and FFI (since 3.2.0), stated plainly

- **`crypto` is hashing/encoding, not encryption.** No cipher,
  no password hashing. `randomBytes` needs an OS CSPRNG and
  fails clearly on WebAssembly.
- **`db` is for app data, not huge datasets.** Whole database in
  memory, `put` rewrites the file (O(file size)), handles are
  not thread-safe, opening the same file twice is last-writer
  wins, and the WebAssembly rename is copy+remove, not atomic.
- **`regex` is byte-based with no captures.** UTF-8 matches
  byte-wise; replacement is literal (no `$1`); a step budget
  makes catastrophic patterns fail instead of hanging.
- **`zip` has no zip64, encryption, or multi-disk support.**
  Unknown methods are rejected; unsafe entry names are rejected
  on write and read.
- **`audio`/`notify` are honest partials.** Linux needs
  `aplay`/`paplay`/`notify-send` installed; Windows notify is
  unavailable (`false`); Android APK delivery is queued
  asynchronously through the Java shell and is not yet
  device-verified; android-console returns `false`; both are
  compile errors on WebAssembly.
- **`ffi` is unsafe.** Native code runs with full privileges;
  wrong signatures/pointers or use after close can crash or
  corrupt the process. Max 8 arguments, no variadic C
  functions, no struct-by-value, no callbacks, no mixed
  int+double argument lists. Android APK loading is limited by
  the linker namespace and W^X rules. Compile error on
  WebAssembly.

## Sockets, streams, exact numbers, URL imports (since 3.3.0), stated plainly

- **`socket` is raw TCP/UDP, no TLS.** Use `net`/`server` for
  HTTPS. One socket id is not thread-safe (accept in one thread,
  handle accepted sockets in others). Timeouts default to 30 s;
  `setTimeout(id, 0)` waits forever, including in `accept`.
  UDP `sendTo` resolves the host on every call. Compile error
  on WebAssembly. In this project's own test sandbox UDP
  loopback is blocked by the environment (the suite probe-skips
  the UDP case there); TCP loopback is fully tested.
- **`stream` is buffered, not memory-mapped.** 64 KiB buffers;
  a writer's data reaches the file on flush/close/buffer-full,
  so a crash loses buffered output. One stream id is not
  thread-safe. `readLine` on a file with no newline loads that
  one line whole, however long it is.
- **`gc.pin` is unsafe like `ffi`.** The address is valid only
  while pinned; C writing out of bounds or after the last
  `gc.unpin` can corrupt the heap. Growing a pinned list may
  move its element array. Pinning keeps memory alive; it does
  not make raw access safe.
- **Direct URL imports pin through the package system.** The
  package name is the sanitized repo name and must match the
  fetched package's `born.toml` name. `born install` does not
  discover URL imports; build/check maintain their pins (and
  create `born.lock` beside the source when there is no
  `born.toml`). The LSP never fetches, so a not-yet-fetched URL
  import shows a diagnostic until `born build`/`born check`
  runs. Fetching needs the system `git` and network (or cache
  with `--offline`).
- **`big`/`dec` are exact, not fast.** Schoolbook digit
  arithmetic: fine for thousands of digits, not tuned for
  cryptography or millions of digits. `big.pow` refuses results
  over 1000000 digits. Values are strings; there is no big/dec
  literal syntax and no operator overloading.
- **Statistics are population statistics.** `math.variance` and
  `math.stddev` divide by n; there are no sample variants
  (multiply by `n / (n - 1)`). Inputs are expected finite; NaN
  propagates per normal float rules.
- **Grapheme clusters are a UAX #29 subset.** Combining marks,
  variation selectors, emoji modifiers/ZWJ sequences, flag
  pairs, Hangul jamo, main Indic spacing marks, keycaps, tags,
  and CR LF join correctly; rare scripts may split where full
  Unicode segmentation would join. No normalization or locale
  collation.
- **Heap is 1 GiB (128 MiB Android).** Grown in 3.3.0 because
  the compiler's own self-build outgrew 512 MiB with the larger
  runtime. Windows reserves the region and commits on demand,
  so small programs do not carry a 1 GiB commit charge; the
  cap is still hard and there is no option to raise it.

## Production readiness (3.3.0), stated plainly

Born is ready for its author's own tools and small production
programs: self-hosted compiler and runtime (zero C in the shipped
build path), 283 native tests passing under both compilers
(284 total; the UDP loopback case is probe-skipped in the
build sandbox, including 8 scripted debugger sessions, synthetic GUI event checks under Xvfb, and library interop tests) plus 139/139
applicable program cases on the WebAssembly target (with
`node --stack-size=4096`),
fuzz-clean, explicit error handling, HTTPS client and server
with verification, IPv6,
custom headers and bounded redirects, a garbage collector that
bounds long-running allocating programs, and generated code that
is at or ahead of C/C++ on every fair benchmark workload measured,
including recursive fib. It is not yet a full production ecosystem:
no physical Windows PC verification yet (releases are published
on GitHub Releases; CI runs on GitHub
Actions, Linux and Windows on every push, first green
2027-01-02), a 1 GiB heap cap with
stop-the-world pauses proportional to live data, byte strings
with code-point and grapheme-cluster Unicode tools,
networking with no proxy or cookie jar, a small GUI
(one window, no dialogs or multiple windows), a young package
registry (one JSON index, seed entries only, no ecosystem yet),
one maintainer (support window in STABILITY.md),
and no independent security audit. 3.3.0 adds raw sockets,
buffered streams, `gc.pin`, direct URL imports, exact
big/dec arithmetic, statistics, formatting, and grapheme
clusters, plus a generated standard-library reference
(docs/STDLIB.md, 276/276 functions with compile-checked
examples). The Android target (3.1.0)
is new: structurally verified and qemu-tested, with a minimal
Java host shell, device-tested on an OPPO A18 (UI and
keyboard working, no crash; see the Android section above). The wasm target (2.7.0) is the
console core only: virtual file system, host-limited recursion,
and no worker isolation in the playground yet.
