# Born

![Born](assets/born-logo.svg)

Born is a programming language built to be easy for humans and AI to
write, and stupidly fast to run. It compiles directly to native
x86-64 machine code — a Windows `.exe` or a Linux ELF executable.
There is no interpreter and no transpiler; a Born program becomes a
native executable.

**Status:** Born 2.3.0, fully self-hosted (the compiler and the
runtime are both written in Born; see [Self-hosting](#self-hosting-born-230)) · MIT license ·
Windows and Linux · x86-64 only · [born-language.vercel.app](https://born-language.vercel.app) · [github.com/nardjay/born-language](https://github.com/nardjay/born-language)

## Contents

- [Quick start](#quick-start)
- [A first look](#a-first-look)
- [Features](#features)
- [Platform and limitations](#platform-and-limitations)
- [Self-hosting (Born 2.3.0)](#self-hosting-born-230)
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
system OpenSSL (`libssl.so.3`, present on most systems).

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
(see [Self-hosting](#self-hosting-born-220)). The full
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
  cwd), `bit` (and/or/xor/not/shifts). `sort(list)` is built in.
  Together these are the tools a compiler written in Born needs;
  see `examples/selfhost-ready.born`.
- One-binary tooling: `born build`, `born check`, `born fmt`
  (canonical formatter, idempotent), and `--json` machine-readable
  diagnostics for editors, CI, and AI.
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
| Memory | Arena allocation, no garbage collector (stated non-goal) |
| Strings | Byte strings; `len` counts bytes, UTF-8 passes through |
| HTTPS | WinHTTP on Windows; system OpenSSL (`libssl.so.3`) on Linux; verification always on |
| Non-goals | Package manager, GUI toolkit, classes/OOP, English-sentence syntax |

Full list, stated plainly: [LIMITATIONS.md](LIMITATIONS.md).
Windows output is verified under Wine; a run on a physical Windows
PC is still to do.

## Self-hosting (Born 2.3.0)

The Born compiler and the Born runtime are both written in Born.
`src-born/` holds the whole compiler — lexer, parser, checker,
loader, optimizer, assembler, code generator, formatter, and CLI
(about 12,000 lines of Born, plus generated runtime data) — and
`runtime-born/` holds the whole runtime (about 5,200 lines:
arena allocator, strings/lists/maps, fs, net including HTTPS via
the OS TLS stack, json, math/time, os, try unwinding,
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
capture/throw) that only `born emit-runtime` enables. A normal
program that imports `raw` is rejected at compile time, so the
unsafe surface cannot leak into user code. It is documented in
SPEC.md section 13.1. The only non-Born code left in a shipped
program is two tiny compiler-emitted stubs (the Linux signal
restorer, 9 bytes, and the Windows stack-overflow exception
handler, 111 bytes — both must run with almost no stack), plus
the operating system's own libraries (OpenSSL on Linux,
WinHTTP/Winsock/kernel32 on Windows) for TLS and OS services.
Python remains build/test tooling only.

Bootstrap proof (Linux x86-64, 2027-01-01; stage 2 and stage 3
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
| stage 1 `born-born` (built by C++) | 10,030,176 | `979bd46a125c192e095a4da453b46506a2cee9702583622bee298e0aab6411b6` |
| stage 2 `born-born2` (built by stage 1) | 2,607,680 | `2ea087c12ba1489eca235e0d8d45d5c8e0f7b45909ffb76297f205162dea4646` |
| stage 3 `born-born3` (built by stage 2) | 2,607,680 | `2ea087c12ba1489eca235e0d8d45d5c8e0d004c31ea05ed4928` |
| Windows `born.exe` (built by stage 2) | 2,707,456 | `b0c68ef0ccfc8fd4babe9acab49f70551e7c23292d6bb293368297af8f40404a` |

The stage-1 binary is larger because the C++ code generator emits
the compiler's large constant data tables less compactly than the
Born code generator does; from stage 2 on the size is stable. The
Windows compiler was verified under Wine: `--version`, compiling
and running `examples/main.born` (`hello Xay` / `45` / `55`), and
compiling the whole Born compiler under Wine produced a
byte-identical `born-born.exe`. A run on a physical Windows PC is
still to do.

Compile speed, C++ bootstrap vs self-hosted stage 2 (median of 11
interleaved runs, AMD EPYC Linux VM, 2027-01-01; whole compiler is
median of 5). The Born compiler is slower to compile than the C++
bootstrap, especially on its own large source; small programs still
compile in a few milliseconds:

| Compile | C++ bootstrap | Born (stage 2) | Born/C++ |
|---|---:|---:|---:|
| `benchmarks/fib.born` | 4.00 ms | 5.25 ms | 1.31x |
| `examples/main.born` | 3.75 ms | 5.30 ms | 1.41x |
| all examples | 49.07 ms | 58.27 ms | 1.19x |
| whole compiler (`src-born/main.born`) | 472.69 ms | 895.20 ms | 1.89x |

Both compilers implement the same 2.3.0 recursion optimizations and
pass all 169 tests. For `benchmarks/fib-input.born` they emit a
byte-identical executable.

## Tests and benchmarks

```sh
python3 tests/run_tests.py          # full suite (programs, errors, tooling)
python3 benchmarks/run_benchmarks.py
```

169 tests pass with both the C++ bootstrap compiler and the
self-hosted Born compiler (126 program cases with exact expected
output, including multi-file cases, 39 compile-error cases, and
4 formatter/JSON tooling tests; 126 + 39 + 4 = 169), including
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

| Workload | Born 2.3.0 | C (`gcc -O2`) | Born/C |
|---|---:|---:|---:|
| fib(32), n from stdin | 1.58 ms | 7.77 ms | 0.20x |
| loop sum 50M, n from stdin | 15.83 ms | 32.08 ms | 0.49x |
| nested loops 3000x3000 | 16.03 ms | 32.05 ms | 0.50x |
| call-heavy 20M calls | 164.70 ms | 164.74 ms | 1.00x |
| list push/sum 2M | 16.38 ms | 32.36 ms | 0.51x |
| string building | 164.80 ms | 164.79 ms | 1.00x |
| record access 1M | 32.21 ms | 64.36 ms | 0.50x |
| empty program startup | 1.32 ms | 1.37 ms | 0.96x |
| compile the fib program | 7.98 ms | 114.38 ms | 0.07x |

A dedicated interleaved fib run (median of 15, outputs verified,
repeated twice) measured fib(32) at 0.50-0.55 ms for Born vs
5.77-6.03 ms for C and 5.82-6.05 ms for C++, and fib(34) at
0.63-0.64 ms vs 13.54-13.60 ms for C and 13.66-13.75 ms for C++.

Stated plainly: Born 2.3.0 is at or ahead of C/C++ on every fair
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
subcalls exposed by expansion are shared. Small programs are about
9 KB; programs using `net` on Linux also link `libssl.so.3`.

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
