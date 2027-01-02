# Born — Security

What Born protects, what it does not, and how to use it safely.
Stated plainly, like [LIMITATIONS.md](LIMITATIONS.md).

Since 2.0.0 the Born compiler is written in Born (`src-born/`),
and since 2.2.0 the runtime is too (`runtime-born/`), bootstrapped
by the C++ compiler in `src/born.cpp` (emergency bootstrap only;
no C is in the shipped build path). The runtime's raw-memory/
syscall intrinsics (`import raw`, SPEC.md 13.1) are enabled only
by `born emit-runtime`; normal programs importing `raw` are
rejected at compile time, so Born code keeps the memory-safety
guarantees below. The
self-host proof is a byte-identical fixed point: the Born
compiler compiling itself twice produces identical binaries
(stage 2 == stage 3, hashes in README.md), which is the standard
check that the compiler source and binary correspond. It does
not by itself prove the absence of a trusting-trust style
backdoor in the bootstrap chain; the C++ bootstrap source is in
the repo so the chain can be audited and rebuilt from source.

Born has **not** had an independent security audit. The maintainers
ran their own safety audit and hardening pass for 1.3.1 (compiler
fuzzing with sanitizers, runtime edge-case testing, code review);
that is not the same as an external audit, and this document does
not claim otherwise.

## What Born protects

- **Memory safety of Born code.** Born has no pointers, no manual
  memory management, and no way to write outside a list or string:
  index access is bounds-checked (negative, huge, and `== len`
  indexes are clean runtime errors, catchable with `try`). Type
  checking happens at compile time.
- **Checked arithmetic traps.** Division/remainder by zero (int and
  float, including `-0.0`) is a runtime error, not a crash.
  `INT64_MIN / -1` wraps like other overflow instead of trapping.
- **Explicit failures.** Library failures (`fs`/`net`/`json`/`thread`/`server`/`gui`) are
  catchable with `try ... else err ... end`; the `else` block is
  required, so an error cannot be silently swallowed. Outside
  `try`, `lastError()` holds the most recent failure message, and
  every successful library call clears it.
- **TLS verification is always on.** HTTPS (`net.get`/`net.post`
  with an `https://` URL) verifies the certificate chain and the
  hostname — WinHTTP on Windows, system OpenSSL on Linux. There is
  no option to disable verification, and an untrusted or
  wrong-host certificate is a failure, never silently accepted.
- **Untrusted input is bounded.** Malformed source code produces a
  clean compile error (the compiler is fuzz-tested; see
  `tools/fuzz.py`): nesting depth, expression depth, import depth,
  and source size are capped. At runtime, malformed JSON, malformed
  URLs (control characters, CRLF, bad ports/hosts are rejected),
  malformed HTTP responses (including oversized chunk sizes), and
  huge numeric text (`float("1e2147483647")`) fail cleanly and
  quickly instead of crashing or hanging. Network responses have an
  overall deadline.
- **Headers and redirects are bounded.** Custom request headers
  (`net.getH`/`net.postH`) are validated before sending: CR/LF or
  control characters in names/values are rejected, never
  stripped-and-sent, and managed headers (Host, Content-Length,
  ...) cannot be set. Redirects are followed at most 5 times,
  https-to-http downgrades are refused, credentials
  (Authorization/Cookie) are dropped when the origin changes,
  and certificates are verified on every hop.
- **The HTTP server bounds its input.** `import server` (2.6.0)
  caps the header block at 16 KiB and 128 headers (answered 431),
  the body at 1 MiB (413), and answers malformed request lines,
  headers, or body framing with 400 and a closed connection:
  differing duplicate `Content-Length` values, `Content-Length`
  together with chunked encoding, and non-chunked
  `Transfer-Encoding` are all rejected rather than guessed at, so
  request-smuggling ambiguity fails closed. Receive/send timeouts
  are 10 seconds. Response status and content type are validated
  so a program cannot inject response headers through them.
- **Threads do not weaken memory safety.** The collector is
  stop-the-world and scans every thread's stack and registers;
  allocation is serialized once threads exist. What threads do
  not give you is data-race freedom for your own shared
  variables — that is the program's job with mutexes/channels
  (see LIMITATIONS.md).

- **Stack overflow is a clean error.** Unbounded recursion ends
  with `runtime error: stack overflow` and exit code 1 instead of
  a segfault.
- **The WebAssembly playground is sandboxed by the browser.**
  Since 2.7.0 the website playground runs the real Born compiler
  compiled to WebAssembly (`born.wasm`) and then the module it
  produces, entirely on the visitor's device: no code is sent to
  a server, and there is no server-side execution to attack. A
  Born wasm module can only touch what the host glue exposes —
  stdout/stdin, the clock, math, and an in-memory virtual file
  system that starts empty on every run. It has no access to the
  visitor's real files, environment, or network: `net`, `gui`,
  `thread`, and `server` do not exist on the wasm target, and the
  module's memory is its own linear memory, isolated by the
  WebAssembly sandbox. Share links encode code in the URL hash,
  which stays in the browser (hashes are not sent to the server),
  but a share link is still code from whoever sent it — read it
  before pressing Run, exactly as with any snippet.

## What Born does not protect

- **No sandbox (native).** A Born program is a native executable
  with the full power of the user running it: it can read and
  write any file that user can, read its arguments and
  environment (`os.args`/`os.env`), and use the network, if the
  code does so. Only run Born programs (source or compiled) from
  people you trust, exactly as with any other executable.
  Compiling a `.born` file is safe in the sense above; running
  the result is running native code. The wasm target is the
  exception above, and only as far as its host glue goes: running
  a Born `.wasm` module under `tools/wasm-host.mjs` with its
  real-file-system mode gives it real file access relative to the
  working directory — that harness is for your own modules, not a
  sandbox for untrusted ones. In the browser playground, an
  infinite loop freezes the tab (no worker isolation yet) and a
  program can allocate up to the 512 MiB heap cap; the browser's
  own limits are the backstop.
- **The server is plain HTTP on all interfaces.** `server.listen`
  binds `0.0.0.0` and there is no TLS server yet: traffic is
  readable and modifiable on the network path, and the port is
  reachable from other machines, not just localhost. Do not put a
  Born server directly on the public internet for anything
  sensitive; terminate TLS in a proxy in front of it, and treat
  request data as untrusted input like any other.
- **Integer overflow wraps.** Arithmetic wraps modulo 2^64, as in
  C, and is not checked. Overflow cannot corrupt memory (indexes
  are still bounds-checked), but it can silently produce wrong
  numbers. Be careful with money, sizes, and counters near
  `9223372036854775807`.
- **Heap memory growth.** Programs allocate from a garbage-collected
  512 MiB heap (section 12 of SPEC.md). Garbage is reclaimed
  automatically, so allocation churn alone does not grow memory
  without bound; a program whose *live* data grows without bound
  still fills the heap, then fails with a catchable
  `out of memory` error. Conservative scanning can retain some
  garbage through stale pointer-shaped words, and fragmentation
  can make a large allocation fail while free bytes remain. There
  is no per-program memory limit option.
- **No resource limits.** Born does not limit CPU time, file size,
  or network use of a running program. A program can loop forever
  (including tail recursion, which is optimized to a loop) or
  read a huge file until the heap fills.
- **Paths are not confined.** `fs` paths and module imports can
  use `../` and absolute paths. Born does not restrict a program
  to its own directory.
- **Plain HTTP is plain.** `http://` URLs are not encrypted and
  the server is not authenticated. Use `https://` for anything
  sensitive. DNS resolution for plain HTTP on Linux is ordinary
  unauthenticated DNS.
- **Float conversions saturate.** `int(x)` for very large, infinite,
  or NaN `x` yields `-9223372036854775808`; `int("...")` of an
  out-of-range number wraps. These are documented semantics, not
  errors.

## Safe-use guidance

- Treat `.born` files and Born-built executables like any other
  code/executable: review before running, especially code that
  imports `fs` or `net`.
- Prefer `https://` URLs; never work around a certificate failure
  by falling back to HTTP.
- Wrap file/network/JSON work in `try ... else err ... end` and
  show or log `err`.
- Validate numbers from input before using them as sizes, indexes,
  or money; remember overflow wraps.
- Keep the compiler updated; safety fixes land in patch releases
  (see [CHANGELOG.md](CHANGELOG.md)).

## Reporting a security issue

Open a GitHub issue on
[github.com/nardjay/born-language](https://github.com/nardjay/born-language)
with: Born version (`born --version`), operating system, the
smallest `.born` program that shows the problem, the exact
command, and the full output. For anything that looks exploitable,
say so in the title so it is handled first. There is no private
security contact or bounty at this stage; issues are public, so
leave out personal data and credentials in repros.
