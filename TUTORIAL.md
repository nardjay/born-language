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

You should see a version like `Born 3.1.0`.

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
reference is [SPEC.md](SPEC.md), and known limits are stated
plainly in [LIMITATIONS.md](LIMITATIONS.md). The
[playground](https://born-language.vercel.app/playground.html) is
the fastest way to try an idea.
