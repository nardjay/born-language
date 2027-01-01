# Contributing to Born

Born is a small, serious language with a deliberately focused
scope. Contributions that keep it clean, fast, and honest are
welcome. This document covers building and testing the compiler
itself. To learn the language, start with [TUTORIAL.md](TUTORIAL.md).

## Prerequisites

- A C++17 compiler: g++ 11+ or clang 14+ on Linux; MinGW-w64 g++ or
  MSVC (Visual Studio 2022) on Windows.
- Python 3.9+ for the test runner and benchmarks.
- clang (any recent version) only if you change `src/runtime.c`
  and need to regenerate the runtime blobs.
- On Linux, `libssl.so.3` (OpenSSL 3) at run time for Born programs
  that use `net` (HTTPS). Building the compiler does not need it.

No other dependencies. Born targets Windows and Linux, x86-64 only,
for now — please do not add macOS/Android/ARM64 work without a
roadmap decision first.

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
./born --version           # Born 1.3.1
./born build examples/main.born -o main && ./main
# hello Xay / 45 / 55
```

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
`SSL_CERT_FILE`).

New behavior needs a test: a case in `tests/cases/` (plus `.out`),
an error case in `tests/errors/` (plus `.err` substring), or a
tooling check in `run_tests.py`. Optimizer changes need a
semantics regression case proving the transformation preserves
behavior (see `tests/cases/87-optimizer-tricky.born`).

## Benchmark

```sh
python3 benchmarks/run_benchmarks.py                  # print tables
python3 benchmarks/run_benchmarks.py --write-results  # update RESULTS.md
```

Method is documented in `benchmarks/RESULTS.md`: fair workloads
read their size from stdin, outputs are verified before timing,
languages are interleaved, median of 11 runs. Report numbers
honestly, win or lose, and compare against the previous release in
the same session when claiming a speed change. Correctness beats
speed: a faster wrong program is a bug.

## Runtime blobs

`src/runtime.c` is compiled ahead of time into position-independent
machine code and embedded in the compiler as `src/runtime_blobs.h`
(generated, checked in, so building the compiler needs no clang).
When you change `src/runtime.c`, regenerate:

```sh
python3 tools/gen_runtime.py    # needs clang on PATH
```

Verify the checked-in header is current:

```sh
python3 tools/check_runtime.py
```

It regenerates and compares, restoring the original file either
way. A stale header is a failing check, not a silent drift.

## Code layout

```text
src/born.cpp          the compiler (lexer, parser, checker,
                      optimizer, x86-64 codegen, PE/ELF writers,
                      formatter, CLI) — one file on purpose for now
src/runtime.c         runtime library embedded into Born programs
src/runtime_blobs.h   generated runtime machine code (do not edit)
tools/gen_runtime.py  regenerates runtime_blobs.h from runtime.c
tools/check_runtime.py  verifies runtime_blobs.h is current
tools/fuzz.py           bounded compiler fuzz harness (see below)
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

1. Bump the version in `src/born.cpp` (`kVersion`) and sync
   README.md, TUTORIAL.md, LIMITATIONS.md, ROADMAP.md, and
   CHANGELOG.md in the same change. Claims must match reality:
   do not say CI runs or a release exists until they do.
2. Regenerate runtime blobs if `src/runtime.c` changed
   (`python3 tools/gen_runtime.py`), then
   `python3 tools/check_runtime.py`.
3. Build on Linux (`./build.sh`) and run the full suite
   (`python3 tests/run_tests.py`) plus `python3 tools/fuzz.py`.
4. Spot-check benchmarks (`benchmarks/run_benchmarks.py`); report
   numbers honestly in CHANGELOG.md/LIMITATIONS.md.
5. Build the Windows compiler (`born.exe`) and sample (`main.exe`),
   verify under Wine or on a physical Windows PC: `--version`,
   compile and run `examples/main.born`
   (`hello Xay` / `45` / `55`).
6. Package `born-X.Y.Z.zip` from a clean tree (source, docs,
   examples, tests, benchmarks, tools, assets, `.github/`,
   `born.exe`, `main.exe`; no local tool downloads, no old zips).
   Include `SHA256SUMS.txt` inside the zip with the SHA-256 of
   `born.exe` and `main.exe`, and record the zip's own SHA-256 in
   the release notes.
7. Verify the zip from a clean extract: build, `--version`, run
   the example, run the full test suite.
8. Tag `vX.Y.Z`, publish the GitHub Release with the zip, its
   SHA-256, and short notes — including the Linux note that
   programs using `net` need system OpenSSL (`libssl.so.3`).
   Until a release is actually published, docs must say to build
   from source or use a maintainer-provided zip.
