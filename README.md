# Born

![Born](assets/born-logo.svg)

Born is a programming language built to be easy for humans and AI to
write, and stupidly fast to run. It compiles directly to native
x86-64 machine code — a Windows `.exe` or a Linux ELF executable.
There is no interpreter and no transpiler; a Born program becomes a
native executable.

**Status:** Born 1.5.0 · MIT license · Windows and Linux · x86-64
only · [github.com/nardjay/born-language](https://github.com/nardjay/born-language)

## Contents

- [Quick start](#quick-start)
- [A first look](#a-first-look)
- [Features](#features)
- [Platform and limitations](#platform-and-limitations)
- [Tests and benchmarks](#tests-and-benchmarks)
- [Documentation](#documentation)
- [Contributing and bug reports](#contributing-and-bug-reports)
- [Versioning](#versioning)
- [License](#license)

## Quick start

Prerequisites: the Born compiler binary (`born.exe` on Windows,
`born` on Linux). There is no published GitHub Release yet, so
either build the compiler from source in one command (below) or
use a release zip provided by the maintainer (verify it against
the SHA-256 checksums inside the zip). No other installs are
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

`build.sh` / `build.bat` do the same. The full walkthrough is
[TUTORIAL.md](TUTORIAL.md).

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
- Standard library by import: `fs` (files, byte-exact IO, paths),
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

## Tests and benchmarks

```sh
python3 tests/run_tests.py          # full suite (programs, errors, tooling)
python3 benchmarks/run_benchmarks.py
```

143 tests pass (103 program cases with exact expected output, 36
compile-error cases, 4 formatter/JSON tooling tests), including
multi-file, error-handling, string-tool, and local HTTPS cases
(trusted and untrusted certificates). The compiler is also
fuzz-tested with `python3 tools/fuzz.py`. A GitHub Actions
workflow (Linux suite, Windows build/smoke) is prepared in the
release zip at `.github/workflows/ci.yml` but is not yet added
to the GitHub repository, so CI does not run on GitHub yet.

Measured on an AMD EPYC Linux VM, median of 11 runs, fair workloads
(size from stdin so nothing is pre-computed); method and full tables
in [benchmarks/RESULTS.md](benchmarks/RESULTS.md):

| Workload | Born 1.5.0 | C (`gcc -O2`) | Born/C |
|---|---:|---:|---:|
| fib(32), n from stdin | 15.67 ms | 7.75 ms | 2.02x (slice-quantized; fib(34) large run: 1.52x) |
| loop sum 50M, n from stdin | 15.79 ms | 31.84 ms | 0.50x |
| nested loops 3000x3000 | 16.01 ms | 32.13 ms | 0.50x |
| call-heavy 20M calls | 164.61 ms | 164.54 ms | 1.00x (large run: 0.98x) |
| list push/sum 2M | 32.14 ms | 32.14 ms | 1.00x (large run: 0.55x) |
| string building | 114.56 ms | 164.69 ms | 0.70x |
| record access 1M | 32.24 ms | 64.41 ms | 0.50x |
| compile the fib program | 3.89 ms | 114.28 ms | 0.03x |

Stated plainly: Born beats C/C++ on loop sum, nested loops,
call-heavy, list push/sum, string building, record access,
startup, and compile time, and is still slower only on recursive
fib (about 1.5x C on larger runs, improved from about 2x in
1.4.0; gcc largely turns that recursion into iteration). The build VM quantizes short runs
into ~16 ms slices, so larger-workload numbers are in
[benchmarks/RESULTS.md](benchmarks/RESULTS.md). Small programs
are about 9 KB; programs using `net` on Linux also link
`libssl.so.3`.

## Documentation

| Document | What it is |
|---|---|
| [TUTORIAL.md](TUTORIAL.md) | Learn Born end to end (humans and AI) |
| [SPEC.md](SPEC.md) | Complete language reference (authoritative) |
| [LIMITATIONS.md](LIMITATIONS.md) | Known limits and boundaries |
| [SECURITY.md](SECURITY.md) | What Born protects, and what it does not |
| [ROADMAP.md](ROADMAP.md) | What is done, what is next, with status |
| [CHANGELOG.md](CHANGELOG.md) | Release history |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Build/test/benchmark the compiler |
| [benchmarks/RESULTS.md](benchmarks/RESULTS.md) | Benchmark method and numbers |
| [examples/](examples/) | Runnable programs for every feature |
| [RESEARCH-NOTES.md](RESEARCH-NOTES.md) | Design research behind 1.3 |
| [SPEED-PLAN.md](SPEED-PLAN.md), [SYNTAX-PLAN.md](SYNTAX-PLAN.md) | Historical design notes (see headers) |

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
[CHANGELOG.md](CHANGELOG.md). 1.3.x is backward compatible with
1.2.0 programs: library calls outside `try` keep their sentinel
returns, and single-file programs work unchanged.

## License

Born is released under the MIT license. See [LICENSE](LICENSE).
