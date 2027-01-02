# Born Full Tutorial Tour

Start with the short [Born Guide](../TUTORIAL.md) first. This page is the long tour of every feature.

Born is a programming language that is easy for humans and AI to
write, and stupidly fast to run. It compiles directly to native
machine code: a Windows `.exe` or a Linux ELF executable on
x86-64, an Android APK or ARM64 ELF since 3.1.0 (chapter 16) —
or, since 2.7.0, to a WebAssembly module for the browser
(chapter 15). There is no interpreter and no transpiler.

This tutorial teaches the whole language. [SPEC.md](../SPEC.md) is the
complete reference; [LIMITATIONS.md](../LIMITATIONS.md) states the
known limits plainly.

## 1. Install and first program

Born is one compiler binary, `born.exe` on Windows or `born` on
Linux. Download a release zip from GitHub Releases, or build it from
source (see ../README.md), checking the SHA-256 checksums inside the zip. Put the
binary somewhere on your `PATH`, or just use it from its folder.

Check it works:

```bat
born --version
```

```text
Born 3.3.0
```

Create a file `hello.born`:

```text
start
  out "hello, Born"
end
```

Compile and run it. On Windows:

```bat
born build hello.born
hello.exe
```

On Linux:

```sh
born build hello.born
./hello
```

Output:

```text
hello, Born
```

Every Born program runs inside `start ... end`, like `int main()` in
C++. Blocks close with `end`. There are no semicolons. Comments start
with `//`.

Useful commands:

```text
born build main.born                  compile to a native executable
born build main.born -o app           name the output
born build main.born --target linux   build for the other OS
born build main.born --target wasm    build a WebAssembly module
born build main.born --target android build a signed Android APK (ARM64)
born check main.born                  check only, no executable
born fmt main.born                    format the file (canonical style)
born check --json main.born           machine-readable errors (for AI/tools)
born --version
```

## 2. Variables, types, output, input

```text
start
  var name = "Xay"        // type inferred: str
  var age int = 20        // type written out
  fix PI = 3.14           // constant, cannot change
  age += 1                // age = age + 1 (also -=, *=, /=)
  out "hello {name}, age {age}"
  out "next year: {age + 1}"
end
```

Types: `int` (64-bit whole number), `float` (64-bit decimal),
`bool`, `str`, `list T`, and your own record types (section 6).
Types are inferred where possible and written where they clarify.

`out` prints a value and a newline. `out` alone prints an empty
line. Inside a string, `{expr}` inserts a value. Literal braces are
written `\{` and `\}`.

`ask` reads a line of input:

```text
start
  var name = ask "what is your name? "
  var age = int(ask "how old are you? ")
  out "hello {name}, age {age}"
end
```

Conversions: `int(x)`, `float(x)`, `str(x)`. `len(x)` is the length
of a string (in bytes) or a list.

## 3. Decisions and loops

```text
start
  var age = 20
  if age >= 18 and age < 65
    out "adult"
  else if age >= 65
    out "senior"
  else
    out "minor"
  end

  for i in 1..10        // 1 through 9
    out i
  end
  for i in 1..=10       // 1 through 10
    out i
  end

  var count = 0
  while count < 3
    out count
    count += 1
  end
end
```

Logic uses the words `and`, `or`, `not` — and they short-circuit.
Comparisons: `==`, `!=`, `<`, `>`, `<=`, `>=`. Math: `+ - * / %`.
Integer division truncates: `7 / 2` is `3`, `7.0 / 2` is `3.5`.

`break` exits a loop; `continue` skips to the next iteration.

## 4. Functions

```text
fun add(a int, b int) int
  ret a + b
end

fun greet(name str)
  out "hello {name}"
end

fun fib(n int) int
  if n < 2
    ret n
  end
  ret fib(n - 1) + fib(n - 2)
end

start
  greet("Xay")
  out add(2, 3)
  out fib(10)
end
```

Parameters are typed; the return type comes after the parameter
list. No return type means the function returns nothing. `ret`
returns a value, or exits early with no value. Functions can call
themselves and each other, and can be used before they are defined.
At most 8 parameters.

`ret` inside `start` sets the exit code: `ret 1` exits with code 1.

## 5. Lists

```text
start
  var items = ["sword", "shield", "potion"]
  push(items, "elixir")
  out len(items)          // 4
  out items[0]            // sword
  items[1] = "armor"
  for item in items
    out item
  end
  var scores list int = []   // empty list needs its type written
  push(scores, 10)
end
```

Lists can nest: `[[1, 2], [3, 4]]` is a `list list int`. Indexing a
string gives the byte at that position as a 1-character string:
strings are byte strings, so UTF-8 text passes through unchanged
but `len` counts bytes. To count characters (Unicode code points)
instead, use `str.charLen` (section 9).

## 6. Records

```text
type Player
  name str
  hp int
end

start
  var p = Player { name: "Xay", hp: 100 }
  p.hp -= 10
  out "{p.name} has {p.hp} hp"
  var party = [Player { name: "Xay", hp: 90 },
               Player { name: "Kathlea", hp: 80 }]
  for member in party
    out member.name
  end
end
```

A record literal must give every field exactly once. Records are
how Born expresses structured data — there are no classes.

Globals: `var`/`fix` at the top level, outside `start`, are visible
everywhere. Their initializers run before `start`.

## 7. Error handling: try, else, fail

Failures are explicit in Born. A `try` block runs; if anything in it
fails, the `else` block runs with the message in `err`:

```text
import fs

start
  var text = "fallback"
  try
    text = fs.read("notes.txt")
  else err
    out "could not read notes: {err}"
  end
  out text
end
```

The `else` block is required — errors are never silently swallowed.
What can fail inside `try`:

- library calls: `fs.read` on a missing file, a `net` request that
  cannot connect or fails certificate verification, `json.get` with
  a missing key;
- checked runtime errors: division by zero, index out of bounds;
- `fail "message"` — in your code or any function you call.

Use `fail` to report problems from your own functions:

```text
fun loadName(path str) str
  try
    ret fs.read(path)
  else err
    fail "cannot load name: {err}"
  end
end
```

Outside `try`, library calls keep their simple sentinel returns
(`""`, `false`, `0`) and `lastError()` gives the message:

```text
import fs

start
  if fs.read("missing.txt") == ""
    out lastError()     // fs.read: cannot open 'missing.txt'
  end
end
```

`break`, `continue`, and `ret` work inside `try`. Variables declared
inside `try` stay inside it; assign to an outer variable to keep a
result (as in the first example).

## 8. Splitting a program across files

`import "helper.born"` brings another file's functions, types, and
constants into the program. Paths are relative to the importing
file.

```text
// helper.born
fix GREETING = "hello"

fun shout(name str) str
  ret GREETING + " " + name
end
```

```text
// main.born
import "helper.born"

start
  out shout("xay")
end
```

Only the main file has `start`. Imported files can import more
files; importing the same file twice includes it once. Circular
imports and duplicate names across files are compile errors that
name the files involved. See `examples/modules/` for a runnable
example.

Standard library imports are per file: a file that uses `fs` must
itself say `import fs`.

## 9. Files, JSON, math, time, strings, network

Modules are imported before use and accessed through the module
name. A program only carries the parts it uses.

### fs — files

```text
import fs

start
  fs.write("notes.txt", "hello\n")
  fs.append("notes.txt", "world\n")
  out fs.exists("notes.txt")
  out fs.read("notes.txt")
  for name in fs.list(".")
    out name
  end
  fs.remove("notes.txt")
end
```

`fs.chmod(path, mode)` sets file permissions and returns `true`
on success. The mode is a decimal number (Born has no octal
literals): `493` means rwxr-xr-x, `420` means rw-r--r--, `384`
means rw-------. On Windows only the owner-write bit matters
(it controls the read-only attribute); the rest is ignored.

### json — JSON text

```text
import json

start
  var doc = "\{\"name\": \"Xay\", \"age\": 20\}"
  out json.valid(doc)
  out json.get(doc, "name")
  out json.getInt(doc, "age")
  out json.quote("he said \"hi\"")
end
```

Literal braces in a string are `\{` and `\}` so they are not read as
interpolation. `json.getFloat`, `json.getBool`, and `json.escape`
work the same way. A missing key fails inside `try` (section 7).

### math and time

```text
import math
import time

start
  out math.sqrt(16.0)
  out math.pow(2.0, 10.0)
  out math.abs(-7)
  out math.floor(3.9)
  out math.PI
  out time.date()
  var t0 = time.millis()
  time.sleep(100)
  out time.millis() - t0
end
```

### str — string tools

```text
import str

start
  var parts = str.split("sword,shield,potion", ",")
  out str.join(parts, " + ")
  out str.trim("  hi  ")
  out str.contains("hello", "ell")
  out str.replace("hello world", "world", "Born")
  out str.upper("born")
  out str.lower("BORN")
  out str.startsWith("hello", "he")
  out str.endsWith("hello", "lo")
end
```

The byte tools work on bytes and UTF-8 text passes through
unchanged; `trim` handles ASCII whitespace. Since 2.11.0 the
`str.char*` tools count Unicode code points, and
`upper`/`lower` also handle Latin-1 letters:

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

A character in the `char*` tools is one code point: a
combining mark counts separately from its base letter. Since
3.3.0 `str.graphemeLen` and friends count user-perceived
characters (grapheme clusters) instead. The
`char*` tools require valid UTF-8 — invalid bytes are a
catchable error naming the byte offset, so test untrusted input
with `str.validUtf8` first. `upper`/`lower` never fail; invalid
bytes pass through unchanged. SPEC section 10.6 has the exact
rules.

### net — HTTP and HTTPS

```text
import net
import str

start
  try
    var page = net.get("https://example.com/")
    out "received {len(page)} bytes"
    out str.contains(page, "Example Domain")
    out net.post("https://example.com/echo", "ping")
  else err
    out "request failed: {err}"
  end
end
```

HTTPS uses real TLS with certificate verification always on
(WinHTTP on Windows, OpenSSL on Linux). A bad certificate is an
error in `try`, never silently accepted. On Linux, programs that
use `net` link the system `libssl.so.3`; programs that do not use
`net` have no library dependencies. IPv6 literals use brackets —
`net.get("https://[::1]:8443/")` — and hostnames resolve IPv6
(AAAA) first with IPv4 fallback.

### Library pack and FFI (since 3.2.0)

3.2.0 adds `crypto`, `db`, `regex`, `zip`, `csv`, `audio`,
`notify`, `game`, and `ffi`. The runnable tour is
`examples/libs.born`; the short version:

```text
import crypto
import db
import regex
import zip
import csv
import game
import str

start
  out crypto.sha256("abc")
  out crypto.base64Encode("hello Born")
  var d = db.open("demo.db")
  db.put(d, "users", "xay", "admin")
  out db.get(d, "users", "xay")
  db.close(d)
  out str.join(regex.findAll("[0-9]+", "a1 b22"), ", ")
  zip.write("demo.zip", ["notes.txt"], ["hello hello hello"])
  out zip.read("demo.zip", "notes.txt")
  out csv.writeLine(["a", "b,c"])
  out game.distance(0, 0, 3, 4)
end
```

Honest edges: `crypto` is hashing/encoding, not encryption,
and `randomBytes` fails clearly on WebAssembly. `db` rewrites
its file on every `put`, so it suits app data, not huge
datasets. Regex is byte-based with no captures, and repeat
braces need escaping in Born strings (`"a\{2,3}"`). `zip`
rejects path-traversal entry names and has no
zip64/encryption. `audio.beep`/`playWav` and `notify.show`
return `false` where the platform has no output (Windows
notify is unavailable; Linux needs `aplay`/`paplay`/
`notify-send`; Android APKs queue delivery asynchronously).
`ffi` calls native `.dll`/`.so` functions and is UNSAFE: a
wrong C signature can crash your program. Only load libraries
you trust; see `examples/ffi.born` and SPEC sections
10.13-10.21.

### Sockets, streams, exact numbers (since 3.3.0)

3.3.0 adds `socket` (raw TCP/UDP), `stream` (buffered file
streams), `big`/`dec` (exact arithmetic on decimal strings),
statistics and formatting in `math`, padding and grapheme
clusters in `str`, and `gc.pin`/`gc.unpin` for FFI pointers.
Every function is documented with an example in
[STDLIB.md](STDLIB.md) (276/276, generated from the checker
signatures). The short tour — `examples/socket.born`,
`examples/stream.born`, `examples/big-dec.born`, and
`examples/gc-pin.born` are the runnable versions:

```text
import socket
import stream
import big
import dec
import math
import str

start
  // TCP loopback: listen on a free port, talk to yourself.
  var listener = socket.listen(0)
  var client = socket.connect("127.0.0.1", socket.localPort(listener))
  var peer = socket.accept(listener)
  socket.send(client, "ping")
  out socket.recv(peer, 1024)          // ping
  socket.close(client)
  socket.close(peer)
  socket.close(listener)

  // Buffered stream: write lines, read them back one by one.
  var w = stream.openWrite("tour.txt")
  stream.writeLine(w, "first")
  stream.writeLine(w, "second")
  stream.close(w)
  var r = stream.openRead("tour.txt")
  out stream.readLine(r)               // first
  out stream.readLine(r)               // second
  stream.close(r)

  // Exact arithmetic and formatting.
  out big.mul("123456789", "987654321")
  out dec.add("0.1", "0.2")            // 0.3
  out math.median([3.0, 1.0, 2.0])     // 2
  out math.grouped(1234567)            // 1,234,567
  out str.center("hi", 6, "-")         // --hi--
  out str.graphemeLen("🇵🇭🇺🇸")          // 2 (two flags)
end
```

Honest edges: `socket` has no TLS (use `net`/`server` for
HTTPS) and is a compile error on WebAssembly, while `stream`,
`big`, and `dec` work there. Socket/stream ids are not
thread-safe. `gc.pin` is UNSAFE like `ffi`: the address is only
valid while pinned. `big`/`dec` are exact schoolbook arithmetic
for thousands of digits, not cryptography. Statistics are
population statistics. Grapheme clusters cover the common
UAX #29 cases; rare scripts may split. See SPEC sections
10.22-10.25 and LIMITATIONS.md.

## 10. Maps, args, bits, and bytes

A `map str T` is a hash map with `str` keys — a compiler's symbol
table is the classic use:

```text
start
  var symbols map str int = map()
  symbols["main"] = 4096
  symbols["helper"] = 8192
  out symbols["main"]
  out has(symbols, "helper")
  for name in symbols
    out "{name} = {symbols[name]}"
  end
end
```

Reading a missing key is an error you can `try`; `has` tests first.
Keys iterate in insertion order. `erase(m, key)` removes,
`keys(m)` lists, `len(m)` counts. `sort(list)` sorts in place.

Programs that take command-line arguments, report errors, and write
binary files — like a compiler — use `os`, `bit`, and byte IO:

```text
import os
import bit
import fs

start
  var args = os.args()
  if len(args) == 0
    os.err("usage: app <output>")
    os.exit(1)
  end
  var bytes = [66, 0, bit.and(300, 255)]
  fs.writeBytes(args[0], bytes)
  out fs.size(args[0])
end
```

`os.env(name)`, `os.name()`, and `os.cwd()` round out `os`.
`os.run(["git", "status"])` runs a program directly (no shell)
and returns its exit code; `os.capture(["git", "--version"])`
returns its stdout as a string and fails catchably on a nonzero
exit.
`bit.and/or/xor/not/shl/shr/ushr` work on `int`; shift counts must
be 0..63. `fs.readBytes` reads a file back as `list int` bytes,
exactly, and `fs.join/dirname/basename/isDir/mkdir` handle paths.
String extras: `str.byte`, `str.char`, `str.slice`, `str.indexOf`,
`str.repeat`. The full combined demo is
`examples/selfhost-ready.born`.

Memory is garbage-collected: unreachable strings, lists, maps, and
records (including cycles) are reclaimed automatically, so a
long-running loop that keeps allocating runs in bounded memory.
You never need to do anything; `import gc` only adds optional
control and statistics (`gc.collect()`, `gc.liveBytes()`,
`gc.heapUsed()`, `gc.collections()`, `gc.allocations()`).

## 11. A desktop window: `gui`

`import gui` opens one dark window with widgets you place by pixel
position, or auto-place with `gui.row` / `gui.col` layout
containers. Born has no callbacks, so the pattern is a poll loop:
`gui.poll()` waits for the next event, then you ask what happened.

```text
import gui

start
  gui.window("Counter", 420, 320)
  var label = gui.label("Count: 0", 20, 20, 380, 24)
  var btn = gui.button("Count", 20, 60, 120, 38)
  var name = gui.input("Xay", 20, 112, 240, 38)
  var check = gui.checkbox("Dark mode", 20, 166, 200, 28)
  gui.setChecked(check, true)
  var items = gui.list(280, 60, 120, 136)
  gui.listAdd(items, "Apple")
  gui.listAdd(items, "Banana")
  var count = 0
  while gui.poll()
    if gui.clicked(btn)
      count += 1
      gui.setText(label, "Count: {count}")
    end
    if gui.changed(name)
      gui.setText(label, "Hello {gui.text(name)}")
    end
    if gui.changed(items)
      gui.setText(label, "Selected: {gui.selected(items)}")
    end
  end
end
```

The loop ends when the user closes the window (`gui.poll()` returns
`false`). Tab moves focus between widgets, Space and Enter
activate, arrow keys move in the list, and the mouse wheel scrolls
it. `gui.text(id)` reads an input, `gui.checked(id)` a checkbox,
`gui.selected(id)` a list index (-1 for none). On Windows the
program builds as a GUI executable with no console window; on Linux
it uses X11; on Android the same window software-renders inside
the Java host shell, with touch as the mouse and the soft
keyboard forwarded to text inputs (chapter 16). The basic sample
is `examples/apps/gui-counter/`.

Since 2.13.0 the same poll loop also covers the pieces a real app
or a small game needs. Layout containers place widgets for you:
`var page = gui.col(0, 28, 12, 10)` then `gui.add(page, widget)`;
containers auto-size and nest, and absolute placement still works.
`gui.loadImage("logo.png")` decodes a BMP or PNG file (in Born, no
image library) and `gui.image(img, x, y, w, h)` shows it scaled.
`gui.menu("File")` plus `gui.menuItem(menu, "Quit")` builds a menu
bar across the top 28 px; check `gui.menuClicked(item)` after
`poll()`. `gui.timer(16)` wakes `poll()` about 60 times a second
(`gui.timerFired(id)`), which is how animation works.
`gui.canvas(x, y, w, h)` is a pixel buffer you draw into with
`gui.canvasRect` / `canvasCircle` / `canvasLine` / `canvasText`
(0xRRGGBB colors), then `gui.redraw()`. For games, `gui.key()`,
`gui.keyPressed()`, and `gui.keyHeld(code)` report key presses,
releases, and held keys (letters use ASCII codes, arrows are
1001–1004), and `gui.mouseX()` / `gui.mouseY()` /
`gui.mouseDown()` track the mouse, including drags. The sample
that uses all of it is `examples/apps/gui-paint/` (paint plus a
bouncing-ball game), and the reference is SPEC.md section 10.10.

## 12. Threads and an HTTP/HTTPS server

`import thread` starts real OS threads. Born has no closures, so
`thread.spawn(worker, arg)` names a `fun(int) int` function
directly; `thread.join(id)` waits and returns its result. If the
worker fails and nothing catches it, `join` rethrows the error in
your thread. If nobody will ever join a worker — a server
handling each client on its own thread — call
`thread.detach(id)` instead, so the runtime reaps it when it
finishes and the thread table does not fill up; its result and
uncaught error are then discarded.

```text
import thread

fun square(n int) int
  ret n * n
end

start
  var id = thread.spawn(square, 12)
  out thread.join(id)
end
```

Shared data needs guarding. A mutex allows one thread at a time
into a section; a channel passes ints between threads and blocks
when full or empty. Closing a channel lets the receiver drain
what is left, then `thread.recv` fails (catch it with `try`).

```text
import thread

var counter = 0
var lock = 0

fun bumper(n int) int
  var i = 0
  while i < n
    thread.lock(lock)
    counter += 1
    thread.unlock(lock)
    i += 1
  end
  ret n
end

fun producer(ch int) int
  var i = 1
  while i <= 100
    thread.send(ch, i)
    i += 1
  end
  thread.close(ch)
  ret 100
end

start
  lock = thread.mutex()
  var a = thread.spawn(bumper, 10000)
  var b = thread.spawn(bumper, 10000)
  thread.join(a)
  thread.join(b)
  out counter
  var ch = thread.channel(8)
  var p = thread.spawn(producer, ch)
  var sum = 0
  var done = false
  while not done
    try
      sum += thread.recv(ch)
    else err
      done = true
    end
  end
  thread.join(p)
  out sum
end
```

Rules worth remembering: errors and `lastError()` are per-thread;
`gui` is main-thread only; when `start` returns the process exits
even if workers still run, so join what matters; unsynchronized
shared mutation is a data race (the garbage collector stays safe
regardless). Full reference: SPEC.md section 10.11.

`import server` is a small HTTP/1.1 server, plain HTTP or HTTPS.
One thread per client is the intended shape:

```text
import server
import thread

fun handle(client int) int
  while server.next(client)
    if server.path(client) == "/"
      server.respond(client, 200, "text/plain", "hello")
    else
      server.respond(client, 404, "text/plain", "not found")
    end
  end
  server.closeClient(client)
  ret 0
end

start
  var srv = server.listen(8080)
  while true
    var client = server.accept(srv)
    thread.detach(thread.spawn(handle, client))
  end
end
```

`server.next` parses one request and returns `false` when the
connection ends; looping on it gives keep-alive. Inside the loop,
`server.method`, `server.path` (query string included),
`server.body`, and `server.header(client, name)` read the
request, and `server.respond` answers it exactly once. Limits:
16 KiB headers, 1 MiB body, 10-second timeouts, one complete
request within 30 seconds; malformed requests are answered 400.
The listener binds all interfaces, dual-stack IPv6+IPv4
(`server.listen6` is IPv6 only). A complete concurrent JSON API
is in `examples/apps/api-server/`; the reference is SPEC.md
section 10.12.

For HTTPS, change one line — everything else stays the same:

```text
  var srv = server.listenTls(8443, "cert.pem", "key.pem")
```

`cert.pem` is a PEM certificate chain (leaf first) and `key.pem`
an unencrypted PEM private key; bad files fail with a clear,
catchable error. TLS 1.2 or newer runs on the OS stack (OpenSSL
on Linux, SChannel on Windows), the handshake happens in the
handler thread on the first `server.next`, and plain HTTP sent
to the TLS port is rejected cleanly. `server.listenTls6` is the
IPv6-only form. A complete sample with self-signed certificate
instructions is in `examples/apps/https-server/`.

## 13. Formatting, machine-readable errors, and editor support

`born fmt main.born` rewrites a file in the one canonical style
(two-space indent, spaces around operators). It is idempotent and
preserves comments and string contents. `born fmt --check` only
reports. Run it before committing; CI can check it.

For editors, CI, and AI fix loops, `--json` prints exactly one JSON
object:

```text
$ born check --json main.born
{"ok":false,"diagnostics":[{"file":"main.born","line":3,"column":7,"message":"unknown name 'coutn' (did you mean 'count'?)","suggestion":"count","source":"  out coutn"}]}
```

Since 2.9.0 the compiler is also a language server:

```text
born lsp
```

It speaks the Language Server Protocol on stdio — diagnostics
from the real checker as you type (on the unsaved buffer),
completion, hover, go-to-definition, document symbols, and
formatting. For VS Code, `editors/vscode/` in the repo/zip has
highlighting, snippets, and a zero-dependency client; copy that
folder to `~/.vscode/extensions/born-3.3.0` (Windows:
`%USERPROFILE%\.vscode\extensions\born-3.3.0`), reload, and set
`born.serverPath` if `born` is not on your PATH. The full rules
are SPEC section 13.3.


## 14. Debugging: born debug

Since 2.12.0 the compiler has an interactive debugger. Run a
program under it with `born debug`:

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
(born-debug) finish
(born-debug) continue
```

The session stops at the first statement so you can set
breakpoints before anything runs. Breakpoints hit **before**
the line executes, so `print total` shows the value before the
assignment. `break` takes a line, `file:line`, a function name
(`break add`), or a condition (`break 23 if i == 3` — stop
only when the condition is true). `step` goes into calls,
`next` steps over them, `finish` runs until the current
function returns, and `continue` (or `run`) goes to the next
breakpoint. `print` takes any expression over the variables in
scope — `print total + i`, `print hero.hp`, `print len(items)`
— but does not call your functions. `locals`, `globals`, `bt`
(backtrace), and `list` (source around the current line, with
`*` marking breakpoints) show where you are. `help` lists
every command; `quit` exits. Program arguments go after `--`:
`born debug main.born -- arg1`.

If the program hits an uncaught `fail` or a checked runtime
error such as division by zero, the debugger stops there with
the failing frame's variables ready to `print`; `continue`
then prints the error and exits with code 1. Errors your code
catches with `try` do not stop.

`born build main.born --debug` writes an instrumented
executable plus `main.bdbg` JSON debug info (every statement
site with its file, line, function, and variable locations).
Running that executable directly also stops at the prompt;
preset breakpoints with `BORN_DEBUG_BREAKS=23` or
`BORN_DEBUG_BREAKS=main.born:23,add`. Debug builds skip the
optimizer so stepping matches your source, and they are larger
and slower than release builds; a plain `born build` is
unchanged. The full rules are SPEC section 13.4.

## 15. WebAssembly and the playground

Since 2.7.0 Born also compiles to WebAssembly, so a Born program
can run in a browser. The fastest way to see it is the
[playground](https://born-language.vercel.app/playground.html):
the real Born compiler, itself compiled to WebAssembly
(`born.wasm`, about 12.4 MB in 3.3.0, downloaded only when you
first press
Run), compiles your code on your device and runs the module it
produced. Nothing is sent to a server. Pick a preset example or
write your own, press Run (or Ctrl+Enter), and use Share to copy a
link with your code encoded in the URL. The standard-input box
feeds `ask`, one line per answer.

To build a module yourself:

```text
born build hello.born --target wasm
```

That writes `hello.wasm` (a hello-world module is about 55 KB)
and a small host page `hello.html` beside it; serve both from the
same folder and open the page. The JavaScript in the host page is
glue only — stdout/stdin, clock, math, and an in-memory virtual
file system. The Born program itself, garbage collector and
`try`/`fail` included, runs as WebAssembly. Under Node,
`node tools/wasm-host.mjs hello.wasm` runs a module from the
command line (in a source checkout).

What works in the browser is the console core: the full language
plus `fs`, `os`, `json`, `math`, `time`, `str`, `bit`, `gc`, and
`crypto`/`db`/`regex`/`zip`/`csv`/`game` (`db`/`zip` on the
virtual file system; `crypto.randomBytes` fails clearly).
Two things to know:

- `net`, `gui`, `thread`, `server`, `audio`, `notify`, and
  `ffi` are not supported on the
  wasm target. Importing one is a compile error:
  `module 'net' is not supported on the wasm target`. For those,
  build natively for Windows, Linux, or Android.
- `fs` reads and writes an in-memory file system that starts
  empty on every run (your real files are never touched),
  `os.name()` returns `"wasm"`, a single `time.sleep` is capped
  at 5 seconds in the playground, very deep recursion ends in the
  clean stack-overflow error, and an infinite loop freezes the
  tab — there is no worker isolation yet, so save your code with
  Share before running something that might not stop.

The reference is SPEC.md section 13.2; the limits are stated in
LIMITATIONS.md.

## 16. Android: build an APK

Since 3.1.0 the same program can target Android (ARM64):

```text
born build main.born --target android
```

That writes `main.apk`, a signed APK you can install on an
ARM64 Android phone (minSdk 24, targetSdk 34).
`--target android-console` instead writes a plain ARM64 ELF for
an Android shell. No Android SDK, Gradle, or Kotlin is needed:
the Born-written compiler contains the ARM64 backend and the
APK packager/signer. The signing key is generated once at
`~/.born/android.key.pem` and reused, so rebuilds update the
installed app in place. Only the Born-written compiler builds
this target; the C++ bootstrap says so plainly.

Inside the APK, a minimal Java Activity shell
(`com.born.BornActivity`, 13,624 bytes of dex) hosts your Born
program, compiled to ARM64 `libborn.so`, over JNI. The Java is
host glue only, like the JavaScript in the browser playground:
your code, the runtime, and the GUI rendering are Born. (The
first Android path was a pure-Born `NativeActivity` APK with no
Java; it crashed on the maintainer's OPPO A18 even as a minimal
diagnostic build, so the Java shell is the default.)

What to expect on Android:

- The full core language, garbage collector (128 MiB heap),
  `fs` in the app's internal storage, threads, and plain-HTTP
  `net`/`server` work. `os.name()` returns `"android"`, console
  output mirrors to logcat, and `ask` reads EOF in an APK.
- `gui` software-renders the same dark window: touch acts as
  the mouse, hardware keys are forwarded, and the KB button
  toggles the soft keyboard, whose characters and backspace
  reach GUI text inputs. Text uses an embedded ASCII bitmap
  font.
- Since 3.2.0, `notify.show` and `audio` queue through the
  shell (the APK requests `POST_NOTIFICATIONS`); delivery is
  asynchronous and not yet device-verified. `ffi` can load
  system/packaged libraries, subject to Android linker rules.
- HTTPS does not work on Android yet: `https://` requests and
  `server.listenTls` fail cleanly with a clear error (there is
  no app-accessible `libssl`), instead of silently downgrading
  to plaintext. Plain HTTP works.

Honest status: the ARM64 code is tested under `qemu-aarch64`,
the APKs pass structural and signature verification, and Born
Notes was tested on a real OPPO A18: it installs, opens, the UI
works, and the keyboard works, with no crash. The reference is
../SPEC.md section 13.5; the limits are stated in
../LIMITATIONS.md.

## 17. Namespaces and packages

Plain `import "helper.born"` shares one namespace, so two
libraries that both define `describe` collide. Namespaced imports
fix that: only `pub` declarations are visible through the alias.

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
  out textx.describe(21)
end
```

`mathx.helper(1)` is a compile error: private names stay private.

A package is a folder with `born.toml`. Depend on packages by
registry name, git URL, or local path, then import them by name —
the package name is the namespace:

```sh
born init myapp
born search math          # list registry packages
born add mathx            # latest version from the registry
born add mathx@1.0.0      # exactly this version
born add https://github.com/user/mathx@v1.0.0
born add --path ../textx
born install
born build
./myapp
```

Since 3.3.0 a git URL can also be imported directly in code —
no `born.toml` entry needed:

```text
import "https://github.com/user/mathx@v1.0.0"

start
  out mathx.describe(21)
end
```

The first `born build`/`born check` fetches the repo into the
cache and pins commit + SHA-256 in `born.lock` (beside the
source when there is no `born.toml`); later builds verify the
pin and work `--offline`. The package name is the sanitized
repo name and must match the fetched package's `born.toml`
name; `as alias` renames it in your file. Fetching never runs
package code, and the editor never fetches — it asks you to run
`born build` or `born check`.

The registry is one JSON index file (the default lives in the
Born repository; `[registry] url` in `born.toml` or
`$BORN_REGISTRY` picks another, including a local `file://`
index). Adding by name writes a plain git dependency into
`born.toml`, so the lock and offline behavior below are the
same however the package was added.

```text
import "mathx"
import "textx"

start
  out mathx.describe(21)
  out textx.describe(21)
end
```

`born install` fetches git dependencies into a cache and writes
`born.lock` with a SHA-256 hash of every package; builds verify
the lock before compiling, never re-read the registry, and
`--offline` builds from the cache alone. Installing never runs
package code. See `examples/packages/` for two packages and an
app, `registry/README.md` for publishing your own package, and
SPEC sections 3.2–3.4 for the full rules.

## 18. Where to go next

- The [playground](https://born-language.vercel.app/playground.html)
  — run Born in the browser, no install.
- `examples/` — runnable programs for every feature, including
  `examples/modules/` for multi-file programs and
  `examples/apps/api-client/` for a real-world sample app
  (weather, exchange rates, JSON over HTTPS), and
  `examples/apps/gui-counter/` for a desktop GUI app, and
  `examples/apps/api-server/` for a concurrent HTTP JSON API.
- `editors/vscode/` — VS Code highlighting, snippets, and the
  `born lsp` client (see section 13).
- [SPEC.md](../SPEC.md) — the complete language reference.
- [STDLIB.md](STDLIB.md) — every library function with an example.
- [FAQ.md](FAQ.md) — common questions.
- [LIMITATIONS.md](../LIMITATIONS.md) — known limits, stated plainly.
- [benchmarks/RESULTS.md](benchmarks/RESULTS.md) — measured speed
  against C and C++, wins and losses.
- [CONTRIBUTING.md](CONTRIBUTING.md) — building the compiler itself.
