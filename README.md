# Born

![Born](assets/born-logo.svg)

Born is a programming language built to be easy for humans and AI to
write, and stupidly fast to run. It compiles directly to native
machine code — a Windows `.exe` or a Linux ELF executable on
x86-64, an Android APK or ARM64 ELF since 3.1.0 — or, since 2.7.0,
to a WebAssembly module that runs in a browser.
There is no interpreter and no transpiler; a Born program becomes a
native executable or a real `.wasm` module.

**Status:** Born 3.3.0, fully self-hosted (the compiler and the
runtime are both written in Born; see [Self-hosting](#self-hosting-born-2130)) · MIT license ·
Windows, Linux, Android (ARM64), and WebAssembly ·
[playground](https://born-language.vercel.app/playground.html) ·
[born-language.vercel.app](https://born-language.vercel.app) · [github.com/nardjay/born-language](https://github.com/nardjay/born-language)

## Contents

- [Quick start](#quick-start)
- [A first look](#a-first-look)
- [Features](#features)
- [Platform and limitations](#platform-and-limitations)
- [Namespaces, packages, and the registry (Born 2.8.0/2.14.0)](#namespaces-packages-and-the-registry-born-2802140)
- [HTTPS server and IPv6 (Born 2.10.0)](#https-server-and-ipv6-born-2100)
- [Unicode strings (Born 2.11.0)](#unicode-strings-born-2110)
- [Editor support: born lsp (Born 2.9.0)](#editor-support-born-lsp-born-290)
- [WebAssembly and the playground (Born 2.7.0)](#webassembly-and-the-playground-born-270)
- [Android (Born 3.1.0)](#android-born-310)
- [Library pack and FFI (Born 3.2.0)](#library-pack-and-ffi-born-320)
- [Sockets, streams, exact numbers, URL imports (Born 3.3.0)](#sockets-streams-exact-numbers-url-imports-born-330)
- [Debugger: born debug (Born 2.12.0)](#debugger-born-debug-born-2120)
- [Self-hosting (Born 2.13.0)](#self-hosting-born-2130)
- [Tests and benchmarks](#tests-and-benchmarks)
- [Documentation](#documentation)
- [Contributing and bug reports](#contributing-and-bug-reports)
- [Versioning](#versioning)
- [License](#license)

## Quick start

Prerequisites: the Born compiler binary (`born.exe` on Windows,
`born` on Linux). Download a release zip from
[GitHub Releases](https://github.com/nardjay/born-language/releases),
or build the compiler from source in one command (below). No
other installs are needed to write Born
programs. On Linux, programs that use the `net` module or
`server.listenTls` also use the system OpenSSL (`libssl.so.3`,
present on most systems); programs that use the `gui` module use
`libX11.so.6`. Plain HTTP server programs do not link OpenSSL.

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
(see [Self-hosting](#self-hosting-born-2130)). The full
walkthrough is [TUTORIAL.md](TUTORIAL.md). No install handy? The
[playground](https://born-language.vercel.app/playground.html) runs
the real Born compiler, compiled to WebAssembly, in your browser.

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

- Direct native code generation: Windows PE and Linux ELF on
  x86-64 from the same source, same semantics; since 3.1.0 also
  Android ARM64 (`--target android` writes a signed APK,
  `--target android-console` an ARM64 ELF — see
  [Android](#android-born-310) below). Since 2.7.0 also a
  WebAssembly target (`--target wasm`): a real `.wasm` module plus
  a small host `.html` page, with the same core semantics, garbage
  collector, and `try`/`fail` errors (see below for what the
  browser target does not support).
- `start/end`, `fun/ret`, `var/fix`, `if/else if/else`,
  `for` ranges and lists, `while`, `break/continue`.
- `int`, `float`, `bool`, `str`, `list T`, `map str T` (hash map,
  insertion-ordered keys), user `type` records,
  nested lists, string interpolation, `out`, `ask`.
- Multi-file programs: `import "helper.born"` shares functions,
  types, and constants across files, with clear errors for missing,
  circular, or duplicate definitions. Namespaced imports
  (`import "mathx.born" as mathx`, `pub` exports) and git/path
  packages (`born.toml`, `born add/install/search`, a JSON
  registry index, `born.lock` hashes)
  keep libraries from colliding — see below.
- Explicit error handling: `try/else`, `fail`, `lastError()`.
- Standard library by import: `fs` (files, byte-exact IO, paths,
  `fs.chmod`),
  `net` (HTTP and HTTPS with certificate verification, IPv6
  literals and AAAA/A fallback), `json`,
  `math`, `time`, `str` (split/join/trim/contains/replace/case/
  byte/char/slice/indexOf/repeat, plus UTF-8 code-point tools:
  charLen/charAt/codePointAt/charSlice/fromCodePoint/validUtf8/
  reverse/chars/indexOfChar), `os` (args, env, exit, stderr,
  cwd, `os.run`/`os.capture` direct process execution, no shell), `bit` (and/or/xor/not/shifts), `gc` (collector control and
  heap statistics; never required), `gui` (dark desktop window with
  label/button/input/checkbox/list widgets, row/col layout, BMP/PNG
  images, menus, timers, and a pixel canvas for 2D games, all in a
  poll-event loop; native Win32 on Windows, X11 on Linux,
  software-rendered on Android — see
  `examples/apps/gui-counter/` and `examples/apps/gui-paint/`), `thread` (real OS threads:
  spawn/join, mutexes, bounded int channels; per-thread errors,
  stop-the-world GC scans every thread's stack and registers),
  `server` (HTTP/1.1 and HTTPS server with keep-alive and strict
  size limits; dual-stack IPv6+IPv4 listeners, one thread per
  client — see `examples/apps/api-server/` and
  `examples/apps/https-server/`), and the 3.2.0 library pack:
  `crypto` (SHA-256/HMAC, OS random bytes, hex/base64), `db`
  (embedded persistent store), `regex`, `zip` (deflate write,
  CRC-verified read), `csv`, `audio`, `notify`, `game` math
  helpers, and `ffi` (UNSAFE native library calls — see below),
  and the 3.3.0 additions: `socket` (raw TCP/UDP), `stream`
  (buffered file streams), `big`/`dec` (exact big integers and
  decimals as strings), statistics and number formatting in
  `math`, padding and grapheme clusters in `str`, and
  `gc.pin`/`gc.unpin` for FFI pointers. Every public function
  (276) is documented with an example in
  [docs/STDLIB.md](docs/STDLIB.md), generated from the compiler's
  own signature table. `sort(list)` is built in.
  Together these are the tools a compiler written in Born needs;
  see `examples/selfhost-ready.born`.
- One-binary tooling: `born build`, `born check`, `born fmt`
  (canonical formatter, idempotent), `--json` machine-readable
  diagnostics for editors, CI, and AI, `born lsp`, a
  Language Server Protocol server (diagnostics, completion,
  hover, definition, symbols, formatting) written in Born, with
  a zero-dependency VS Code extension in `editors/vscode/`, and
  `born debug`, an interactive debugger (breakpoints including
  conditional and function breakpoints, step/next/finish,
  print/locals/globals, backtrace, source listing, runtime-error
  stops) plus `born build --debug` with `.bdbg` debug info.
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
born build main.born --target wasm     WebAssembly module + host page
born build main.born --target android  signed Android APK (ARM64)
born build main.born --target android-console
                                       ARM64 ELF for an Android shell
born check main.born                 check only, no executable
born fmt main.born                   format in the canonical style
born fmt --check main.born           report only
born check --json main.born          machine-readable diagnostics
born init [name]                     create born.toml and main.born
born add <name>[@version]            add a registry package and install it
born add <git-url>[@ref]             add a git dependency and install it
born add --path <dir>                add a local path dependency
born search [text]                   list registry packages matching text
born install [--offline]             resolve dependencies, write born.lock
born build                           build the manifest package
born build main.born --debug         debug build + main.bdbg debug info
born debug main.born                 interactive debugger
born lsp                             language server on stdio (LSP)
born --version
```

## Platform and limitations

| | |
|---|---|
| Targets | Windows x86-64 (`.exe`), Linux x86-64 (ELF), Android ARM64 (signed APK or ELF, since 3.1.0), WebAssembly (`.wasm` + host `.html`) |
| Not supported | macOS and 32-bit (for now, by decision); on wasm also `net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`/`socket` (compile error); on Android, HTTPS (fails cleanly — see below) |
| Memory | Garbage-collected heap, 1 GiB since 3.3.0 (128 MiB on Android; conservative mark-sweep, `import gc` for stats) |
| Strings | Byte strings; `len` counts bytes, UTF-8 passes through; `str.char*` counts Unicode code points (2.11.0) |
| HTTPS client | WinHTTP on Windows; system OpenSSL (`libssl.so.3`) on Linux; TLS 1.2+, verification always on, IPv6 literals + AAAA/A fallback; on Android HTTPS fails cleanly (no app-accessible `libssl`), plain HTTP works |
| HTTPS server | `server.listenTls(port, certFile, keyFile)`: SChannel on Windows, OpenSSL on Linux; TLS 1.2+, strong ciphers, ALPN `http/1.1` only; not on Android (same reason) |
| Non-goals | Classes/OOP, English-sentence syntax; no registry server (the registry is one JSON index file, git stays the distribution mechanism) |
| GUI | `import gui`: one dark window, label/button/input/checkbox/list, row/col layout, BMP/PNG images, menu bar, timers, pixel canvas, key/mouse events, poll model, main thread only; no dialogs or multiple windows yet; on Android it software-renders in the Java host shell (touch, hardware keys, soft keyboard; ASCII bitmap font) |
| Threads | `import thread`: OS threads (Linux pthreads, links `libc.so.6`; Windows CreateThread), mutexes, channels; shared-data races are the program's responsibility |
| Server | `import server`: HTTP/1.1 + HTTPS, dual-stack IPv6+IPv4 (or IPv6-only `listen6`/`listenTls6`), 16 KiB headers / 1 MiB body / 10 s timeouts / 30 s request deadline |

Full list, stated plainly: [LIMITATIONS.md](LIMITATIONS.md).
Windows output is verified under Wine; a run on a physical Windows
PC is still to do. Android APKs are structurally verified, the ARM64 console
target is qemu-tested, and Born Notes was tested on a real
OPPO A18: UI working, keyboard working, no crash (see
[Android](#android-born-310)).

## Namespaces, packages, and the registry (Born 2.8.0/2.14.0)

Libraries no longer collide. A namespaced import exports only its
`pub` declarations, through an alias:

```text
// mathx.born
pub fun describe(n int) str
  ret "mathx {n}"
end

fun helper(n int) int
  ret n * 2
end
```

```text
import "mathx.born" as mathx
import "textx.born" as textx

start
  out mathx.describe(21)
  out textx.describe(21)   // same name, different namespace
end
```

`mathx.helper(1)` is a compile error (private), as is an unknown
member. Functions, constants, variables, record types
(`mathx.Vec { x: 3, y: 4 }`, `list mathx.Vec`), and
`thread.spawn(mathx.worker, 1)` all work through the alias. A
module is its entry file plus the files it plain-imports; their
`pub` names are exported too. Plain `import "helper.born"` is
unchanged.

Packages are folders with a `born.toml`, depended on by registry
name, git URL (tag/branch/rev, optional `subdir` for a monorepo
folder), or local path, and imported by name — the package name
is the namespace:

```sh
born init myapp
born search math
born add mathx            # latest version, from the registry
born add mathx@1.0.0      # exactly this version
born add https://github.com/user/mathx@v1.0.0
born add --path ../textx
born install
born build
./myapp
```

The registry (2.14.0) is one JSON index file mapping names to
versions to git URLs/tags — no server, no account. The default
index is [`registry/index.json`](registry/index.json) in this
repository, fetched over HTTPS; `[registry] url` in `born.toml`
or `$BORN_REGISTRY` selects another index (any HTTPS host, a
`file://` local index, or loopback HTTP for development).
`born add <name>` resolves through the index and then writes an
ordinary git dependency into `born.toml`, so everything below
is unchanged; publishing is a pull request adding an index
entry (rules in [`registry/README.md`](registry/README.md)).
The seed `mathx`/`textx` entries point at the example packages
in `examples/packages/` (the index pins the `v3.0.0` tag) and
become installable from the default registry once that tag is
pushed.

`born install` fetches git dependencies into a cache
(`$BORN_CACHE`, else `~/.born/cache`) with the system `git` and
writes `born.lock` with each package's commit and a SHA-256 hash
of its files. Builds verify the lock before compiling and never
re-read the registry; `--offline` builds from the cache alone.
Installing never runs package code. A registry entry may pin a
`sha256`, verified at add time with rollback on mismatch, and a
registry add cannot silently replace an existing dependency
from a different source. Transitive dependencies resolve flat,
with a conflict error when two packages want different sources
for one name. See `examples/packages/` (two packages, one app)
and SPEC.md sections 3.2–3.4. Namespaces work on the wasm target
too; package imports need a file system, so they do not resolve
in the playground.

## WebAssembly and the playground (Born 2.7.0)

`born build hello.born --target wasm` writes `hello.wasm` and a
small host page `hello.html` beside it (with `-o name`, the module
is `name.wasm` unless the name already ends in `.wasm`, and the
host page takes the same base name). The module is real Born
compiled to WebAssembly — the same Born-written runtime core
(garbage collector, strings/lists/maps, `try`/`fail`, JSON) linked
in, with JavaScript as host glue only (stdout/stdin, clock, math,
and an in-memory virtual file system through `env` imports; SPEC.md
section 13.2). A hello-world module is 55,885 bytes. Both compilers
(the Born compiler and the C++ bootstrap) emit byte-identical
`.wasm` and host-page output for the same source, with one known
exception: compiling the compiler itself to wasm differs in 2
bytes between them (a pre-existing Born-lexer float-literal
rounding difference for `9223372036854775808.0`, off by 1 ulp; see
LIMITATIONS.md).

The [playground](https://born-language.vercel.app/playground.html)
is the proof at full size: `born.wasm` (6,615,903 bytes) is the
Born compiler itself compiled for the wasm target. It downloads
lazily on the first Run, compiles your source in the browser (a
hello program in about 272 ms, measured in browser/Node), and runs
the module it produced — nothing is sent to a server. It has
preset examples, a share link that encodes the code in the URL
hash, and a standard-input box that `ask` reads from.

Stated plainly, the wasm target is the console core of Born:
`net`, `gui`, `thread`, and `server` are not supported and fail at
compile time with an exact error such as
`module 'net' is not supported on the wasm target`. `fs`/`os` run
against the host's in-memory virtual file system (in the
playground it starts empty on every run; nothing touches your real
files), `os.name()` returns `"wasm"`, `ask` reads host stdin, and
`time.sleep` is a host busy-wait (the playground caps a single
sleep at 5 seconds). Recursion depth is limited by the host call
stack as well as Born's own shadow stack: very deep recursion ends
in the clean `runtime error: stack overflow`, exit code 1. There
is no worker isolation yet, so an infinite loop freezes the
playground tab until the browser stops it. Native Windows/Linux
builds keep the full language.

## Library pack and FFI (Born 3.2.0)

3.2.0 adds nine standard-library modules, all written in Born in
`runtime-born/libs.born` and wired into both compilers, the LSP,
and every target where they can honestly work:

- `crypto` — `sha256`, `sha256Bytes`, `hmac`, `randomBytes`
  (OS CSPRNG; fails clearly on WebAssembly, which has no host
  random source), `hexEncode`/`hexDecode`,
  `base64Encode`/`base64Decode` and byte variants. Hashing and
  encoding only; there is no cipher.
- `db` — an embedded persistent store with no C dependency:
  `open`/`put`/`get`/`has`/`delete`/`keys`/`count`/`tables`/
  `close`. Tables of binary-safe keys to binary-safe values in
  one CRC-checked file; every mutation rewrites through a temp
  file plus rename. A corrupt file fails clearly at `open`.
  Right for app data, not huge datasets (`put` is O(file size)).
- `regex` — `match`/`find`/`findAll`/`replace`/`split` with
  classes, ranges, anchors, groups, alternation, lazy repeats,
  and `\d\w\s` escapes. Byte-based, no captures, invalid
  patterns are catchable errors, and a step budget stops
  catastrophic patterns instead of hanging. Escape repeat
  braces in Born strings: `"a\{2,3}"`.
- `zip` — `write` (deflate), `list`, `read`, `has`. Reads
  stored and deflated archives from other tools, verifies
  CRC32, and rejects path-traversal entry names on write and
  read. No zip64/encryption/multi-disk.
- `csv` — `parse`/`write`/`parseLine`/`writeLine` with quoted
  fields, embedded commas/newlines/quotes, and CRLF handling.
- `audio` — `beep(freq, ms)` and `playWav(path)`. Windows uses
  `Beep`/`PlaySoundA`; Linux uses `aplay`/`paplay` when
  installed; an Android APK queues playback to the Java shell
  asynchronously. No output available means honest `false`,
  never fake success.
- `notify` — `show(title, body)`. Linux uses `notify-send`;
  Android APKs post a real notification through the shell
  (queued asynchronously). Windows has no honest one-call
  notification here and returns `false`.
- `game` — pure helpers: `clamp`, `lerp`, `distance`,
  `rectHit`, `circleHit`.
- `ffi` — **UNSAFE** foreign functions: `ffi.load(path)` loads a
  `.dll`/`.so`, then `callInt`/`callVoid`/`callStr` (integer/
  pointer arguments) or `callFloat` (`double` arguments) call C
  functions by name, with `ffi.cstr`/`ffi.freeCstr`/
  `ffi.readCstr` for C strings and `ffi.has`/`ffi.close` for
  the handle. Max 8 arguments; no variadic C functions, no
  struct-by-value, no callbacks, no mixed int+double lists.
  The library runs with full privileges and a wrong signature
  can crash the program — only load libraries you trust.

On WebAssembly, `crypto`/`db`/`regex`/`zip`/`csv`/`game` work
(`db`/`zip` on the virtual file system; `randomBytes` fails
clearly), while `audio`/`notify`/`ffi` are compile errors like
`net`/`gui`. Runnable samples: `examples/libs.born` and
`examples/ffi.born`. Exact rules: SPEC sections 10.13-10.21.

## Sockets, streams, exact numbers, URL imports (Born 3.3.0)

3.3.0 closes the production gaps around IO, exact arithmetic, and
package fetching. Everything below is written in Born, wired into
both compilers and the LSP, and documented function-by-function in
[docs/STDLIB.md](docs/STDLIB.md) (276/276 public functions, each
with a copy-paste example; the page is generated from the
checker's signature table and the examples are compile-checked).

- `socket` — raw TCP and UDP: `connect`/`listen`/`accept`/
  `send`/`recv`/`close`, `udpBind`/`sendTo`/`recvFrom` with
  `fromHost`/`fromPort`, `localPort` (port 0 picks a free port),
  and `setTimeout` (default 30 s, 0 waits forever). Data is a
  binary-safe string, NUL bytes included. A timeout is a
  catchable error; an empty `recv` means the peer closed. No TLS
  here — `net`/`server` do HTTPS. Windows, Linux, and Android;
  a compile error on WebAssembly, like `net`.
  Sample: `examples/socket.born`.
- `stream` — buffered file streams (64 KiB buffers):
  `openRead`/`openWrite`/`openAppend`, `readLine`/`readBytes`,
  `write`/`writeBytes`/`writeLine`, `flush`, `eof`, `close`.
  Read a large file a line at a time without loading it whole;
  CRLF is handled and `eof` separates an empty line from the
  end of file. Works on every target, including the WebAssembly
  virtual file system. Sample: `examples/stream.born`.
- `gc.pin(value)` / `gc.unpin(addr)` — pin a heap value (`str`,
  `list`, `map`, or record) so it survives `gc.collect()`, and
  get its data address as an `int` for `ffi` calls. Pinning is
  reference-counted; `gc.unpin` returns `false` for a bad or
  double unpin. UNSAFE like `ffi`: the address is only valid
  while pinned. Sample: `examples/gc-pin.born`.
- `big` and `dec` — exact arithmetic on decimal strings:
  `big.add/sub/mul/div/mod/cmp/pow/fromInt` for integers past
  2^63, and `dec.add/sub/mul/div/round/cmp` for money-safe
  decimals (`dec.add("0.1", "0.2")` is `"0.3"`, scale is
  preserved, division rounds half away from zero).
  Sample: `examples/big-dec.born`.
- `math` gains `gcd`/`lcm`, statistics (`sum`, `mean`, `median`,
  `variance`, `stddev`, `minOf`, `maxOf` over `list float`), and
  formatting (`fixed(x, decimals)`, `grouped(n)` with thousands
  separators). `str` gains `padLeft`/`padRight`/`center` and
  grapheme clusters (`graphemes`, `graphemeLen`,
  `graphemeSlice`) for user-perceived characters: flags, ZWJ
  emoji, skin tones, and combining marks stay together.
- Direct URL imports: `import "https://github.com/user/repo"`
  (optionally `@ref`, optionally `as alias`) in code. It is sugar
  over the package system, not a second one: the first
  `born build`/`born check` fetches the repo into the package
  cache with the system `git`, pins commit + SHA-256 in
  `born.lock` (beside the source when there is no `born.toml`),
  and later builds verify the pin and work `--offline` from the
  cache. Fetching never runs package code. The package name is
  the sanitized repo name and must match the fetched package's
  `born.toml` name, exactly like `born add <url>[@ref]`, which
  also still works. The editor/LSP never fetches: it tells you
  to run `born build` or `born check`.
- The GC heap grows from 512 MiB to 1 GiB (Android stays
  128 MiB). The compiler itself needed the headroom: with the
  larger runtime, self-hosting no longer fits in 512 MiB.
  Windows reserves the heap and commits on demand, so small
  programs do not carry a 1 GiB commit charge.

Exact rules: SPEC sections 3.3, 10.6, 10.9, and 10.22-10.25.

## Android (Born 3.1.0)

`born build main.born --target android` writes a signed APK
(ARM64, minSdk 24, targetSdk 34); `--target android-console`
writes a plain ARM64 ELF for an Android shell. The Born-written
compiler contains the ARM64 backend and the APK packager/signer
(binary manifest, stored ZIP with 16 KiB-aligned `.so`, JAR/v1 +
APK Signing Block v2), so no Android SDK, Gradle, or Kotlin is
needed at build time. The signing key is generated once at
`~/.born/android.key.pem` and reused so rebuilds update in place.

The APK host is a minimal Java Activity shell,
`com.born.BornActivity` (a `SurfaceView`, a hidden `EditText`,
and a KB toggle button; `classes.dex` is 13,624 bytes, prebuilt
and embedded in the compiler), hosting the Born ARM64
`libborn.so` over JNI. The Java is host glue only, like the
JavaScript in the WebAssembly playground: the app code, runtime,
GUI rendering (`ANativeWindow` software rendering, bitmap font),
compiler, and APK builder/signing are Born. The first Android
path was a pure-Born `NativeActivity` APK with no Java; it
crashed on the maintainer's OPPO A18 even as a minimal
diagnostic build, with the root cause not isolated, so the Java
shell is the default and NativeActivity remains only as a
builder option (`apkBuildEx(..., javaShell=false)`).
Maintainers can regenerate the dex with `android-shell/regen.sh`
(`javac` + `d8`); see [android-shell/README.md](android-shell/README.md).

On Android the full core, GC (128 MiB heap), `fs` in app
internal storage, threads, and plain-HTTP `net`/`server` work,
and `gui` software-renders with touch as the mouse; the shell
forwards hardware keys and the soft keyboard (the KB button
toggles the IME, characters and backspace reach GUI text
inputs). HTTPS still fails cleanly on Android — there is no
app-accessible `libssl` and Born bundles no TLS stack yet —
while plain HTTP works, and the GUI bitmap font is ASCII. The
C++ bootstrap compiler cannot build the Android target; the
Born-written compiler does. Since 3.2.0 the manifest also
requests `POST_NOTIFICATIONS`, and the shell polls request
files for `notify.show` and `audio` playback queued by the
runtime (asynchronous; not yet device-verified).

Verification, honestly: the ARM64 console target passes the
program test cases under `qemu-aarch64` (129 of 130 applicable;
see CHANGELOG.md), stage 2 == stage 3 is byte-identical,
`apksigner` v2 verifies the diagnostic and Born Notes APKs,
`aapt2` badging and `dexdump` show the expected package and
`BornActivity` natives, and the `.so` exports the five JNI entry
points plus the legacy `onCreate`. Physical-device proof:
Born Notes was installed and opened on the maintainer's OPPO
A18; the UI works and the soft keyboard works, with no crash.

## HTTPS server and IPv6 (Born 2.10.0)

`import server` now serves HTTPS with the same API as plain HTTP:

```text
import server
import thread

fun handle(client int) int
  while server.next(client)
    server.respond(client, 200, "text/plain", "hello over TLS")
  end
  server.closeClient(client)
  ret 0
end

start
  var srv = server.listenTls(8443, "cert.pem", "key.pem")
  while true
    var client = server.accept(srv)
    thread.detach(thread.spawn(handle, client))
  end
end
```

`server.listenTls(port, certFile, keyFile)` loads a PEM certificate
chain (leaf first) and an unencrypted PEM private key; bad paths,
invalid PEM, and cert/key mismatch are clear catchable errors.
TLS is the OS stack — OpenSSL on Linux, SChannel on Windows —
TLS 1.2 or newer, strong ciphers by default, ALPN `http/1.1`
only. The handshake runs in the handler thread on the first
`server.next` with a 10-second deadline, so garbage, plain HTTP
to a TLS port, and slow-loris clients are rejected without
blocking the acceptor; keep-alive and chunked bodies then behave
exactly as on HTTP. A complete sample with self-signed
certificate instructions is in `examples/apps/https-server/`.

IPv6 works on both sides: `server.listen`/`listenTls` bind
dual-stack IPv6+IPv4, `server.listen6`/`listenTls6` bind IPv6
only, and `net.get`/`net.post` accept bracketed literals
(`https://[::1]:8443/`) and resolve hostnames AAAA-first with
IPv4 fallback.

## Unicode strings (Born 2.11.0)

Strings stay byte strings — `len(s)`, `s[i]`, `str.byte`, and
`str.slice` count bytes, and the byte tools match byte sequences
exactly — and 2.11.0 adds UTF-8 code-point tools on top:

```text
import str

start
  var text = "Welcome 😀 ñ"
  out len(text)              // 15 bytes
  out str.charLen(text)      // 11 characters
  out str.charAt(text, 8)    // 😀
  out str.charSlice(text, 0, 7)
  out str.reverse("ab😀é")
  out str.upper("café ñandú")  // CAFÉ ÑANDÚ
  out str.validUtf8(text)
end
```

`str.charLen`, `str.charAt`, `str.codePointAt`, `str.charSlice`,
`str.fromCodePoint`, `str.validUtf8`, `str.reverse`, `str.chars`,
and `str.indexOfChar` decode UTF-8 code points. A character
there is one code point: combining marks count separately.
Since 3.3.0 `str.graphemes`/`str.graphemeLen`/
`str.graphemeSlice` count user-perceived characters instead
(flags, ZWJ emoji, combining marks stay together). There is no
normalization or locale handling.
The `char*` tools require valid UTF-8 — invalid bytes are a
catchable runtime error naming the function and byte offset
(`str.charLen: invalid UTF-8 at byte 5`), never silently
replaced; `str.validUtf8` tests first. `str.upper`/`str.lower`
now map ASCII and Latin-1 letters (À-Þ <-> à-þ, except ×/÷; ß
and ÿ unchanged) and never fail: invalid bytes pass through, as
before. That Latin-1 mapping is the one intentional behavior
change: `str.upper("café")` was `"CAFé"`, now `"CAFÉ"`. JSON
`\u` escapes including surrogate pairs, files, HTTP bodies, and
interpolation round-trip emoji, accented Latin, and CJK text unchanged.
Exact rules: SPEC section 10.6.

## Editor support: born lsp (Born 2.9.0)

`born lsp` runs a Language Server Protocol server on stdio,
implemented in Born as part of the compiler: diagnostics from
the real checker as you type (unsaved buffer, imports resolved
relative to the real file, package imports offline from
`born.toml`/`born.lock`), completion (keywords, standard
library members, namespace/package `pub` names, record fields,
locals), hover, go-to-definition across plain/namespace/package
imports, document symbols, and `born fmt` formatting. Positions
are UTF-16 by default (UTF-8 for clients that offer only that),
converted exactly through multi-byte text. The C++ bootstrap
delegates `born lsp` to a Born-built compiler beside it or
`$BORN_LSP_COMPILER`, and otherwise says how to build one; the
shipped `born.exe` runs it directly.

For VS Code, [`editors/vscode/`](editors/vscode/) has syntax
highlighting, snippets, and a zero-dependency client (no npm, no
build step): copy the folder to `~/.vscode/extensions/born-3.2.0`
and reload. Any other LSP client can run `born lsp` the same
way. Rules and limits: SPEC section 13.3.

## Debugger: born debug (Born 2.12.0)

`born debug main.born` runs your program under an interactive
debugger. It stops at the first statement so you can set
breakpoints, then `run`:

```text
$ born debug examples/debug.born
Stopped: entry (type 'help' for commands; set breakpoints, then 'run') at examples/debug.born:21 in start
=> 21  var total = 0
(born-debug) break 23
Breakpoint 1 at examples/debug.born:23
(born-debug) run
Stopped: breakpoint 1 at examples/debug.born:23 in start
=> 23  total = add(total, i)
(born-debug) print total
total = 0
(born-debug) step
Stopped: step at examples/debug.born:16 in add
=> 16  var sum = a + b
(born-debug) locals
a (int) = 0
b (int) = 1
(born-debug) bt
#0 add at examples/debug.born:16
#1 start at examples/debug.born:23
(born-debug) continue
```

Breakpoints hit before the line executes and can be a line,
`file:line`, a function name, or conditional
(`break 23 if i == 3`; preset with `--break` or the
`BORN_DEBUG_BREAKS` environment variable). Commands: `break`,
`breakpoints`, `delete`, `clear`, `run`/`continue`, `step`
(into), `next` (over), `finish`, `print <expr>` (variables,
arithmetic, fields, indexing, `len`/`str`/`int`/`float`/`has`/
`keys`; no program function calls), `locals`, `globals`,
`backtrace`, `list`, `frame`, `help`, `quit`. An uncaught
`fail` or checked runtime error stops in the debugger with the
failing frame inspectable. The prompt runs inside the program
process (like Python's `pdb`) and shares stdin/stdout with the
program; end of input detaches and runs to completion.

`born build main.born --debug` writes an instrumented
executable plus `main.bdbg` JSON debug info (site table with
file/line/function/kind and each variable's name, type, scope,
and location; the same table and the source are embedded in
the executable). Debug builds skip the optimizer so stepping
matches the source; release builds are unchanged in size and
speed. The debugger is written in Born; the C++ bootstrap
delegates `born debug` and `build --debug` to a Born-built
compiler exactly like `born lsp`, so both entry points produce
byte-identical debug executables and `.bdbg` files. Rules and
limits: SPEC section 13.4 and LIMITATIONS.md.

## Self-hosting (Born 2.13.0)

The Born compiler and the Born runtime are both written in Born.
`src-born/` holds the whole compiler — lexer, parser, checker,
loader, optimizer, assembler, code generator, WebAssembly backend
(`src-born/wasm.born`), ARM64 Android backend and APK
packager/signer (`src-born/android.born`, `src-born/apk.born`),
package manager (`src-born/package.born`),
formatter, language server (`src-born/lsp.born`), and CLI
(about 25,500 lines of Born, plus generated runtime data) — and
`runtime-born/` holds the whole runtime (about 16,800 lines:
garbage collector, strings/lists/maps, fs, net including HTTPS via
the OS TLS stack, json, math/time, os, gui widgets/layout/images/menus/timers/canvas (Win32/X11/Android), threads and the HTTP/HTTPS server,
the Android platform layer (`platform-android.born`) and
the WebAssembly platform layer (`platform-wasm.born`, entered via
`main-wasm.born`: core + fs/os + json only),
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
they must run with almost no stack or before any Born frame),
the operating system's own libraries (OpenSSL on Linux,
WinHTTP/Winsock/kernel32 on Windows) for TLS and OS services,
and — in an Android APK only — the minimal Java host shell
(`com.born.BornActivity`, 13,624 bytes of dex; host glue like
the playground's JavaScript, with all app code, runtime, and
GUI rendering in Born; see [Android](#android-born-310)).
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
| stage 1 `born-born` (built by C++) | 9,789,256 | `54f3f9bbd559f7d0edeafebc2dfd2b37fcbc6bffdd4bb16c2358e355fe9f1d9d` |
| stage 2 `born-born2` (built by stage 1) | 9,771,848 | `96f5a9dcadd9cfd3a35eae0f6df6a3e925edef0d4c65d0492502e08bcc3b71c3` |
| stage 3 `born-born3` (built by stage 2) | 9,771,848 | `96f5a9dcadd9cfd3a35eae0f6df6a3e925edef0d4c65d0492502e08bcc3b71c3` |
| Windows `born.exe` (built by stage 2) | 10,293,760 | `11ef4b0e35e644850eea3aedc09e1d40c8fce7a980d155fa3ef65e908fb4728e` |
| WebAssembly `born.wasm` (compiler, built by stage 2) | 12,370,636 | `734db0ea46a50517f927c24d1df4ab62f566a65973503383a1b08ce8ee69cd8c` |

Stage 1 and stage 2 are nearly the same size since 2.6.0: the
generated runtime data is hex-encoded string chunks decoded by
the compiler for the selected target, instead of int-list
literals that cost an AST node and a data slot per byte. The
compiler grew from about 2.4 MB to about 3.2 MB in 2.7.0 because
it now also carries the WebAssembly backend and the wasm runtime
chunks. The Windows compiler was verified under Wine in earlier
releases (`--version`, compiling and running
`examples/main.born`, and compiling the whole Born compiler under
Wine to a byte-identical `born-born.exe`); the 3.0.0 `born.exe`
above is built the same way by stage 2 and was verified under
Wine (`--version`, running `examples/main.born`, and the
`gui-paint` sample driven through its menus into the bounce game
with synthetic mouse events, screenshot in
`examples/apps/gui-paint/`); the 3.3.0 `born.exe` above was
verified under Wine the same way, including compiling and
running the socket/stream/gc-pin/big-dec examples and TCP
accept/recv timeouts. A run on a physical
Windows PC is still to do. The wasm compiler above is the
playground's `born.wasm`: it compiles a hello program in the
browser/Node in about 272 ms and the output runs.

Compile speed, C++ bootstrap vs self-hosted stage 2 (median of
11 for the fib program, AMD EPYC Linux VM, 3.0.0). The Born compiler is
slower to compile than the C++ bootstrap — it hex-decodes the
embedded runtime tables on every build, and those tables grew
with the gui/thread/server/wasm runtime data — but small programs
still compile in tens of milliseconds, and compiling the fib
program is still about 0.20x the time of `gcc -O2` (114.58 ms
in the 3.0.0 benchmark run):

| Compile | C++ bootstrap | Born (stage 2) | Born/C++ |
|---|---:|---:|---:|
| `benchmarks/fib.born` | 7.43 ms | 22.37 ms | 3.0x |
| whole compiler (`src-born/main.born`) | — | 2.34 s | — |

Both compilers implement the same recursion optimizations and
pass the same 284 tests (283 passed, 1 environment-skipped UDP case in the build sandbox). For `benchmarks/fib-input.born` they emit a
byte-identical executable.

## Tests and benchmarks

```sh
python3 tests/run_tests.py          # full suite (programs, errors, tooling)
node tools/run_wasm_tests.mjs       # program cases on the wasm target
python3 benchmarks/run_benchmarks.py
```

284 tests run with both the C++ bootstrap compiler and the
self-hosted Born compiler (173 program cases with exact expected
output, including multi-file and namespace cases, 61 compile-error
cases, 6 server integration tests, 22 package-manager tests, 4
formatter/JSON tooling tests, 3 library interop tests
(Python `zipfile` <-> Born `zip`, `db` persistence across runs,
and `ffi` calls into a C shared library built by the runner),
8 scripted debugger sessions,
and 7 LSP protocol tests; 173 + 61 + 6 + 22 + 4 + 3 + 8 + 7 = 284; 283 pass and the UDP loopback case is probe-skipped where the sandbox blocks UDP), including
multi-file, namespace,
package install/lock/offline and registry search/add, error-handling, string-tool,
local HTTPS cases (trusted and untrusted certificates), and
Born HTTPS/HTTP server integration tests (verified TLS over
IPv4/IPv6, keep-alive/chunked parity, hostile inputs, dual-stack
and IPv6-only listeners, concurrent load). On the
WebAssembly target, all 139 applicable program cases pass
under Node with `node --stack-size=4096` (one deep-recursion
case needs the larger host stack); 34 cases importing
`net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`/`socket` or using
`os.run`/`os.capture` are skipped
(unsupported on wasm), and the one default-stack failure is a
deep-recursion case that exceeds Node's default host stack (see
LIMITATIONS.md). The compiler is also
fuzz-tested with `python3 tools/fuzz.py` (600 cases clean per
compiler in 3.3.0, seed 20270101, under both compilers), plus an 800-case
UTF-8 fuzz against Python's strict decoder as oracle (validity,
character counts, code points, and error offsets all matched). CI runs on GitHub Actions
(`.github/workflows/ci.yml`) on Linux and Windows on every push
to the GitHub repository; the first green run was 2027-01-02.

Native benchmarks measured for 3.0.0 (the latest published
native benchmark run; 3.1.0 added the Android target and 3.2.0
adds the library pack and FFI; neither republishes
x86-64 numbers) on an AMD EPYC Linux VM,
median of 11 interleaved whole-process runs, fair workloads (size
from stdin so nothing is pre-computed, outputs verified); method
and full tables (including C++ and the constant-size rows) in
[benchmarks/RESULTS.md](benchmarks/RESULTS.md). The VM quantizes
short runs into roughly 16 ms slices, so treat the last digits as
noise:

| Workload | Born 3.0.0 (measured) | C (`gcc -O2`) | Born/C |
|---|---:|---:|---:|
| fib(32), n from stdin | 1.53 ms | 7.66 ms | 0.20x |
| loop sum 50M, n from stdin | 16.05 ms | 32.12 ms | 0.50x |
| nested loops 3000x3000 | 15.86 ms | 15.86 ms | 1.00x |
| call-heavy 20M calls | 164.70 ms | 164.75 ms | 1.00x |
| list push/sum 2M | 16.22 ms | 32.31 ms | 0.50x |
| string building | 32.25 ms | 164.63 ms | 0.20x |
| record access 1M | 64.75 ms | 64.57 ms | 1.00x |
| empty program startup | 1.39 ms | 1.45 ms | 0.96x |
| compile the fib program | 8.07 ms | 114.58 ms | 0.07x |

The one losing row is the constant-size loop10m kept for
continuity: 3.54 ms vs C 1.49 ms (2.37x), because gcc evaluates
the known-at-compile-time sum during compilation and emits the
constant, while Born executes the loop. It is a
compiler-optimization comparison, not loop throughput; the fair
loop-input row above is the throughput comparison. Record access
is parity (64.75 vs 64.57 ms is inside VM slice noise).

Stated plainly: in that 3.0.0 run Born is at or ahead of C/C++ on every fair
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
growth is back at arena speed, and string building is much
faster (reuse beats fresh pages). In exchange, a 42M-allocation stress program with
about 82 KB live holds its heap flat at about 8.5 MiB (8.1 MiB
RSS) where the arena died out-of-memory at 512 MiB RSS. Small
programs are about 25-34 KB (empty 25,688 bytes; fib 29,784); programs using `net` on Linux also
link `libssl.so.3`, and programs using `gui` link `libX11.so.6`
(the sample GUI counter is about 41 KB on Linux, 37 KB as a
Windows GUI-subsystem `.exe`). Console programs carry no GUI
runtime code: the split runtime only links what a program uses.

## Documentation

| Document | What it is |
|---|---|
| [born-language.vercel.app](https://born-language.vercel.app) | Website: tutorial, spec, examples, download, and the WebAssembly [playground](https://born-language.vercel.app/playground.html) (source in [website/](website/)) |
| [TUTORIAL.md](TUTORIAL.md) | Learn Born end to end (humans and AI) |
| [docs/STDLIB.md](docs/STDLIB.md) | Every standard library function (276), generated from the checker signatures, each with an example |
| [docs/FAQ.md](docs/FAQ.md) | Common questions: install, targets, packages, errors, limits |
| [SPEC.md](SPEC.md) | Complete language reference (authoritative) |
| [LIMITATIONS.md](LIMITATIONS.md) | Known limits and boundaries |
| [STABILITY.md](STABILITY.md) | The 3.x stability promise: semver, breaking changes, deprecation, support window |
| [SECURITY.md](SECURITY.md) | What Born protects, and what it does not |
| [ROADMAP.md](ROADMAP.md) | What is done, what is next, with status |
| [CHANGELOG.md](CHANGELOG.md) | Release history |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Build/test/benchmark the compiler |
| [android-shell/README.md](android-shell/README.md) | The minimal Java Android host shell: why it exists, the JNI contract, regenerating the dex |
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

Since 3.0.0 Born carries a written stability promise:
[STABILITY.md](STABILITY.md). In short: semantic versioning, no
editions; within 3.x a program that compiles keeps compiling
with the same meaning; breaking syntax, standard-library, CLI, or
package-format changes wait for a major version with a migration
note in [CHANGELOG.md](CHANGELOG.md); deprecations are announced
in a minor release and removed at the next major at the earliest.
Supported platforms are Windows x86-64, Linux x86-64, Android
ARM64 (since 3.1.0; device-tested on an OPPO A18), and the
WebAssembly console core; only the latest 3.x release receives
fixes (one maintainer — see STABILITY.md for the honest support
window). 2.0.0 was a major bump because the compiler became
self-hosted and per-file module imports were enforced in both
compilers; 3.0.0 is a major bump so the stability promise starts
clean, with no language change from 2.14.0.

## License

Born is released under the MIT license. See [LICENSE](LICENSE).
