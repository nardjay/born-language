# Born Guide

Born is easy to write and fast to run. This guide is the short path:
install Born, write a small program, make a window app, then build an
Android APK. Copy the code, run it, change it.

You do not need to learn everything at once. Stop after any step and
you already have a working program. The long tour of every feature
is in [docs/TUTORIAL-FULL.md](docs/TUTORIAL-FULL.md).

## 1. Install Born

Download a release zip from
[GitHub Releases](https://github.com/nardjay/born-language/releases),
unzip it, and use the `born` program inside it (`born.exe` on
Windows). Or try Born first in the
[playground](https://born-language.vercel.app/playground.html) — no
install, it runs in your browser.

Check that Born works:

```text
born --version
```

You should see a version like `Born 3.3.0`.

That is the whole install. Born is one program. You do not need
Node, Python, Java, or an SDK to write Born programs.

## 2. Hello, Born

Make a file named `hello.born`:

```text
start
  out "hello, Born"
end
```

Build and run it:

```text
born build hello.born
```

On Windows, run `hello.exe`. On Linux, run `./hello`. Output:

```text
hello, Born
```

Three rules explain most of Born:

- Your program runs inside `start ... end`.
- Every block closes with `end`.
- There are no semicolons. `out` prints a line.

## 3. Variables and functions

```text
fun double(n int) int
  ret n * 2
end

start
  var name = "Xay"
  var age = 20
  age += 1
  out "hello {name}, age {age}"
  out double(21)
end
```

Output:

```text
hello Xay, age 21
42
```

- `var` makes a variable you can change.
- `fix` makes a constant you cannot change: `fix PI = 3.14`.
- `fun` makes a function. `ret` gives back a value.
- Inside a string, `{age}` inserts a value.

Types are simple: `int` (whole number), `float` (decimal),
`bool` (`true` / `false`), and `str` (text). Born usually guesses
the type for you. Write it when it helps: `var age int = 20`.

Ask the user for input with `ask`:

```text
start
  var name = ask "what is your name? "
  out "hello {name}"
end
```

## 4. Decisions and loops

```text
start
  var age = 20
  if age >= 18
    out "adult"
  else
    out "minor"
  end

  for i in 1..=5
    out i
  end
end
```

- `1..=5` means 1, 2, 3, 4, 5. `1..5` stops before 5.
- Logic uses words: `and`, `or`, `not`.
- `while` repeats while a condition is true. `break` stops a loop.

## 5. Lists and maps

A list is an ordered group of values:

```text
start
  var items = ["sword", "shield", "potion"]
  push(items, "elixir")
  out len(items)
  out items[0]
  for item in items
    out item
  end
end
```

A map looks up a value by name:

```text
start
  var prices map str int = map()
  prices["apple"] = 30
  prices["banana"] = 15
  out prices["apple"]
  out has(prices, "banana")
  try
    out prices["mango"]
  else err
    out "not found: {err}"
  end
end
```

Reading a missing map key is an error. Use `has` to check first,
or catch errors with `try ... else err ... end` as above.

## 6. Your first window app

This is a real app with a button. Save it as `counter.born`:

```text
import gui

start
  gui.window("Counter", 420, 320)
  var label = gui.label("Count: 0", 20, 20, 380, 24)
  var btn = gui.button("Count", 20, 60, 120, 38)
  var name = gui.input("Xay", 20, 112, 240, 38)
  var count = 0
  while gui.poll()
    if gui.clicked(btn)
      count += 1
      gui.setText(label, "Count: {count}")
    end
    if gui.changed(name)
      gui.setText(label, "Hello {gui.text(name)}")
    end
  end
end
```

Build and run it the same way:

```text
born build counter.born
```

How it works, in plain words:

- `gui.window` opens one dark window.
- `gui.label`, `gui.button`, and `gui.input` add widgets. The
  numbers are position and size in pixels: `x, y, width, height`.
- `while gui.poll()` waits for the next tap or click, then you ask
  what happened: `gui.clicked(btn)`, `gui.changed(name)`.
- Closing the window ends the loop and the program.

That is the whole pattern. Lists, checkboxes, menus, images,
timers, and a drawing canvas use the same loop. See
`examples/apps/gui-counter/` and `examples/apps/gui-paint/`.

## 7. Build an Android APK

The same program can become a phone app. No Android SDK, Gradle,
or Kotlin needed:

```text
born build counter.born --target android
```

That writes `counter.apk`, a signed APK. Copy it to an ARM64
Android phone and install it (allow install from your file app if
Android asks). Rebuilds reuse the same signing key, so a new build
updates the installed app in place.

On the phone, touch works like the mouse. The **KB** button shows
or hides the on-screen keyboard for text inputs.

Honest limits on Android: plain HTTP works, HTTPS does not work
yet and fails with a clear error. The GUI font is a simple ASCII
bitmap font. Details are in [LIMITATIONS.md](LIMITATIONS.md).

Born Notes, a notes app written in Born, was tested on a real
OPPO A18: it installs, opens, the UI works, and the keyboard
works, with no crash.

## 8. Packages

A package is a folder with a `born.toml` file. Start one:

```text
born init myapp
```

Add a package by name, build, and run:

```text
born add mathx
born build
```

Then import it by name. The package name is its namespace, so two
packages can both have a `describe` function without a clash:

```text
import "mathx"

start
  out mathx.describe(21)
end
```

Useful package commands:

```text
born search math       find packages
born add mathx@1.0.0   add an exact version
born install           fetch dependencies, write born.lock
born build --offline   build from the local cache only
```

Installing a package never runs its code. Builds check the
lockfile hashes before compiling. See `examples/packages/`.

Since 3.3.0 you can also import a GitHub repo directly in code.
The first build fetches it into the cache and pins it in
`born.lock`; later builds verify the pin and work offline:

```text
import "https://github.com/user/repo@v1.0.0"

start
  out repo.hello()
end
```

The package name comes from the repo name (`repo` above) and
must match the name in that repo's `born.toml`. You can rename
it in your file with `as`: `import "https://github.com/user/repo" as r`.

## 9. Handy commands

```text
born build main.born                  build for this computer
born build main.born -o app           name the output
born build main.born --target android build an Android APK
born build main.born --target wasm    build for the browser
born check main.born                  check errors, build nothing
born fmt main.born                    format the file
born debug main.born                  step through the program
born --version                        show the version
```

## 10. FAQ

**Do I need C, C++, or Java to use Born?**
No. Born compiles straight to native machine code. The Android APK
contains a small Java host shell that opens the window and keyboard;
your app code, runtime, and GUI are Born. You never write or
install Java yourself.

**Which platforms does Born support?**
Windows and Linux on x86-64, Android on ARM64, and WebAssembly for
the browser console. macOS is not supported for now.

**Is Born fast?**
Yes. It compiles to native code with no interpreter, and compiles
in milliseconds. Measured numbers, wins and losses, are in
`benchmarks/RESULTS.md`.

**How do I read and write files?**
`import fs`, then `fs.read("notes.txt")` and
`fs.write("notes.txt", "hello")`. Wrap file code in `try` so a
missing file is a message, not a crash.

**How do I talk to other languages?**
Three ways: call native libraries, run another program with
`os.run`, or use HTTP and JSON with `import net` and
`import json`. Any language with a library, a process, or an API
can work with Born.

**Where do I learn more?**
Run the programs in `examples/`. The full tour is
[docs/TUTORIAL-FULL.md](docs/TUTORIAL-FULL.md), the complete
reference is [SPEC.md](SPEC.md), every library function with an
example is in [docs/STDLIB.md](docs/STDLIB.md), common questions
are in [docs/FAQ.md](docs/FAQ.md), and known limits are stated
plainly in [LIMITATIONS.md](LIMITATIONS.md). The
[playground](https://born-language.vercel.app/playground.html) is
the fastest way to try an idea.

## Library pack and FFI (3.2.0)

Born 3.2.0 adds `crypto` (SHA-256/HMAC, random bytes, hex,
base64), `db` (a small persistent store in one file), `regex`,
`zip`, `csv`, `audio`, `notify`, `game` helpers, and `ffi` for
calling native `.dll`/`.so` libraries. Start with
`examples/libs.born`:

```text
import crypto
import regex
import str

start
  out crypto.sha256("abc")
  out str.join(regex.findAll("[0-9]+", "a1 b22"), ", ")
end
```

Two honest warnings: `audio`/`notify` return `false` where the
platform has no output (Windows notifications are unavailable;
Linux needs `aplay`/`paplay`/`notify-send`), and `ffi` is
UNSAFE — a wrong C signature can crash your program, so only
load libraries you trust (`examples/ffi.born`, SPEC 10.21).
On WebAssembly, `audio`/`notify`/`ffi` are compile errors and
`crypto.randomBytes` fails clearly.


## Sockets, streams, exact numbers (3.3.0)

Born 3.3.0 adds raw networking, buffered file streams, exact
arithmetic, and a few everyday helpers. Every function is in
[docs/STDLIB.md](docs/STDLIB.md) with an example.

**Raw TCP/UDP** with `import socket` (Windows/Linux/Android;
compile error on WebAssembly). Port `0` picks a free port, which
is handy for tests. Data is a binary-safe string:

```text
import socket

start
  var listener = socket.listen(0)
  var port = socket.localPort(listener)
  var client = socket.connect("127.0.0.1", port)
  var peer = socket.accept(listener)
  socket.send(client, "hello socket")
  out socket.recv(peer, 1024)        // hello socket
  socket.send(peer, "hello back")
  out socket.recv(client, 1024)      // hello back
  socket.close(client)
  socket.close(peer)
  socket.close(listener)
end
```

UDP is `socket.udpBind(0)`, `socket.sendTo(id, host, port, data)`,
`socket.recvFrom(id, 65536)`, then `socket.fromHost(id)` /
`socket.fromPort(id)` say who sent it. Timeouts default to
30 seconds; `socket.setTimeout(id, 5000)` changes that, and a
timeout is a catchable error. There is no TLS in `socket` — use
`net`/`server` for HTTPS. Full sample: `examples/socket.born`.

**Buffered streams** with `import stream` read a large file a
line at a time without loading it whole:

```text
import stream

start
  var w = stream.openWrite("lines.txt")
  for i in 1..=1000
    stream.writeLine(w, "line {i}")
  end
  stream.close(w)
  var r = stream.openRead("lines.txt")
  var count = 0
  var last = ""
  while not stream.eof(r)
    var line = stream.readLine(r)
    if not stream.eof(r)
      count += 1
      last = line
    end
  end
  stream.close(r)
  out count                          // 1000
  out last                           // line 1000
end
```

**Exact numbers** with `import big` and `import dec`. Values are
decimal strings, so they print exactly:

```text
import big
import dec
import math
import str

start
  out big.pow("2", 100)
  out dec.add("0.1", "0.2")          // 0.3, exactly
  out dec.mul("19.99", "3")          // 59.97
  out math.fixed(2.675, 2)           // 2.68
  out math.grouped(1234567)          // 1,234,567
  out math.mean([1.0, 2.0, 3.0, 4.0])  // 2.5
  out str.padLeft("42", 5, "0")      // 00042
  out str.graphemeLen("a👨‍👩‍👧b")        // 3 (family emoji is one)
end
```

**Pinning for FFI:** `gc.pin(value)` keeps a string/list/map/
record alive across `gc.collect()` and returns its data address
for `ffi` calls; `gc.unpin(addr)` releases it. It is UNSAFE like
`ffi` — the address is only valid while pinned. Sample:
`examples/gc-pin.born`.
