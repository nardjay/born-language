#!/usr/bin/env python3
"""Package the one-zip Born release: born-X.Y.Z.zip.

Layout (mirrors the 3.2.0 zip):
  README.md          install instructions per platform
  SHA256SUMS.txt     SHA-256 of every packaged binary
  windows/           born.exe (compiler), main.exe (sample)
  linux/             born (stage-2 compiler), main (sample)
  android/           main.apk (signed sample), main-android (ARM64 ELF)
  web/               born.wasm (playground compiler)
  docs/              tutorial, spec, stdlib reference, FAQ, ...
  examples/          runnable examples
  source/            full source tree (no zips, no scratch binaries,
                     no website/dist, no __pycache__)

Usage:
  python3 tools/package_release.py            # uses ./born-born2
  python3 tools/package_release.py --born ./born-born2

Binaries are built fresh into a staging dir; the zip is written
next to the repo root as born-X.Y.Z.zip and its size and
SHA-256 are printed. Nothing is uploaded or published.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

DOCS = [
    ("README.md", "README.md"),
    ("SPEC.md", "SPEC.md"),
    ("TUTORIAL.md", "TUTORIAL.md"),
    ("docs/TUTORIAL-FULL.md", "TUTORIAL-FULL.md"),
    ("docs/STDLIB.md", "STDLIB.md"),
    ("docs/FAQ.md", "FAQ.md"),
    ("LIMITATIONS.md", "LIMITATIONS.md"),
    ("CHANGELOG.md", "CHANGELOG.md"),
    ("ROADMAP.md", "ROADMAP.md"),
    ("STABILITY.md", "STABILITY.md"),
    ("SECURITY.md", "SECURITY.md"),
    ("CONTRIBUTING.md", "CONTRIBUTING.md"),
    ("LICENSE", "LICENSE"),
    ("android-shell/README.md", "android-shell-README.md"),
]

# Never packaged under source/.
EXCLUDE_DIRS = {".git", "__pycache__", "windows-proof", "dist"}
EXCLUDE_FILES = {
    "born", "born.exe", "born-born", "born-born2", "born-born3",
    "main", "main.exe", "demo.db", "demo.zip",
}


def version():
    for line in (ROOT / "src-born" / "main.born").read_text().splitlines():
        if "BORN_VERSION" in line and '"' in line:
            return line.split('"')[1]
    raise SystemExit("BORN_VERSION not found in src-born/main.born")


def run(cmd):
    print("+", " ".join(map(str, cmd)))
    subprocess.run([str(c) for c in cmd], check=True, cwd=ROOT)


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def root_readme(ver):
    return f"""# Born {ver}

Born is a programming language that is easy for humans and AI to
write, and stupidly fast to run. It compiles directly to native
machine code for Windows, Linux, and Android (ARM64), or to
WebAssembly for the browser. The compiler and runtime are
written in Born itself.

This zip is the complete {ver} release: ready-to-run binaries
for Windows, Linux, and Android, documentation, examples, the
full source tree, and the WebAssembly compiler. Nothing else
needs to be downloaded to write Born programs.

## What is in this zip

| Folder | Contents |
|--------|----------|
| `windows/` | `born.exe` (the compiler) and `main.exe` (sample program) for Windows x86-64 |
| `linux/` | `born` (the compiler) and `main` (sample program) for Linux x86-64 |
| `android/` | `main.apk` (signed sample APK, ARM64) and `main-android` (ARM64 ELF for an Android shell) |
| `docs/` | Tutorial, full tutorial, specification, standard library reference, FAQ, limitations, changelog, roadmap, stability, security, contributing |
| `examples/` | Runnable example programs, including `socket.born`, `stream.born`, `gc-pin.born`, and `big-dec.born` |
| `source/` | The full source tree: compiler (`src-born/`, `src/`), runtime (`runtime-born/`), tests, benchmarks, tools, editors, website |
| `web/` | `born.wasm`, the Born compiler compiled to WebAssembly (the playground compiler) |
| `SHA256SUMS.txt` | SHA-256 checksums of every packaged binary |

Verify the binaries after unzipping:

```sh
sha256sum -c SHA256SUMS.txt
```

## Install on Windows

1. Unzip this file anywhere, for example `C:\\born`.
2. Open a terminal in the `windows` folder and check:

```bat
born.exe --version
main.exe
```

You should see `Born {ver}`, then `hello Xay`, `45`, `55`.
3. Optional: add the `windows` folder to your `PATH` so `born`
   works from any folder.
4. Write `hello.born`:

```text
start
  out "hello, Born"
end
```

Compile and run it:

```bat
born build hello.born
hello.exe
```

Build for other targets from Windows:

```bat
born build hello.born --target linux
born build hello.born --target android
born build hello.born --target wasm
```

## Install on Linux

1. Unzip this file anywhere, for example `~/born`.
2. Open a terminal in the `linux` folder and check:

```sh
./born --version
./main
```

You should see `Born {ver}`, then `hello Xay`, `45`, `55`.
If the executable bit was lost while unzipping, restore it:
`chmod +x born main`.
3. Optional: add the `linux` folder to your `PATH`.
4. Write, compile, and run `hello.born` as above, then
   `./hello`.

Notes: programs that use the `net` module or
`server.listenTls` also use the system OpenSSL (`libssl.so.3`,
present on most systems); `gui` programs use `libX11.so.6`;
`audio`/`notify` use `aplay`/`paplay`/`notify-send` when
installed and return `false` honestly when they are not.
Plain programs have no library dependencies.

## Install on Android

The `android/` folder holds a sample app, not the compiler:
you build APKs with the Windows or Linux compiler above.

1. Copy `android/main.apk` to an ARM64 Android phone
   (Android 7.0 / API 24 or newer).
2. Open it with your file manager and allow installing apps
   from that source when Android asks.
3. The sample prints `hello Xay`, `45`, `55` (console output
   also mirrors to logcat, tag `Born`).

Build your own APK (no Android SDK, Gradle, or Kotlin needed):

```sh
born build hello.born --target android
```

That writes a signed `hello.apk`. The signing key is generated
once at `~/.born/android.key.pem` and reused so rebuilds
update in place. APKs request the `INTERNET` and
`POST_NOTIFICATIONS` permissions. HTTPS does not work on
Android yet (it fails cleanly; plain HTTP works).
`android/main-android` is the same sample as a plain ARM64
ELF for an Android shell (`--target android-console`).

## WebAssembly

`web/born.wasm` is the Born compiler itself compiled to
WebAssembly; the online playground runs it in your browser:
https://born-language.vercel.app/playground.html

Build a browser program from any desktop compiler:

```sh
born build hello.born --target wasm
```

That writes `hello.wasm` plus a host `hello.html`. On this
target `net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`/
`socket` are compile errors; `crypto`/`db`/`regex`/`zip`/
`csv`/`game`/`stream`/`big`/`dec` work on the virtual file
system.

## New in {ver}: sockets, streams, exact numbers, URL imports

- `socket`: raw TCP/UDP with timeouts, binary-safe data
  (no TLS; use `net`/`server` for HTTPS).
- `stream`: buffered file streams, line by line, every target.
- `gc.pin`/`gc.unpin`: pin a heap value for `ffi` pointers
  (UNSAFE, like `ffi`).
- Direct URL imports:
  `import "https://github.com/user/repo@v1.0.0"` in code,
  pinned in `born.lock`, offline after the first fetch.
- `big`/`dec` exact arithmetic, `math` statistics and
  formatting, `str` padding and grapheme clusters.
- `docs/STDLIB.md`: all 276 public functions with examples.
- GC heap is now 1 GiB (128 MiB on Android).

See `examples/socket.born`, `examples/stream.born`,
`examples/gc-pin.born`, `examples/big-dec.born`, and
`docs/SPEC.md` sections 3.3 and 10.22-10.25.

## Build from source

The `source/` folder is the full tree. With a C++17 compiler:

```sh
cd source
g++ -O2 -std=c++17 src/born.cpp -o born   # bootstrap compiler
./born build src-born/main.born -o born-born
python3 tests/run_tests.py --born ./born-born
```

## Documentation

Start with `docs/TUTORIAL.md`, then `docs/TUTORIAL-FULL.md`.
`docs/STDLIB.md` lists every library function with an example,
`docs/FAQ.md` answers common questions, `docs/SPEC.md` is the
complete reference, `docs/LIMITATIONS.md` states the limits
plainly, and `docs/CHANGELOG.md` records what changed.
Website: https://born-language.vercel.app
Source and issues: https://github.com/nardjay/born-language

Born is released under the MIT license (see `source/LICENSE`).
"""


def copy_source(stage):
    dest = stage / "source"
    for dirpath, dirnames, filenames in os.walk(ROOT):
        rel = Path(dirpath).relative_to(ROOT)
        dirnames[:] = [d for d in dirnames if d not in EXCLUDE_DIRS]
        if rel == Path("tools"):
            # Local cross-tooling downloads are not part of the repo.
            dirnames[:] = [d for d in dirnames
                           if not d.startswith(("zig-", "wine-"))
                           and d not in ("wineprefix", ".rt-tmp")]
        # website/dist is build output; website itself is source.
        if rel == Path("website"):
            dirnames[:] = [d for d in dirnames if d != "dist"]
        for name in filenames:
            if rel == Path(".") and (name in EXCLUDE_FILES
                                     or name.endswith(".zip")):
                continue
            if name.endswith(".pyc"):
                continue
            if rel == Path("tools") and name.endswith((".tar.xz", ".tar.gz")):
                continue  # local cross-tooling downloads
            src = Path(dirpath) / name
            out = dest / rel / name
            out.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, out)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--born", default=str(ROOT / "born-born2"),
                        help="stage-2 Born compiler (default ./born-born2)")
    args = parser.parse_args()
    born = Path(args.born).resolve()
    if not born.is_file():
        parser.error(f"compiler not found: {born}")
    ver = version()
    print(f"packaging Born {ver} with {born}")

    with tempfile.TemporaryDirectory(prefix="born-release-") as tmp:
        stage = Path(tmp)
        for d in ("windows", "linux", "android", "web", "docs"):
            (stage / d).mkdir()
        run([born, "build", "src-born/main.born", "--target", "windows",
             "-o", stage / "windows" / "born.exe"])
        run([born, "build", "examples/main.born", "--target", "windows",
             "-o", stage / "windows" / "main.exe"])
        shutil.copy2(born, stage / "linux" / "born")
        run([born, "build", "examples/main.born",
             "-o", stage / "linux" / "main"])
        run([born, "build", "examples/main.born", "--target", "android",
             "-o", stage / "android" / "main.apk"])
        run([born, "build", "examples/main.born",
             "--target", "android-console",
             "-o", stage / "android" / "main-android"])
        wasm = ROOT / "website" / "born.wasm"
        if not wasm.is_file():
            raise SystemExit("website/born.wasm missing; build it first: "
                             "./born-born2 build src-born/main.born "
                             "--target wasm -o website/born.wasm")
        shutil.copy2(wasm, stage / "web" / "born.wasm")
        for src, name in DOCS:
            shutil.copy2(ROOT / src, stage / "docs" / name)
        shutil.copytree(ROOT / "examples", stage / "examples")
        copy_source(stage)
        (stage / "README.md").write_text(root_readme(ver), encoding="utf-8")

        binaries = ["windows/born.exe", "windows/main.exe",
                    "linux/born", "linux/main",
                    "android/main.apk", "android/main-android",
                    "web/born.wasm"]
        sums = ["# SHA-256 of the prebuilt binaries in this release zip.",
                "# Verify: sha256sum -c SHA256SUMS.txt"]
        for rel in binaries:
            sums.append(f"{sha256(stage / rel)}  {rel}")
        (stage / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n")
        # The source tree carries the same sums file at its root.
        (stage / "source" / "SHA256SUMS.txt").write_text(
            "\n".join(sums) + "\n")

        out_zip = ROOT / f"born-{ver}.zip"
        count = 0
        with zipfile.ZipFile(out_zip, "w", zipfile.ZIP_DEFLATED,
                             compresslevel=9) as zf:
            for dirpath, _dirnames, filenames in os.walk(stage):
                for name in sorted(filenames):
                    full = Path(dirpath) / name
                    rel = full.relative_to(stage).as_posix()
                    info = zipfile.ZipInfo(rel)
                    info.external_attr = (0o755 if os.access(full, os.X_OK)
                                          else 0o644) << 16
                    info.compress_type = zipfile.ZIP_DEFLATED
                    zf.writestr(info, full.read_bytes())
                    count += 1
        print(f"wrote {out_zip} ({count} files, "
              f"{out_zip.stat().st_size} bytes)")
        print(f"sha256 {sha256(out_zip)}  {out_zip.name}")


if __name__ == "__main__":
    main()
