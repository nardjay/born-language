# Born Changelog

All notable changes to Born. Versions follow semantic versioning
(see README.md): within a major version, existing programs keep
compiling with the same meaning.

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
  `CONTRIBUTING.md`, this changelog, GitHub Actions CI (Linux tests,
  Windows build/smoke), runtime-blob consistency check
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
