# Born FAQ

Short answers to common questions. The authoritative reference is
[SPEC.md](../SPEC.md); every library function is in
[STDLIB.md](STDLIB.md); known limits are in
[LIMITATIONS.md](../LIMITATIONS.md).

## What is Born?

A programming language that compiles directly to native machine
code (Windows `.exe`, Linux ELF, Android APK/ARM64 ELF) or to a
WebAssembly module. No interpreter, no transpiler. The compiler
and the runtime are both written in Born (self-hosted); a small
C++ bootstrap compiler builds the first stage from source.

## How do I install it?

Download the release zip for your platform from GitHub Releases,
unzip it, and put `born` (`born.exe` on Windows) on your PATH.
Or build from source with a C++17 compiler:
`g++ -O2 -std=c++17 src/born.cpp -o born`. Then
`born build hello.born` and run the output. The website
playground runs the real compiler in your browser if you want to
try Born with no install.

## Which platforms are supported?

Windows x86-64, Linux x86-64, Android ARM64 (signed APK or
console ELF), and WebAssembly (browser/console core). macOS and
32-bit are not supported, by decision for now. On WebAssembly,
`net`, `gui`, `thread`, `server`, `audio`, `notify`, `ffi`, and
`socket` are compile errors; `stream`, `big`, `dec`, and the rest
of the library work on the virtual file system. On Android,
HTTPS fails cleanly (no app-accessible OpenSSL); plain HTTP
works.

## How fast is it?

Born compiles to native code with an optimizer (inlining, tail
calls, CSE, register allocation, an inline allocation fast path)
and a split runtime, so programs carry only the runtime parts
they use. Benchmarks against C/C++ with method and reproduction
commands are in [benchmarks/RESULTS.md](../benchmarks/RESULTS.md);
rerun them with `python3 benchmarks/run_benchmarks.py`.

## How do errors work?

Compile errors name the file, line, and column, show the source
line with a caret, and suggest fixes (did-you-mean). At runtime,
library failures record `lastError()` and unwind inside
`try ... else err ... end`; outside `try` they return a sentinel
(`false`, `""`, an empty list, `-1`). A plain "no" answer (for
example `fs.exists` of a missing file) returns `false` and
clears `lastError()`. `fail "message"` raises your own error.
`born check --json` emits machine-readable diagnostics for
editors and CI.

## How do packages work?

A package is a folder with `born.toml`. Dependencies are git
URLs or local paths, resolved flat and transitively, fetched
with the system `git` into a cache (`$BORN_CACHE` or
`~/.born/cache`), and pinned by commit + SHA-256 in `born.lock`.
`born add <name>[@version]` resolves through a JSON registry
index; `born add <git-url>[@ref]` and `born add --path <dir>`
add dependencies directly; `born install` resolves and writes
the lock; builds verify the lock and work `--offline` from the
cache. Installing never runs package code.

Since 3.3.0 you can also import a git URL directly in code:

```born
import "https://github.com/user/repo@v1.0.0"

start
  out repo.hello()
end
```

The first `born build`/`born check` fetches and pins it in
`born.lock` (beside the source when there is no `born.toml`);
later builds verify the pin and work offline. The package name
is the sanitized repo name and must match the fetched package's
`born.toml` name. The editor never fetches.

## How do I read a large file?

Use `import stream`: `stream.openRead(path)`, then
`stream.readLine(r)` until `stream.eof(r)`. It is buffered
(64 KiB), so line-by-line reading is fast and memory stays flat.
`fs.read` loads a whole file; use it for small files.

## How do I talk to a raw TCP or UDP peer?

Use `import socket`: `socket.connect(host, port)`,
`socket.send`/`socket.recv`, `socket.listen`/`socket.accept`
for servers, and `socket.udpBind`/`socket.sendTo`/
`socket.recvFrom` for UDP. Data is a binary-safe string.
Timeouts default to 30 seconds (`socket.setTimeout(id, 0)`
waits forever); a timeout is a catchable error, and an empty
`recv` means the peer closed. There is no TLS in `socket`; use
`net`/`server` for HTTPS.

## How do I do exact money or big-integer math?

Use `import dec` for decimals as strings
(`dec.add("0.1", "0.2")` is `"0.3"`) and `import big` for
arbitrary-precision integers (`big.pow("2", 100)`). Values are
decimal strings, so they print exactly and round-trip through
files and JSON. `math.fixed(x, decimals)` and
`math.grouped(n)` format numbers for display.

## Can Born call C libraries?

Yes, with `import ffi` — and it is UNSAFE by design: you load a
`.dll`/`.so` and call functions by name with int/pointer or
double arguments. A wrong signature can crash the program, and
the library runs with full privileges. Only load libraries you
trust. `gc.pin(value)` gives you a stable data address for a
Born string/list/map/record to pass to C; `gc.unpin(addr)`
releases it. The address is only valid while pinned.

## Is there a garbage collector? Do I manage memory?

Yes: a conservative non-moving mark-sweep collector. Cycles are
collected and long-running allocating programs run in bounded
memory. The heap is 1 GiB (128 MiB on Android) since 3.3.0.
`import gc` exposes statistics and `gc.collect()`; you never
have to call them.

## What are the honest limits?

No classes/OOP, no macOS/32-bit, no closures as values (threads
take a bare function name), max 8 parameters, byte strings
(UTF-8 tools are explicit), GUI is one window with a poll loop,
Android HTTPS does not work yet, and the ecosystem is young (no
package server; the registry is one JSON index). The full list,
stated plainly, is [LIMITATIONS.md](../LIMITATIONS.md), and
[ROADMAP.md](../ROADMAP.md) says what is next.

## How stable is the language?

Since 3.0.0 Born carries a written stability promise
([STABILITY.md](../STABILITY.md)): semantic versioning, and
within 3.x a program that compiles keeps compiling with the
same meaning. Breaking changes wait for a major version with a
migration note in [CHANGELOG.md](../CHANGELOG.md).

## Where do I report bugs?

GitHub issues on the Born repository. Include the Born version
(`born --version`), your operating system, the smallest `.born`
program that shows the problem, the exact command, and the full
output. `born check --json` output helps too.
