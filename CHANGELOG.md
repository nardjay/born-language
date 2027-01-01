# Born Changelog

All notable changes to Born. Versions follow semantic versioning
(see README.md): within a major version, existing programs keep
compiling with the same meaning.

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
