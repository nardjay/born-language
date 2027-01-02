# Born 3.3.0 release notes

Sockets, streams, exact numbers, URL imports, complete docs.

## Highlights

- **`socket`** — raw TCP/UDP with timeouts and binary-safe data
  (Windows/Linux/Android; compile error on WebAssembly).
- **`stream`** — buffered file streams: read a large file a
  line at a time in flat memory, every target including the
  WebAssembly virtual file system.
- **`gc.pin` / `gc.unpin`** — pin a heap value so it survives
  collection and pass its address to C through `ffi` (UNSAFE,
  like `ffi`).
- **Direct URL imports** —
  `import "https://github.com/user/repo@v1.0.0"` in code,
  fetched once into the package cache, pinned by commit +
  SHA-256 in `born.lock`, offline afterwards. Fetching never
  runs package code.
- **`big` / `dec`** — exact big-integer and decimal arithmetic
  on strings; `math` statistics and formatting; `str` padding
  and grapheme clusters.
- **Complete standard-library reference** — `docs/STDLIB.md`
  documents all 276 public functions with an example each,
  generated from the compiler's signature table; every example
  is compile-checked. New `docs/FAQ.md`.
- **GC heap 512 MiB -> 1 GiB** (Android stays 128 MiB; Windows
  commits on demand).
- Benchmark reproduction in one command:
  `python3 benchmarks/run_benchmarks.py --json-out base.json`
  then `--compare base.json` to diff a later run.

Full detail: CHANGELOG.md (3.3.0 entry), SPEC.md sections 3.3
and 10.22-10.25, LIMITATIONS.md.

## Assets

One zip is the complete release:

| Asset | Contents |
|---|---|
| `born-3.3.0.zip` | `windows/` (`born.exe`, `main.exe`), `linux/` (`born`, `main`), `android/` (`main.apk`, `main-android`), `web/` (`born.wasm`), `docs/`, `examples/`, `source/` (full tree), root `README.md` with install instructions per platform, `SHA256SUMS.txt` |

SHA-256 of every packaged binary is recorded in
`SHA256SUMS.txt` inside the zip; the zip's own SHA-256 is
published with the release asset. Verify after unzipping:

```sh
sha256sum -c SHA256SUMS.txt
```

Linux note: programs that use the `net` module or
`server.listenTls` use the system OpenSSL (`libssl.so.3`);
`gui` programs use `libX11.so.6`. Plain programs have no
library dependencies.

## Proof

- 283 passed, 0 failed, 1 skipped (284 tests) under both
  compilers; the skipped case is UDP loopback, blocked by the
  build sandbox at the OS level.
- Fuzz: 600 cases clean per compiler.
- WebAssembly: 139/139 applicable program cases under Node
  with `--stack-size=4096` (34 skipped).
- Self-hosting: stage 2 == stage 3 byte-identical.
- Windows `born.exe` verified under Wine (version,
  compile+run of the main/socket/stream/gc-pin/big-dec
  examples, TCP accept/recv timeouts). Not yet run on a
  physical Windows PC.
- Android APK verified structurally (`apksigner` v2, `aapt2`
  badging, JNI exports). The new socket/stream paths are not
  yet device-verified.
- Benchmarks rerun with no regression
  (benchmarks/RESULTS.md).

## Honest limits

Raw sockets have no TLS (use `net`/`server` for HTTPS).
`gc.pin` is unsafe like `ffi`. `big`/`dec` are exact schoolbook
arithmetic, not cryptography. Statistics are population
statistics. Grapheme clusters are a practical UAX #29 subset.
Direct URL imports require the package name to match the
sanitized repo name, and the editor never fetches. See
LIMITATIONS.md for the full list.
