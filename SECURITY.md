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
- **Explicit failures.** Library failures (`fs`/`net`/`json`/`thread`/`server`/`gui`/
`crypto`/`db`/`regex`/`zip`/`csv`/`audio`/`notify`/`ffi`) are
  catchable with `try ... else err ... end`; the `else` block is
  required, so an error cannot be silently swallowed. Outside
  `try`, `lastError()` holds the most recent failure message, and
  every successful library call clears it.
- **TLS verification is always on.** HTTPS (`net.get`/`net.post`
  with an `https://` URL) verifies the certificate chain and the
  hostname — WinHTTP on Windows, system OpenSSL on Linux, TLS 1.2
  or newer with strong cipher suites on Linux. On Android there
  is no app-accessible `libssl`, so HTTPS fails cleanly with a
  clear error instead of downgrading to plaintext; plain HTTP
  on Android is plain HTTP, with the warnings below. There is
  no option to disable verification, and an untrusted or
  wrong-host certificate is a failure, never silently accepted.
  IPv6 literal hosts are verified against IP subject alternative
  names; SNI is sent only for DNS names.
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
- **The HTTP/HTTPS server bounds its input.** `import server`
  (2.6.0; HTTPS and IPv6 since 2.10.0)
  caps the header block at 16 KiB and 128 headers (answered 431),
  the body at 1 MiB (413), and answers malformed request lines,
  headers, or body framing with 400 and a closed connection:
  differing duplicate `Content-Length` values, `Content-Length`
  together with chunked encoding, and non-chunked
  `Transfer-Encoding` are all rejected rather than guessed at, so
  request-smuggling ambiguity fails closed. Receive/send timeouts
  are 10 seconds and one complete request must arrive within 30
  seconds. Response status and content type are validated
  so a program cannot inject response headers through them.
- **The HTTPS server fails closed.** `server.listenTls` requires
  TLS 1.2 or newer with strong ciphers (OpenSSL on Linux,
  SChannel on Windows; ALPN `http/1.1` only). Certificate/key
  load errors are clear and catchable; encrypted keys are
  rejected, never prompted for. The handshake runs in the
  handler thread with a 10-second deadline, so garbage, plain
  HTTP to a TLS port, and slow-loris handshakes are rejected
  without blocking the acceptor or sending an HTTP response.
  Protect the key file with filesystem permissions; on Windows an
  RSA key lives in a uniquely named, Windows-protected key
  container in the user profile for the server's lifetime and is
  deleted when the credentials are released.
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
  `thread`, `server`, `audio`, `notify`, and `ffi` do not exist
  on the wasm target, and the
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
  program can allocate up to the 1 GiB heap cap; the browser's
  own limits are the backstop.
- **Plain HTTP is plain, and listeners bind all interfaces.**
  `server.listen`/`listenTls` bind dual-stack IPv6+IPv4 on all
  interfaces, so the port is reachable from other machines, not
  just localhost, and plain-HTTP traffic is readable and
  modifiable on the network path. Use `server.listenTls` with a
  real CA certificate for anything sensitive, treat request data
  as untrusted input like any other, and remember there is no
  mTLS, no SNI multi-certificate hosting, and no HTTP/2 yet.
- **Integer overflow wraps.** Arithmetic wraps modulo 2^64, as in
  C, and is not checked. Overflow cannot corrupt memory (indexes
  are still bounds-checked), but it can silently produce wrong
  numbers. Be careful with money, sizes, and counters near
  `9223372036854775807`.
- **Heap memory growth.** Programs allocate from a garbage-collected
  1 GiB heap since 3.3.0 (128 MiB on Android; section 12 of SPEC.md).
  Garbage is reclaimed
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

## Library pack and FFI (since 3.2.0)

- **`ffi` is unsafe and outside the safety guarantee.** Loading
  a `.dll`/`.so` runs native code with the program's full
  privileges. A wrong signature, bad pointer, use after
  `ffi.close`, or a hostile library can crash the process or
  corrupt memory. Born checks handles, argument counts, and
  C-string allocation ownership, but it cannot check C
  signatures. Only load libraries you trust, never load a path
  an attacker controls, and treat `ffi` code like C code.
  `import ffi` is a compile error on WebAssembly, so the
  playground sandbox cannot reach it.
- **`crypto` is not encryption.** SHA-256/HMAC and encodings
  only; no cipher and no password hashing. `randomBytes` comes
  from the OS CSPRNG and fails clearly where none exists
  (WebAssembly) instead of returning weak bytes.
- **`zip` rejects traversal names** on write and read (absolute
  paths, drive letters, backslashes, `.`/`..` components), and
  verifies CRC32. It does not extract by itself; where you
  write entry contents is still your decision. Zip64,
  encrypted, and multi-disk archives are rejected.
- **`db` files are CRC-checked** and corrupt files fail at
  `open`; the store is not encrypted and not safe against a
  hostile writer with file access.
- **`regex` backtracking is bounded** by a step budget, so a
  hostile pattern/text pair fails with a clear error instead of
  hanging the program.
- **`audio`/`notify` shell out honestly on Linux**
  (`aplay`/`paplay`/`notify-send`, direct process execution, no
  shell) and queue through the Android Java shell; unavailable
  output is `false`, never fake success.

## Sockets, streams, pinning, URL imports (since 3.3.0)

- **`socket` is raw, unencrypted TCP/UDP.** `socket.listen` and
  `socket.udpBind` bind all interfaces (dual-stack), so the
  port is reachable from other machines, not just localhost.
  Traffic is readable and modifiable on the network path; use
  `net`/`server` HTTPS for anything sensitive, and treat every
  received byte as untrusted input: bound your reads
  (`recv`/`recvFrom` take an explicit maximum), and keep
  timeouts on (30 s default) so a silent peer cannot hold your
  program forever. `import socket` is a compile error on
  WebAssembly.
- **`stream` follows the same path rules as `fs`.** It opens
  exactly the path you give it, truncates on `openWrite`, and
  buffers output until flush/close; it adds no sandbox.
- **`gc.pin` is unsafe like `ffi`.** It hands C a raw address
  into the Born heap. The address is valid only while pinned;
  C writing out of bounds or after the last `gc.unpin` can
  corrupt memory. Pinning is a lifetime tool, not a safety
  boundary.
- **Direct URL imports fetch, never execute.** Building a
  program with `import "https://github.com/user/repo"` runs
  the system `git` (argv list, never a shell; URLs and refs
  validated) to clone into the package cache on first build,
  then pins commit + SHA-256 in `born.lock`; later builds
  verify the pin before compiling and can run `--offline`.
  Fetching runs no package code — but compiling and running
  the program afterwards runs that package's code with your
  privileges, like any dependency. Pin a ref (`@v1.0.0`) for
  anything you ship, and review `born.lock` changes like code
  changes. The LSP never fetches.
- **`big`/`dec` inputs are bounded by memory, not by a digit
  cap** (except `big.pow`, which refuses results over
  1000000 digits). Parsing or multiplying attacker-controlled
  million-digit strings costs quadratic time; validate lengths
  at your boundary if that matters.

## Android APKs (since 3.1.0)

An Android APK contains a minimal Java host shell
(`com.born.BornActivity`, 13,624 bytes of prebuilt dex embedded
in the compiler) that hosts the Born ARM64 `libborn.so` over
JNI. The shell is host glue only — surface, touch, keys, and
the soft keyboard — and contains no app logic; the app code,
runtime, and GUI rendering are Born. It is the one piece of
non-Born code in an APK, stated plainly in LIMITATIONS.md and
`android-shell/README.md`, and its source is in the repo
(`android-shell/`) so it can be audited and the dex
regenerated (`android-shell/regen.sh`). The APK signing key
(`~/.born/android.key.pem`) is a self-signed development key:
protect it like any signing key, because whoever holds it can
sign updates your installed app will accept. HTTPS does not
work on Android yet and fails cleanly (above); do not send
secrets over plain HTTP from an Android build. Born Notes was device-tested on an OPPO A18 (UI and keyboard
working, no crash); other Android devices are not yet tested.
Since 3.2.0 the manifest also requests `POST_NOTIFICATIONS`
and the shell polls request files in app internal storage for
queued notifications/audio; that queue is not yet
device-verified.

## Language server (`born lsp`, since 2.9.0)

The server speaks LSP on stdio to the editor that launched it;
it opens no network listener and never fetches anything (package
imports resolve offline from `born.toml`/`born.lock`). Checking
a document reads the files it imports, with the same loader as
`born check`, and never executes program code. Message size,
header size, and JSON nesting/node caps bound hostile input
from a broken or malicious client; malformed messages get
protocol errors, not crashes. The VS Code extension spawns only
the configured `born` executable with the `lsp` argument.

## Package registry (`born add <name>`, since 2.14.0)

The registry is a single JSON index fetched over HTTPS with the
system `curl`/`wget` (TLS always verified; `file://` for a local
index, plain `http://` only to loopback). The index is untrusted
input: size-capped and strictly parsed, it can only name a git
URL, a ref, an optional monorepo subfolder, and an optional
SHA-256 — never a local path or a command. Adding by name writes
an ordinary git dependency into `born.toml`; `born.lock` then
pins the commit and file hash, builds verify the lock and never
re-read the index, and a registry `sha256` pin is verified at add
time with rollback on mismatch. A registry add also refuses to
replace an existing dependency from a different source.
Installing never runs package code (only `git` and the index
fetch run, always as argument lists). A package is still source
code compiled into your program: review it before adding.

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
