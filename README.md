# Born

![Born](assets/born-logo.svg)

Born is a programming language built to be easy for humans and AI to
write, and stupidly fast to run. It compiles directly to native
x86-64 machine code — a Windows `.exe` or a Linux ELF executable.
There is no interpreter and no transpiler; a Born program becomes a
native executable.

**Status:** Born 2.6.0, fully self-hosted (the compiler and the
runtime are both written in Born; see [Self-hosting](#self-hosting-born-260)) · MIT license ·
Windows and Linux · x86-64 only · [born-language.vercel.app](https://born-language.vercel.app) · [github.com/nardjay/born-language](https://github.com/nardjay/born-language)

## Contents

- [Quick start](#quick-start)
- [A first look](#a-first-look)
- [Features](#features)
- [Platform and limitations](#platform-and-limitations)
- [Self-hosting (Born 2.6.0)](#self-hosting-born-260)
- [Tests and benchmarks](#tests-and-benchmarks)
- [Documentation](#documentation)
- [Contributing and bug reports](#contributing-and-bug-reports)
- [Versioning](#versioning)
- [License](#license)

## Quick start

Prerequisites: the Born compiler binary (`born.exe` on Windows,
`born` on Linux). There is no published GitHub Release yet, so
build the compiler from source in one command (below). No
official binary download is published yet. No other installs are
needed to write Born
programs. On Linux, programs that use the `net` module also use the
system OpenSSL (`libssl.so.3`, present on most systems);
programs that use the `gui` module use `libX11.so.6`.

Create `hello.born`:

```text
start
  out "hello, Born"
end
```

Compile and run. On Windows:

```bat
born build hello.born
hello.exe
```

On Linux:

```sh
born build hello.born
./hello
```

Build the compiler from source instead (needs a C++17 compiler):

```sh
g++ -O2 -std=c++17 src/born.cpp -o born        # Linux
```

```bat
g++ -O2 -std=c++17 src\born.cpp -o born.exe    # Windows, MinGW
cl /O2 /std:c++17 src\born.cpp /Fe:born.exe    # Windows, MSVC
```

`build.sh` / `build.bat` do the same. That builds the C++
bootstrap compiler; the Born compiler itself is in `src-born/`
(see [Self-hosting](#self-hosting-born-240)). The full
walkthrough is [TUTORIAL.md](TUTORIAL.md).

## A first look

```text
import fs
import str

fix PI = 3.14

fun fib(n int) int
  if n < 2
    ret n
  end
  ret fib(n - 1) + fib(n - 2)
end

start
  var name = "Xay"
  var total = 0
  out "hello {name}"
  for i in 1..10
    total += i
  end
  out total
  out fib(10)
  try
    out fs.read("notes.txt")
  else err
    out "no notes yet: {err}"
  end
  out str.upper("born")
end
```

23 keywords, no semicolons, no braces for blocks — every block
closes with `end`. Types are inferred where possible. Errors are
explicit: `try ... else err ... end` handles failures, `fail`
raises them, and library failures are never silent.

## Features

Implemented (nothing here is planned-only):

- Direct native x86-64 code generation: Windows PE and Linux ELF
  from the same source, same semantics.
- `start/end`, `fun/ret`, `var/fix`, `if/else if/else`,
  `for` ranges and lists, `while`, `break/continue`.
- `int`, `float`, `bool`, `str`, `list T`, `map str T` (hash map,
  insertion-ordered keys), user `type` records,
  nested lists, string interpolation, `out`, `ask`.
- Multi-file programs: `import "helper.born"` shares functions,
  types, and constants across files, with clear errors for missing,
  circular, or duplicate definitions.
- Explicit error handling: `try/else`, `fail`, `lastError()`.
- Standard library by import: `fs` (files, byte-exact IO, paths,
  `fs.chmod`),
  `net` (HTTP and HTTPS with certificate verification), `json`,
  `math`, `time`, `str` (split/join/trim/contains/replace/case/
  byte/char/slice/indexOf/repeat), `os` (args, env, exit, stderr,
  cwd), `bit` (and/or/xor/not/shifts), `gc` (collector control and
  heap statistics; never required), `gui` (dark desktop window with
  label/button/input/checkbox/list widgets and a poll-event loop;
  native Win32 on Windows, X11 on Linux — see
  `examples/apps/gui-counter/`), `thread` (real OS threads:
  spawn/join, mutexes, bounded int channels; per-thread errors,
  stop-the-world GC scans every thread's stack and registers),
  `server` (HTTP/1.1 server with keep-alive and strict size
  limits; one thread per client — see
  `examples/apps/api-server/`). `sort(list)` is built in.
  Together these are the tools a compiler written in Born needs;
  see `examples/selfhost-ready.born`.
- One-binary tooling: `born build`, `born check`, `born fmt`
  (canonical formatter, idempotent), and `--json` machine-readable
  diagnostics for editors, CI, and AI.
- Garbage-collected memory: conservative non-moving mark-sweep
  collector in the runtime; cycles are collected, long-running
  allocating programs run in bounded memory, and record allocation
  has an inline fast path in generated code.
- Optimizer: constant folding, inlining, tail calls, bounded
  recursive expansion, CSE, copy propagation, dead stores,
  div/mod-by-constant, register allocation, split runtime (programs
  only carry the runtime parts they use).
- Clear compile errors: file/line/column, source line with caret,
  did-you-mean suggestions.

Compiler CLI:

```text
born build main.born                 compile main.born
born build main.born -o app          name the output executable "app"
born build main.born --target windows
born build main.born --target linux
born check main.born                 check only, no executable
born fmt main.born                   format in the canonical style
born fmt --check main.born           report only
born check --json main.born          machine-readable diagnostics
born --version
```

## Platform and limitations

| | |
|---|---|
| Targets | Windows x86-64 (`.exe`), Linux x86-64 (ELF) |
| Not supported | macOS, Android, ARM64, 32-bit (for now, by decision) |
| Memory | Garbage-collected 512 MiB heap (conservative mark-sweep, `import gc` for stats) |
| Strings | Byte strings; `len` counts bytes, UTF-8 passes through |
| HTTPS | WinHTTP on Windows; system OpenSSL (`libssl.so.3`) on Linux; verification always on |
| Non-goals | Package manager, classes/OOP, English-sentence syntax |
| GUI | `import gui`: one dark window, label/button/input/checkbox/list, poll events, main thread only; no images/menus/layout engine in v1 |
| Threads | `import thread`: OS threads (Linux clone+futex, static; Windows CreateThread), mutexes, channels; shared-data races are the program's responsibility |
| Server | `import server`: HTTP/1.1 only (no HTTPS server yet), binds `0.0.0.0`, 16 KiB headers / 1 MiB body / 10 s timeouts |

Full list, stated plainly: [LIMITATIONS.md](LIMITATIONS.md).
Windows output is verified under Wine; a run on a physical Windows
PC is still to do.

## Self-hosting (Born 2.6.0)

The Born compiler and the Born runtime are both written in Born.
`src-born/` holds the whole compiler — lexer, parser, checker,
loader, optimizer, assembler, code generator, formatter, and CLI
(about 12,000 lines of Born, plus generated runtime data) — and
`runtime-born/` holds the whole runtime (about 7,400 lines:
garbage collector, strings/lists/maps, fs, net including HTTPS via
the OS TLS stack, json, math/time, os, gui widgets (Win32/X11), threads and the HTTP server,
try unwinding,
stack-overflow handling, float formatting/parsing). The runtime
is compiled into the machine-code chunks embedded in every Born
program by the Born compiler itself (`born emit-runtime`, driven
by `tools/gen_runtime.py`); there is no C runtime anymore (the
retired C original is kept only as a historical reference in
`docs/archive/runtime-c-2.1.c` and is not built). `src/born.cpp`
remains only as the emergency C++ bootstrap compiler that builds
the Born compiler the first time. Both compilers accept the same
language, pass the same test suite, and produce byte-identical
runtime chunks from `runtime-born/`.

Writing a runtime needs raw memory, syscalls, and OS calls, which
normal Born deliberately does not expose. The one mechanism added
for this is `import raw`: compiler intrinsics (raw load/store,
syscall, OS-library call, bit operations, x87 math, try-frame
capture/throw, `raw.gcCollect`) that only `born emit-runtime`
enables. A normal
program that imports `raw` is rejected at compile time, so the
unsafe surface cannot leak into user code. It is documented in
SPEC.md section 13.1. The only non-Born code left in a shipped
program is three tiny compiler-emitted stubs (the Linux signal
restorer, 9 bytes, the Windows stack-overflow exception
handler, 111 bytes, and the Windows thread entry, 12 bytes —
they must run with almost no stack or before any Born frame), plus
the operating system's own libraries (OpenSSL on Linux,
WinHTTP/Winsock/kernel32 on Windows) for TLS and OS services.
Python remains build/test tooling only.

Bootstrap proof (Linux x86-64, 2027-01-02; stage 2 and stage 3
are byte-identical, which is the fixed-point proof that the Born
compiler compiles itself correctly and deterministically):

```sh
./build.sh                                        # stage 0: C++ bootstrap
./born build src-born/main.born -o born-born      # stage 1
./born-born build src-born/main.born -o born-born2   # stage 2
./born-born2 build src-born/main.born -o born-born3  # stage 3
cmp born-born2 born-born3                         # identical
```

| Stage | Size (bytes) | SHA-256 |
|---|---:|---|
| stage 1 `born-born` (built by C++) | 2,405,872 | `4a137bb427d959c3945ea81917108b2db9682e5cedecfbc46e285928a2b85f51` |
| stage 2 `born-born2` (built by stage 1) | 2,399,584 | `ce13aca50ed0c9070c25463ee75bb53f5a076a7db0f1dbaca42f7ad08c8f3ff4` |
| stage 3 `born-born3` (built by stage 2) | 2,399,584 | `ce13aca50ed0c9070c25463ee75bb53f5a076a7db0f1dbaca42f7ad08c8f3ff4` |
| Windows `born.exe` (built by stage 2) | 2,562,048 | `02455cc6622736360556097b42f6d11906eed9a61f16d58553db234ab4d3befb` |

Stage 1 and stage 2 are nearly the same size since 2.6.0: the
generated runtime data is hex-encoded string chunks decoded by
the compiler for the selected target, instead of int-list
literals that cost an AST node and a data slot per byte. The
Windows compiler was verified under Wine: `--version`, compiling
and running `examples/main.born` (`hello Xay` / `45` / `55`), and
compiling the whole Born compiler under Wine produced a
byte-identical `born-born.exe`. A run on a physical Windows PC is
still to do.

Compile speed, C++ bootstrap vs self-hosted stage 2 (median of 11
runs for the fib program, AMD EPYC Linux VM, 2027-01-02; whole
compiler is one timed run each). The Born compiler is slower to
compile than the C++ bootstrap — it hex-decodes the embedded
runtime tables on every build — but small programs still compile
in tens of milliseconds:

| Compile | C++ bootstrap | Born (stage 2) | Born/C++ |
|---|---:|---:|---:|
| `benchmarks/fib.born` | 6.75 ms | 20.11 ms | 2.98x |
| whole compiler (`src-born/main.born`) | 289 ms | 1,361 ms | 4.71x |

Both compilers implement the same recursion optimizations and
pass all 192 tests. For `benchmarks/fib-input.born` they emit a
byte-identical executable.

## Tests and benchmarks

```sh
python3 tests/run_tests.py          # full suite (programs, errors, tooling)
python3 benchmarks/run_benchmarks.py
```

192 tests pass with both the C++ bootstrap compiler and the
self-hosted Born compiler (142 program cases with exact expected
output, including multi-file cases, 46 compile-error cases, and
4 formatter/JSON tooling tests; 142 + 46 + 4 = 192), including
multi-file, error-handling, string-tool, and local HTTPS cases
(trusted and untrusted certificates). The compiler is also
fuzz-tested with `python3 tools/fuzz.py`. A GitHub Actions
workflow (Linux suite, Windows build/smoke) is prepared in the
release zip at `.github/workflows/ci.yml` but is not yet added
to the GitHub repository, so CI does not run on GitHub yet.

Measured on an AMD EPYC Linux VM, median of 11 interleaved
whole-process runs, fair workloads (size from stdin so nothing is
pre-computed, outputs verified); method and full tables in
[benchmarks/RESULTS.md](benchmarks/RESULTS.md). The VM quantizes
short runs, so treat the last digits as noise:

| Workload | Born 2.6.0 | C (`gcc -O2`) | Born/C |
|---|---:|---:|---:|
| fib(32), n from stdin | 1.91 ms | 16.12 ms | 0.12x |
| loop sum 50M, n from stdin | 16.20 ms | 32.37 ms | 0.50x |
| nested loops 3000x3000 | 32.47 ms | 32.60 ms | 1.00x |
| call-heavy 20M calls | 165.15 ms | 165.20 ms | 1.00x |
| list push/sum 2M | 32.46 ms | 64.65 ms | 0.50x |
| string building | 64.73 ms | 265.56 ms | 0.24x |
| record access 1M | 114.90 ms | 114.99 ms | 1.00x |
| empty program startup | 1.63 ms | 1.87 ms | 0.87x |
| compile the fib program | 8.28 ms | 165.02 ms | 0.05x |

The VM quantizes runs into roughly 16 ms slices, so the nested
and record rows are slice-bound for both languages. Dedicated
interleaved runs (median of 11-15, outputs verified) measured
fib(32) at 0.45 ms for Born vs 5.78 ms for C and 5.90 ms for C++,
fib(34) at 0.70 ms vs 13.71/14.07 ms, record access 1M at about
48 ms vs C about 49 ms, and list push/sum 2M at about 15 ms vs
C about 26 ms.

Stated plainly: Born 2.6.0 is at or ahead of C/C++ on every fair
workload above, including recursive fib, the last remaining loss.
The fib win comes from two general optimizations, not from
recognizing the benchmark: small pure self-recursive functions are
expanded at every self-call site for up to four rounds (bounded by
expression size), and identical calls to a pure function with
local-only simple arguments repeated within one statement are
computed once by lazy common-subexpression elimination. The cache
lives only for that statement execution, the first executed
occurrence runs in its original position, and there is no memo
table across calls or across the program. Double recursion still
grows exponentially; the constant is much smaller because repeated
subcalls exposed by expansion are shared. The garbage collector
costs honestly against the old never-freed arena: record access
is about 1.6x the arena time while staying ahead of C, list
growth is back at arena speed, string building is much faster
(reuse beats fresh pages), and self-compile is about 1.3 s vs
about 0.9 s. In exchange, a 42M-allocation stress program with
about 82 KB live holds its heap flat at about 8.5 MiB (8.1 MiB
RSS) where the arena died out-of-memory at 512 MiB RSS. Small
programs are about 21-25 KB; programs using `net` on Linux also
link `libssl.so.3`, and programs using `gui` link `libX11.so.6`
(the sample GUI counter is about 41 KB on Linux, 37 KB as a
Windows GUI-subsystem `.exe`). Console programs carry no GUI
runtime code: the split runtime only links what a program uses.

## Documentation

| Document | What it is |
|---|---|
| [born-language.vercel.app](https://born-language.vercel.app) | Website: tutorial, spec, examples, download (source in [website/](website/)) |
| [TUTORIAL.md](TUTORIAL.md) | Learn Born end to end (humans and AI) |
| [SPEC.md](SPEC.md) | Complete language reference (authoritative) |
| [LIMITATIONS.md](LIMITATIONS.md) | Known limits and boundaries |
| [SECURITY.md](SECURITY.md) | What Born protects, and what it does not |
| [ROADMAP.md](ROADMAP.md) | What is done, what is next, with status |
| [CHANGELOG.md](CHANGELOG.md) | Release history |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Build/test/benchmark the compiler |
| [benchmarks/RESULTS.md](benchmarks/RESULTS.md) | Benchmark method and numbers |
| [examples/](examples/) | Runnable programs for every feature |
| [examples/apps/api-client/](examples/apps/api-client/) | Sample app: weather/fx/JSON API client in Born |
| [examples/apps/api-server/](examples/apps/api-server/) | Sample app: concurrent HTTP JSON API, thread per client |
| [docs/archive/RESEARCH-NOTES.md](docs/archive/RESEARCH-NOTES.md) | Design research behind 1.3 |
| [docs/archive/SPEED-PLAN.md](docs/archive/SPEED-PLAN.md), [docs/archive/SYNTAX-PLAN.md](docs/archive/SYNTAX-PLAN.md) | Historical design notes (see headers) |

## Contributing and bug reports

See [CONTRIBUTING.md](CONTRIBUTING.md) for prerequisites, building,
testing, benchmarking, and regenerating the runtime blobs.

Bug reports are most useful with: Born version (`born --version`),
operating system, the smallest `.born` program that shows the
problem (plus any imported files), the exact command, and the full
output. `born check --json yourfile.born` output helps too.

## Versioning

Born uses semantic versioning. Within a major version, programs
that compile keep compiling with the same meaning; new features
arrive in minor releases, fixes in patch releases. A breaking
change requires a major version bump and a migration note in
[CHANGELOG.md](CHANGELOG.md). 2.0.0 is a major bump because the
compiler is now self-hosted and per-file module imports are
enforced in both compilers: a file must `import fs` itself to use
`fs`, even if another file in the program imports it (add the
missing `import` line; the error message says which). Everything
else from 1.5.0 keeps compiling with the same meaning, and
`fs.chmod` is purely additive.

## License

Born is released under the MIT license. See [LICENSE](LICENSE).
