# Contributing to Born

Born is a small, serious language with a deliberately focused
scope. Contributions that keep it clean, fast, and honest are
welcome. This document covers building and testing the compiler
itself. To learn the language, start with [TUTORIAL.md](TUTORIAL.md).

## Prerequisites

- A C++17 compiler: g++ 11+ or clang 14+ on Linux; MinGW-w64 g++ or
  MSVC (Visual Studio 2022) on Windows.
- Python 3.9+ for the test runner and benchmarks.
- On Linux, `libssl.so.3` (OpenSSL 3) at run time for Born programs
  that use `net` (HTTPS) or `server.listenTls` (HTTPS server), and
  `libX11.so.6` for programs that use `gui`. Plain HTTP server
  programs do not link OpenSSL. Building the compiler does not
  need either.

No other dependencies. Born targets Windows and Linux (x86-64),
Android (ARM64, `--target android`, Born-written compiler only;
the C++ bootstrap cannot build it), plus WebAssembly
(`--target wasm`) — please do not add macOS work
without a roadmap decision first. Node is
only needed to run the wasm test harness
(`tools/run_wasm_tests.mjs`). Building an APK needs no Java,
Android SDK, Gradle, or Kotlin: the minimal Java host shell
ships as a prebuilt dex embedded in `src-born/apk.born`. Only
maintainers editing the shell need a JDK and the Android SDK
platform jar, to run `android-shell/regen.sh` (`javac` + `d8`;
see `android-shell/README.md`).

## Build

```sh
./build.sh                 # Linux: produces ./born
g++ -O2 -std=c++17 src/born.cpp -o born
```

```bat
build.bat                  :: Windows: MinGW g++ if present, else MSVC cl
```

Check:

```sh
./born --version           # Born 3.3.0
./born build examples/main.born -o main && ./main
# hello Xay / 45 / 55
```

That builds the C++ bootstrap compiler. Since 2.0.0 the Born
compiler itself is written in Born (`src-born/`); build and prove
it with the bootstrap:

```sh
./born build src-born/main.born -o born-born       # stage 1
./born-born build src-born/main.born -o born-born2    # stage 2
./born-born2 build src-born/main.born -o born-born3   # stage 3
cmp born-born2 born-born3                          # must be identical
python3 tests/run_tests.py --born ./born-born2     # suite vs Born compiler
```

The generated `src-born/runtime-data.born` stores the runtime
chunks as hex-encoded string chunks, decoded by the compiler at
startup for the selected target only. (Int-list literals for the
same data made the compiler binary about 18 MB and its
self-compile exceed the 512 MiB heap in 2.6.0 development; the
hex form keeps the self-hosted compiler about 3.2 MB including
the wasm backend and wasm runtime chunks since 2.7.0.) Never
hand-edit the generated file; regenerate it with
`tools/gen_runtime.py` as described below.

Stage 2 and stage 3 being byte-identical is the self-host proof:
the Born compiler compiles itself deterministically to a fixed
point. Any change to `src-born/` must keep that true and keep the
suite green under both compilers.

## Test

```sh
python3 tests/run_tests.py            # full suite
python3 tests/run_tests.py modules    # only tests matching a filter
python3 tests/run_tests.py --born /path/to/born
```

The suite compiles and runs program cases (`tests/cases/*.born`
with exact `.out`/`.stdin`/`.exit`/`.err` expectations), checks
compile-error cases (`tests/errors/`), and runs formatter/JSON
tooling tests. It builds for the host operating system (Linux
target on Linux, Windows target with `.exe` suffix on Windows),
so it runs natively on both. On Windows, build first with
`build.bat`, then run `python tests\run_tests.py`. It starts local HTTP (port 18791) and HTTPS (port
18793, test certificate in `tests/tls/`) servers itself; if a port
is busy with something else, those cases report `SKIP` visibly
instead of failing. On Windows the trusted-HTTPS case is skipped
unless the test CA is in the Windows store and
`BORN_TEST_HTTPS_TRUSTED=1` is set (WinHTTP does not read
`SSL_CERT_FILE`). Server integration tests
(`python3 tests/run_tests.py server`) compile
`tests/server/server-fixture.born` and drive the Born HTTPS/HTTP
servers with Python clients: verified TLS over IPv4/IPv6,
keep-alive and chunked parity, plain HTTP/garbage/slow-loris/
oversized hostile inputs, dual-stack and IPv6-only listeners, and
a 200-request concurrent HTTPS load burst. IPv6 cases report SKIP
when IPv6 loopback is unavailable.

New behavior needs a test: a case in `tests/cases/` (plus `.out`),
an error case in `tests/errors/` (plus `.err` substring), or a
tooling check in `run_tests.py`. Program cases also run on the
WebAssembly target:

```sh
node tools/run_wasm_tests.mjs              # cases vs ./born-born2
node tools/run_wasm_tests.mjs --born ./born
node tools/wasm-host.mjs program.wasm      # run one module
```

Cases importing `net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`/`socket`
are skipped there
(unsupported on wasm); everything else must match the native
expected stdout/exit/stderr exactly. One deep-recursion case
exceeds Node's default host stack and needs
`node --stack-size=4096 tools/run_wasm_tests.mjs` to pass; that
is a host limit, reported as a failure by default, not hidden. Optimizer changes need a
semantics regression case proving the transformation preserves
behavior (see `tests/cases/87-optimizer-tricky.born`).

## Benchmark

```sh
python3 benchmarks/run_benchmarks.py                  # print tables
python3 benchmarks/run_benchmarks.py --write-results  # update RESULTS.md
python3 benchmarks/run_benchmarks.py --json-out base.json   # save a snapshot
python3 benchmarks/run_benchmarks.py --compare base.json    # rerun + diff
python3 benchmarks/run_benchmarks.py --born ./born-born2    # other compiler
```

One command reruns the whole suite; `--compare` diffs Born
medians against a saved snapshot from the same machine
(negative = faster now; a few percent is run-to-run noise).

Method is documented in `benchmarks/RESULTS.md`: fair workloads
read their size from stdin, outputs are verified before timing,
languages are interleaved, median of 11 runs. Report numbers
honestly, win or lose, and compare against the previous release in
the same session when claiming a speed change. Correctness beats
speed: a faster wrong program is a bug.

## Standard-library reference

`docs/STDLIB.md` documents every public library function with
an example. It is generated from the checker's signature table
(`src-born/checker.born`), the LSP one-line docs
(`src-born/lsp.born`), and the examples in
`tools/stdlib_examples.py`:

```sh
python3 tools/gen_stdlib_ref.py                 # regenerate docs/STDLIB.md
python3 tools/gen_stdlib_ref.py --check         # fail if it is stale
python3 tools/gen_stdlib_ref.py --check --check-examples --born ./born-born2
```

Generation fails if any public function lacks a doc or an
example, or if a doc/example names a function that does not
exist, so a new library function is not done until it is
documented. `--check-examples` compile-checks every example.

## Continuous integration, exactly

`.github/workflows/ci.yml` runs on every push and pull request:

- **Linux job (full):** build the C++ bootstrap, check runtime
  blobs are current, self-host (stage 2 == stage 3 byte
  compare), the full test suite under both compilers, the fuzz
  harness (600 cases) under both compilers, the WebAssembly
  case suite under Node, the standard-library reference check
  (including compile-checking all 276 examples), and
  `born fmt --check` on the examples.
- **Windows job (smoke, not the full suite):** build with MSVC
  (`build.bat`), `--version`, build and run `examples/main.born`
  (output checked), modules/fmt/JSON-diagnostics smoke, build
  the Born-written compiler, and run the LSP tests under both
  compilers. The full suite does not run on Windows CI yet:
  parts of the runner assume POSIX fixtures and local servers,
  so Windows coverage is the smoke set above plus Wine
  verification at release time (see the release procedure).
  That gap is stated, not hidden: a green Windows job means
  "builds and smokes on real Windows", not "full suite passed".

## Runtime blobs

The runtime is written in Born (`runtime-born/`) and compiled
ahead of time into position-independent chunks (native machine
code for linux/windows/android, wasm function bodies/data for
the wasm target), embedded in both compilers as
`src/runtime_blobs.h` and `src-born/runtime-data.born`
(generated, checked in).
`tools/gen_runtime.py` regenerates the targets
(`main-linux.born`, `main-windows.born`, `main-wasm.born`,
`main-android.born`); a
change to shared runtime code (`core.born`, `fs-os.born`,
`json.born`, `libs.born`) affects every target, a change to
`platform-wasm.born` affects only wasm, and a change to
`platform-android.born` affects only Android. The runtime
uses `import raw` intrinsics that only `born emit-runtime`
enables; normal programs cannot import `raw` (SPEC.md 13.1).
When you change `runtime-born/`, regenerate with born-born (the
shipped chain) or the C++ bootstrap — both emit byte-identical
chunks for every target:

```sh
./born build src-born/main.born -o born-born   # stage 1, if needed
python3 tools/gen_runtime.py --born ./born-born
```

Verify the checked-in header is current:

```sh
python3 tools/check_runtime.py
```

It regenerates and compares, restoring the original file either
way. A stale header is a failing check, not a silent drift.

The debugger prompt (`src-born/debug-runtime.born`, SPEC 13.4)
is embedded in the compiler the same way: after editing it, run
`python3 tools/gen_debug_data.py` to regenerate
`src-born/debug-data.born`, and verify with
`python3 tools/gen_debug_data.py --check`.

## Code layout

```text
src-born/             the Born compiler, written in Born (lexer,
                      parser, checker, loader, optimizer, asm,
                      codegen, wasm backend, ARM64 Android
                      backend + APK packager/signer
                      (android.born, apk.born), fmt, lsp, debugger
                      (debug.born + debug-runtime.born prompt,
                      embedded via generated debug-data.born),
                      main; DESIGN.md explains it)
android-shell/        the minimal Java Android host shell
                      (com.born.BornActivity; prebuilt dex
                      embedded in src-born/apk.born, regen.sh
                      rebuilds it with javac + d8)
editors/vscode/       VS Code extension (grammar, snippets,
                      zero-dependency born lsp client)
src/born.cpp          the C++ bootstrap compiler (same language;
                      builds src-born/ the first time)
runtime-born/         the Born runtime, written in Born (core,
                      fs-os, json, net, gui, thread, server,
                      libs (crypto/db/regex/zip/csv/audio/
                      notify/game/ffi),
                      platform-linux/windows/wasm/android)
src/runtime_blobs.h   generated runtime machine code (do not edit)
tools/gen_debug_data.py  regenerates src-born/debug-data.born from
                      src-born/debug-runtime.born (--check verifies)
tools/gen_runtime.py  regenerates runtime blobs from runtime-born/
tools/check_runtime.py  verifies runtime_blobs.h is current
tools/fuzz.py           bounded compiler fuzz harness (see below)
tools/run_wasm_tests.mjs  program cases on the wasm target (Node)
tools/wasm-host.mjs     Node host glue for Born .wasm modules
website/                website + playground (build.py; born.wasm
                        is the compiler built --target wasm)
examples/             runnable programs (must stay born-fmt clean)
tests/                test runner, cases, error cases, TLS fixture
benchmarks/           Born/C/C++ workloads and RESULTS.md
```

The single-file compiler is a known trade-off (see the audit notes
in ROADMAP.md): do not reorganize `src/` just for looks. Split it
only behind tests, as its own change.

## Style

- Born code in examples/tests/docs must be `born fmt` clean.
- Keep the language small: one clear way to do each thing, no
  bloat, no second syntax for the same job.
- New features need SPEC.md documentation, a tutorial mention if
  user-facing, examples, and tests.
- Errors must be clear and point at file/line/column with a
  suggestion where possible.
- Update CHANGELOG.md and ROADMAP.md status in the same change.

## Versioning and breaking changes

Semantic versioning. Within a major version, programs that compile
keep compiling with the same meaning. New features go in minor
releases, fixes in patch releases. A breaking change needs a major
version bump and a migration note in CHANGELOG.md. When in doubt,
keep the old behavior working (as 1.3 did with library sentinel
returns outside `try`).

## Bug reports

Include:

- Born version (`born --version`) and operating system;
- the smallest `.born` program that shows the problem, plus any
  files it imports;
- the exact command and the full output
  (`born check --json file.born` output helps);
- what you expected instead.

For a wrong-code bug, the program's expected vs actual output is
the key detail. For a speed claim, include benchmark numbers from
`benchmarks/run_benchmarks.py` on your machine.

## Fuzzing

```sh
python3 tools/fuzz.py                 # 600 cases, deterministic seed
python3 tools/fuzz.py --cases 5000    # longer run
```

Malformed source must produce a clean error: no crash, no hang, no
`fmt` corruption of a rejected file, and `--json` output must
always be valid JSON. Run it after parser/checker/codegen changes.

## Release procedure

1. Bump the version in `src/born.cpp` (`kVersion`) and in
   `src-born/main.born` (`BORN_VERSION`), and sync all docs in
   the same change: README.md, SPEC.md, TUTORIAL.md,
   LIMITATIONS.md, ROADMAP.md, CHANGELOG.md, CONTRIBUTING.md,
   SECURITY.md, STABILITY.md, `android-shell/README.md`, and
   the website copy in `website/build.py`, `docs/STDLIB.md`
   (regenerate with `tools/gen_stdlib_ref.py`), `docs/FAQ.md`,
   and `docs/TUTORIAL-FULL.md`. Docs are English
   only. Claims must match reality:
   CI runs on GitHub Actions (Linux + Windows, every push;
   first green run 2027-01-02), but do not say a GitHub
   Release exists until one is published.
2. Regenerate runtime blobs if `runtime-born/` changed
   (`python3 tools/gen_runtime.py --born ./born-born`), then
   `python3 tools/check_runtime.py --born ./born-born`.
3. Build on Linux (`./build.sh`), run the full suite
   (`python3 tests/run_tests.py`) plus `python3 tools/fuzz.py`,
   then bootstrap the Born compiler (stage 1/2/3 above), require
   stage 2 == stage 3 byte-identical, and run the full suite and
   fuzz against stage 2 as well. Run the wasm cases too
   (`node tools/run_wasm_tests.mjs --born ./born-born2`) and
   rebuild the playground compiler
   (`./born-born2 build src-born/main.born --target wasm -o
   website/born.wasm`), then rebuild the website
   (`python3 website/build.py`) and verify the playground loads
   the new `born.wasm`.
4. Spot-check benchmarks (`benchmarks/run_benchmarks.py`); report
   numbers honestly in CHANGELOG.md/LIMITATIONS.md.
5. Build the Windows compiler (`born.exe`, from the Born
   compiler: `born-born2 build src-born/main.born --target
   windows -o born.exe`) and sample (`main.exe`), verify under
   Wine or on a physical Windows PC: `--version`, compile and
   run `examples/main.born` (`hello Xay` / `45` / `55`). Build
   the Android diagnostic and Born Notes APKs with the
   Born-written compiler and verify them structurally
   (`apksigner` v2, `aapt2` badging, `dexdump` natives, `.so`
   JNI exports). Born Notes is device-tested on an OPPO A18
   (UI and keyboard working, no crash); never claim device
   verification for other devices from structural checks alone.
6. Package one complete `born-X.Y.Z.zip` from a clean tree
   with clear per-platform folders: `windows/` (`born.exe`,
   `main.exe`), `linux/` (`born`, `main`), `android/` (signed
   sample APK and ARM64 console ELF), `docs/`, `examples/`,
   `source/` (full source tree: compiler, runtime, tests,
   benchmarks, tools, assets, `.github/`, `editors/`,
   `website/` including `website/born.wasm`), and `web/`
   (`born.wasm`); no local tool downloads, no old zips, no
   `website/dist/` build output, no scratch binaries. The zip
   root README carries install instructions per platform in
   English. Include `SHA256SUMS.txt` inside the zip with the
   SHA-256 of every packaged binary, and record the zip's own
   SHA-256 in the release notes.
7. Verify the zip from a clean extract: build the bootstrap,
   stage 1, stage 2, byte-compare stage 2 vs stage 3, run the
   full test suite against stage 2, verify the checksums, and
   build a wasm hello with the extract's stage 2 and run it
   under Node (`tools/wasm-host.mjs`).
8. Tag `vX.Y.Z`, publish the GitHub Release with the zip, its
   SHA-256, and short notes — including the Linux note that
   programs using `net` need system OpenSSL (`libssl.so.3`).
   Until a release is actually published, docs must say to build
   from source or use a maintainer-provided zip.
