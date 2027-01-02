# Born standard library reference

Every public standard library function, with its signature and a copy-paste example. This page is generated from the compiler's own signature table (`tools/gen_stdlib_ref.py`), so it cannot list a function that does not exist or miss one that does. Coverage: 276/276 functions documented with an example.

Conventions: a library failure records `lastError()` and unwinds inside `try`; outside `try` the call returns its sentinel (`false`, `""`, an empty list, or `-1`). A plain "no" answer returns `false` and clears `lastError()`. Strings are binary-safe byte strings unless a function says otherwise. The runtime-only `raw` module is not listed: normal programs cannot import it.

## Modules

- [`fs`](#fs) — 16 functions
- [`math`](#math) — 21 functions
- [`time`](#time) — 4 functions
- [`json`](#json) — 7 functions
- [`net`](#net) — 6 functions
- [`str`](#str) — 29 functions
- [`os`](#os) — 10 functions
- [`bit`](#bit) — 7 functions
- [`gc`](#gc) — 7 functions
- [`gui`](#gui) — 55 functions
- [`thread`](#thread) — 13 functions
- [`server`](#server) — 13 functions
- [`crypto`](#crypto) — 10 functions
- [`db`](#db) — 9 functions
- [`regex`](#regex) — 5 functions
- [`zip`](#zip) — 4 functions
- [`csv`](#csv) — 4 functions
- [`audio`](#audio) — 2 functions
- [`notify`](#notify) — 1 functions
- [`game`](#game) — 5 functions
- [`ffi`](#ffi) — 10 functions
- [`socket`](#socket) — 13 functions
- [`stream`](#stream) — 11 functions
- [`big`](#big) — 8 functions
- [`dec`](#dec) — 6 functions

## fs

Files and directories. Paths are plain strings; a path with an embedded NUL is rejected.

```born
import fs
```

### `fs.append(str, str) bool`

Append text to a file, creating it if needed.

```born
import fs

start
  out fs.append("log.txt", "one more line\n")
end
```

### `fs.appendBytes(str, list int) bool`

Append a list of bytes to a file.

```born
import fs

start
  out fs.appendBytes("data.bin", [33])
end
```

### `fs.basename(str) str`

Final component of a path.

```born
import fs

start
  out fs.basename("docs/guide.md")
end
```

### `fs.chmod(str, int) bool`

Set file permission bits (for example 493 for rwxr-xr-x).

```born
import fs

start
  out fs.chmod("run.sh", 493)
end
```

### `fs.dirname(str) str`

Directory part of a path.

```born
import fs

start
  out fs.dirname("docs/guide.md")
end
```

### `fs.exists(str) bool`

Whether a path exists.

```born
import fs

start
  out fs.exists("notes.txt")
end
```

### `fs.isDir(str) bool`

Whether a path is a directory.

```born
import fs

start
  out fs.isDir(".")
end
```

### `fs.join(str, str) str`

Join two path parts with a separator.

```born
import fs

start
  out fs.join("docs", "guide.md")
end
```

### `fs.list(str) list str`

Names inside a directory.

```born
import fs

start
  for name in fs.list(".")
    out name
  end
end
```

### `fs.mkdir(str) bool`

Create a directory.

```born
import fs

start
  out fs.mkdir("output")
end
```

### `fs.read(str) str`

Read a whole file as text. Failure raises in try, else returns "" with lastError() set.

```born
import fs

start
  out fs.read("notes.txt")
end
```

### `fs.readBytes(str) list int`

Read a whole file as a list of bytes (0..255).

```born
import fs

start
  out len(fs.readBytes("data.bin"))
end
```

### `fs.remove(str) bool`

Delete a file.

```born
import fs

start
  out fs.remove("old.txt")
end
```

### `fs.size(str) int`

File size in bytes.

```born
import fs

start
  out fs.size("notes.txt")
end
```

### `fs.write(str, str) bool`

Write text to a file, replacing it. Returns true on success.

```born
import fs

start
  out fs.write("notes.txt", "hello")
end
```

### `fs.writeBytes(str, list int) bool`

Write a list of bytes to a file, replacing it.

```born
import fs

start
  out fs.writeBytes("data.bin", [104, 105])
end
```

## math

Numbers: roots, powers, trig, statistics, and number formatting. `math.PI` and `math.E` are constants.

```born
import math
```

### `math.abs(number) number`

Absolute value of an int or float.

```born
import math

start
  out math.abs(-5)
end
```

### `math.ceil(float) int`

Smallest int at or above x.

```born
import math

start
  out math.ceil(3.1)
end
```

### `math.cos(float) float`

Cosine of radians.

```born
import math

start
  out math.cos(0.0)
end
```

### `math.fixed(float, int) str`

Format a float with exactly N decimals, rounding half away from zero.

```born
import math

start
  out math.fixed(2.675, 2)
end
```

### `math.floor(float) int`

Largest int at or below x.

```born
import math

start
  out math.floor(3.9)
end
```

### `math.gcd(int, int) int`

Greatest common divisor of two ints (non-negative).

```born
import math

start
  out math.gcd(48, 36)
end
```

### `math.grouped(int) str`

Integer string with thousands separators, like 1,234,567.

```born
import math

start
  out math.grouped(1234567)
end
```

### `math.lcm(int, int) int`

Least common multiple of two ints (non-negative); overflow is an error.

```born
import math

start
  out math.lcm(4, 6)
end
```

### `math.max(number, number) number`

Larger of two numbers.

```born
import math

start
  out math.max(3, 7)
end
```

### `math.maxOf(list float) float`

Largest value in a list of floats; empty list is an error.

```born
import math

start
  out math.maxOf([3.0, 1.0, 2.0])
end
```

### `math.mean(list float) float`

Mean of a list of floats; empty list is an error.

```born
import math

start
  out math.mean([1.0, 2.0, 3.0, 4.0])
end
```

### `math.median(list float) float`

Median of a list of floats; empty list is an error.

```born
import math

start
  out math.median([3.0, 1.0, 2.0])
end
```

### `math.min(number, number) number`

Smaller of two numbers.

```born
import math

start
  out math.min(3, 7)
end
```

### `math.minOf(list float) float`

Smallest value in a list of floats; empty list is an error.

```born
import math

start
  out math.minOf([3.0, 1.0, 2.0])
end
```

### `math.pow(float, float) float`

base raised to exp.

```born
import math

start
  out math.pow(2.0, 10.0)
end
```

### `math.round(float) int`

Nearest int to x.

```born
import math

start
  out math.round(3.5)
end
```

### `math.sin(float) float`

Sine of radians.

```born
import math

start
  out math.sin(0.0)
end
```

### `math.sqrt(float) float`

Square root.

```born
import math

start
  out math.sqrt(16.0)
end
```

### `math.stddev(list float) float`

Population standard deviation of a list of floats.

```born
import math

start
  out math.stddev([2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0])
end
```

### `math.sum(list float) float`

Sum of a list of floats; empty list sums to 0.0.

```born
import math

start
  out math.sum([1.0, 2.0, 3.0])
end
```

### `math.variance(list float) float`

Population variance of a list of floats; empty list is an error.

```born
import math

start
  out math.variance([2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0])
end
```

## time

Wall clock and sleeping.

```born
import time
```

### `time.date() str`

Current date as text.

```born
import time

start
  out time.date()
end
```

### `time.millis() int`

Current Unix time in milliseconds.

```born
import time

start
  out time.millis()
end
```

### `time.now() int`

Current Unix time in seconds.

```born
import time

start
  out time.now()
end
```

### `time.sleep(int)`

Sleep for the given milliseconds.

```born
import time

start
  time.sleep(100)
end
```

## json

Read values out of JSON text by key path, and quote strings for JSON output.

```born
import json
```

### `json.escape(str) str`

text with JSON special characters escaped.

```born
import json

start
  out json.escape("a \"quote\"")
end
```

### `json.get(str, str) str`

String value of key in the top-level JSON object text. Non-string values return their JSON text.

```born
import json

start
  var text = "\{\"name\": \"Xay\"\}"
  out json.get(text, "name")
end
```

### `json.getBool(str, str) bool`

Boolean value of key in the top-level JSON object.

```born
import json

start
  var text = "\{\"ok\": true\}"
  out json.getBool(text, "ok")
end
```

### `json.getFloat(str, str) float`

Floating point value of key in the top-level JSON object.

```born
import json

start
  var text = "\{\"pi\": 3.5\}"
  out json.getFloat(text, "pi")
end
```

### `json.getInt(str, str) int`

Integer value of key in the top-level JSON object.

```born
import json

start
  var text = "\{\"age\": 21\}"
  out json.getInt(text, "age")
end
```

### `json.quote(str) str`

text escaped and wrapped in double quotes, as a JSON string.

```born
import json

start
  out json.quote("hello")
end
```

### `json.valid(str) bool`

Whether text is valid JSON.

```born
import json

start
  var text = "\{\"a\": 1\}"
  out json.valid(text)
end
```

## net

HTTP/HTTPS client. For raw TCP/UDP see `socket`; for serving see `server`. Not on the wasm target.

```born
import net
```

### `net.get(str) str`

HTTP/HTTPS GET; returns the response body. Certificates are always verified.

```born
import net

start
  out net.get("https://example.com/")
end
```

### `net.getH(str, map str str) str`

GET with custom headers (a map str str).

```born
import net

start
  var headers map str str = map()
  headers["Accept"] = "text/plain"
  out net.getH("https://example.com/", headers)
end
```

### `net.header(str) str`

Header of the most recent response (case-insensitive), or "".

```born
import net

start
  var page = net.get("https://example.com/")
  out net.header("Content-Type")
end
```

### `net.post(str, str) str`

HTTP/HTTPS POST with a text body; returns the response body.

```born
import net

start
  out net.post("https://example.com/echo", "hello")
end
```

### `net.postH(str, str, map str str) str`

POST with custom headers (a map str str).

```born
import net

start
  var headers map str str = map()
  headers["Content-Type"] = "text/plain"
  out net.postH("https://example.com/echo", "hello", headers)
end
```

### `net.status() int`

Status code of the most recent response, or 0 before any.

```born
import net

start
  var page = net.get("https://example.com/")
  out net.status()
end
```

## str

Strings are byte strings; `char*` and `grapheme*` functions count Unicode code points / grapheme clusters. Invalid UTF-8 in those is an error.

```born
import str
```

### `str.byte(str, int) int`

Byte at position i (0..255). Out of range is a runtime error.

```born
import str

start
  out str.byte("ABC", 0)
end
```

### `str.center(str, int, str) str`

Pad both sides to a code-point width (extra pad on the right).

```born
import str

start
  out str.center("hi", 6, "-")
end
```

### `str.char(int) str`

One-byte string for a code 0..255.

```born
import str

start
  out str.char(65)
end
```

### `str.charAt(str, int) str`

The i-th code point of s as a 1-character string. Out of range or invalid UTF-8 is a catchable runtime error.

```born
import str

start
  out str.charAt("hello", 1)
end
```

### `str.charLen(str) int`

Number of Unicode code points in s (UTF-8). Invalid UTF-8 is a catchable runtime error. len(s) counts bytes.

```born
import str

start
  out str.charLen("hello")
end
```

### `str.charSlice(str, int, int) str`

Characters start up to end of s, clamped like str.slice. Invalid UTF-8 is a catchable runtime error.

```born
import str

start
  out str.charSlice("hello", 1, 3)
end
```

### `str.chars(str) list str`

s split into its code points, one 1-character string each. Invalid UTF-8 is a catchable runtime error.

```born
import str

start
  out str.chars("abc")[2]
end
```

### `str.codePointAt(str, int) int`

The code point at character index i in s. Out of range or invalid UTF-8 is a catchable runtime error.

```born
import str

start
  out str.codePointAt("A", 0)
end
```

### `str.contains(str, str) bool`

Whether sub occurs in s.

```born
import str

start
  out str.contains("hello", "ell")
end
```

### `str.endsWith(str, str) bool`

Whether s ends with suf.

```born
import str

start
  out str.endsWith("hello", "lo")
end
```

### `str.fromCodePoint(int) str`

One-character string for a code point 0..1114111, excluding surrogates 55296..57343.

```born
import str

start
  out str.fromCodePoint(65)
end
```

### `str.graphemeLen(str) int`

Number of grapheme clusters in a string.

```born
import str

start
  out str.graphemeLen("hello")
end
```

### `str.graphemeSlice(str, int, int) str`

Slice by grapheme cluster indexes, clamped like str.charSlice.

```born
import str

start
  out str.graphemeSlice("hello", 1, 3)
end
```

### `str.graphemes(str) list str`

Split into grapheme clusters (user-perceived characters).

```born
import str

start
  out len(str.graphemes("hello"))
end
```

### `str.indexOf(str, str) int`

First position of sub in s, or -1.

```born
import str

start
  out str.indexOf("hello", "ll")
end
```

### `str.indexOfChar(str, str) int`

Character index of the first sub in s, or -1. Empty sub is 0. Both must be valid UTF-8.

```born
import str

start
  out str.indexOfChar("hello", "l")
end
```

### `str.join(list str, str) str`

Join parts with sep between them. Linear; prefer it over repeated +=.

```born
import str

start
  out str.join(["a", "b", "c"], "-")
end
```

### `str.lower(str) str`

ASCII and Latin-1 lower case (since 2.11.0); other code points and invalid bytes unchanged. Never fails.

```born
import str

start
  out str.lower("HELLO")
end
```

### `str.padLeft(str, int, str) str`

Pad on the left to a code-point width with a pad string.

```born
import str

start
  out str.padLeft("42", 5, "0")
end
```

### `str.padRight(str, int, str) str`

Pad on the right to a code-point width with a pad string.

```born
import str

start
  out str.padRight("42", 5, ".")
end
```

### `str.repeat(str, int) str`

s repeated n times.

```born
import str

start
  out str.repeat("ab", 3)
end
```

### `str.replace(str, str, str) str`

s with every from replaced by to.

```born
import str

start
  out str.replace("hello world", "world", "Born")
end
```

### `str.reverse(str) str`

s with its code points reversed (not grapheme clusters). Invalid UTF-8 is a catchable runtime error.

```born
import str

start
  out str.reverse("abc")
end
```

### `str.slice(str, int, int) str`

Bytes start up to end, clamped to the string; never fails on range.

```born
import str

start
  out str.slice("hello", 1, 3)
end
```

### `str.split(str, str) list str`

Parts of s separated by sep. Empty sep splits into single bytes.

```born
import str

start
  out str.split("a,b,c", ",")[1]
end
```

### `str.startsWith(str, str) bool`

Whether s starts with pre.

```born
import str

start
  out str.startsWith("hello", "he")
end
```

### `str.trim(str) str`

s without leading/trailing ASCII whitespace.

```born
import str

start
  out str.trim("  hello  ")
end
```

### `str.upper(str) str`

ASCII and Latin-1 upper case (since 2.11.0); other code points and invalid bytes unchanged. Never fails.

```born
import str

start
  out str.upper("hello")
end
```

### `str.validUtf8(str) bool`

Whether s is valid UTF-8. Never fails.

```born
import str

start
  out str.validUtf8("hello")
end
```

## os

Process, environment, and standard streams.

```born
import os
```

### `os.args() list str`

Command-line arguments after the program name.

```born
import os

start
  out len(os.args())
end
```

### `os.capture(list str) str`

Like os.run, but stdout is captured and returned. Nonzero exit is a failure.

```born
import os

start
  out os.capture(["git", "--version"])
end
```

### `os.cwd() str`

Current working directory.

```born
import os

start
  out os.cwd()
end
```

### `os.env(str) str`

Environment variable value, or "" when unset.

```born
import os

start
  out os.env("HOME")
end
```

### `os.err(str)`

Print text plus a newline to standard error.

```born
import os

start
  os.err("something failed")
end
```

### `os.exit(int)`

Exit the process immediately with a code.

```born
import os

start
  os.exit(0)
end
```

### `os.name() str`

Target the program was built for: "windows", "linux", or "wasm".

```born
import os

start
  out os.name()
end
```

### `os.readStdin(int) str`

Read at most maxBytes raw bytes from standard input (capped at 1 MiB per call). Returns "" at end of input and may return fewer bytes than asked; loop for an exact count. Shares the buffer with ask (since 2.9.0).

```born
import os

start
  out os.readStdin(100)
end
```

### `os.run(list str) int`

Run a program directly, no shell: a list str, program first. Returns the exit code.

```born
import os

start
  out os.run(["git", "--version"])
end
```

### `os.writeStdout(str)`

Write exactly these bytes to standard output, no newline added. For protocols that frame messages themselves (since 2.9.0).

```born
import os

start
  os.writeStdout("no newline")
end
```

## bit

64-bit bitwise operations on int.

```born
import bit
```

### `bit.and(int, int) int`

Bitwise AND.

```born
import bit

start
  out bit.and(12, 10)
end
```

### `bit.not(int) int`

Bitwise NOT (all 64 bits flipped).

```born
import bit

start
  out bit.not(0)
end
```

### `bit.or(int, int) int`

Bitwise OR.

```born
import bit

start
  out bit.or(12, 10)
end
```

### `bit.shl(int, int) int`

Shift left; count must be 0..63.

```born
import bit

start
  out bit.shl(1, 4)
end
```

### `bit.shr(int, int) int`

Arithmetic shift right (sign extends); count must be 0..63.

```born
import bit

start
  out bit.shr(-16, 2)
end
```

### `bit.ushr(int, int) int`

Logical shift right (zeros enter); count must be 0..63.

```born
import bit

start
  out bit.ushr(-16, 2)
end
```

### `bit.xor(int, int) int`

Bitwise XOR.

```born
import bit

start
  out bit.xor(12, 10)
end
```

## gc

The garbage collector: statistics, explicit collection, and pinning heap values for `ffi`.

```born
import gc
```

### `gc.allocations() int`

Heap allocations so far.

```born
import gc

start
  out gc.allocations()
end
```

### `gc.collect()`

Run a full garbage collection now.

```born
import gc

start
  gc.collect()
end
```

### `gc.collections() int`

Collections run so far.

```born
import gc

start
  out gc.collections()
end
```

### `gc.heapUsed() int`

Heap bytes ever bump-allocated.

```born
import gc

start
  out gc.heapUsed()
end
```

### `gc.liveBytes() int`

Live heap bytes measured at the last collection.

```born
import gc

start
  out gc.liveBytes()
end
```

### `gc.pin(value str|list|map|record) int`

UNSAFE: pin a heap value (str/list/map/record) against collection; returns its data address for ffi. Unpin when C is done.

```born
import gc

start
  var text = "pinned"
  var addr = gc.pin(text)
  out addr != 0
  out gc.unpin(addr)
end
```

### `gc.unpin(int) bool`

Release one gc.pin of this address. False when the address is not pinned.

```born
import gc

start
  var text = "pinned"
  var addr = gc.pin(text)
  out gc.unpin(addr)
end
```

## gui

One window per program, widgets, menus, timers, canvas, mouse, and keyboard. Not on the wasm target.

```born
import gui
```

### `gui.add(int, int)`

Place a widget in a row/col container; the container positions it.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var col = gui.col(16, 16, 8, 8)
  var title = gui.label("Hi", 0, 0, 200, 24)
  gui.add(col, title)
end
```

### `gui.button(str, int, int, int, int) int`

Create a button; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var save = gui.button("Save", 16, 56, 120, 32)
  out save
end
```

### `gui.canvas(int, int, int, int) int`

Pixel canvas widget for 2D drawing; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  out board
end
```

### `gui.canvasCircle(int, int, int, int, int)`

Filled circle on a canvas: id, cx, cy, r, color.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  gui.canvasCircle(board, 100, 80, 30, 255)
end
```

### `gui.canvasClear(int, int)`

Fill a canvas with a 0xRRGGBB color and drop its text.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  gui.canvasClear(board, 16777215)
end
```

### `gui.canvasLine(int, int, int, int, int, int)`

Line on a canvas: id, x1, y1, x2, y2, color.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  gui.canvasLine(board, 0, 0, 320, 240, 0)
end
```

### `gui.canvasPixel(int, int, int, int)`

One pixel on a canvas: id, x, y, color.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  gui.canvasPixel(board, 5, 5, 16711680)
end
```

### `gui.canvasPixelAt(int, int, int) int`

Canvas pixel color at x, y, or -1 outside.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  out gui.canvasPixelAt(board, 5, 5)
end
```

### `gui.canvasRect(int, int, int, int, int, int)`

Filled rectangle on a canvas: id, x, y, w, h, color.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  gui.canvasRect(board, 10, 10, 80, 40, 16711680)
end
```

### `gui.canvasText(int, int, int, str, int)`

Text on a canvas: id, x, y, text, color.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var board = gui.canvas(16, 16, 320, 240)
  gui.canvasText(board, 10, 10, "score", 0)
end
```

### `gui.changed(int) bool`

Whether this input or checkbox changed in the last poll.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var name = gui.input("", 16, 16, 200, 32)
  while gui.poll()
    if gui.changed(name)
      out gui.text(name)
    end
  end
end
```

### `gui.checkbox(str, int, int, int, int) int`

Create a checkbox with a label; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var agree = gui.checkbox("Agree", 16, 56, 160, 24)
  out agree
end
```

### `gui.checked(int) bool`

Whether a checkbox is checked.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var agree = gui.checkbox("Agree", 16, 16, 160, 24)
  out gui.checked(agree)
end
```

### `gui.clicked(int) bool`

Whether this button was clicked in the last poll.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var save = gui.button("Save", 16, 16, 120, 32)
  while gui.poll()
    if gui.clicked(save)
      out "saved"
    end
  end
end
```

### `gui.close()`

Close the window; the next gui.poll returns false.

```born
import gui

start
  gui.window("Hello", 480, 320)
  gui.close()
end
```

### `gui.col(int, int, int, int) int`

Column layout container: x, y, padding, gap. Add widgets with gui.add.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var col = gui.col(16, 16, 8, 8)
  out col
end
```

### `gui.h(int) int`

A widget's current height (containers auto-size).

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("Hi", 16, 16, 200, 24)
  out gui.h(title)
end
```

### `gui.height() int`

Current window client height in pixels.

```born
import gui

start
  gui.window("Hello", 480, 320)
  out gui.height()
end
```

### `gui.image(int, int, int, int, int) int`

Show a loaded image scaled to w x h; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var img = gui.loadImage("photo.png")
  var view = gui.image(img, 16, 16, 200, 150)
  out view
end
```

### `gui.imageHeight(int) int`

Pixel height of a loaded image.

```born
import gui

start
  var img = gui.loadImage("photo.png")
  out gui.imageHeight(img)
end
```

### `gui.imagePixelAt(int, int, int) int`

Loaded image pixel as A<<24|R<<16|G<<8|B, or -1 outside.

```born
import gui

start
  var img = gui.loadImage("photo.png")
  out gui.imagePixelAt(img, 0, 0)
end
```

### `gui.imageWidth(int) int`

Pixel width of a loaded image.

```born
import gui

start
  var img = gui.loadImage("photo.png")
  out gui.imageWidth(img)
end
```

### `gui.input(str, int, int, int, int) int`

Create a single-line text input; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var name = gui.input("", 16, 56, 200, 32)
  out name
end
```

### `gui.key() int`

Key code of the last poll's key event, or 0.

```born
import gui

start
  gui.window("Hello", 480, 320)
  while gui.poll()
    out gui.key()
  end
end
```

### `gui.keyHeld(int) bool`

Whether a key code is currently held down.

```born
import gui

start
  gui.window("Hello", 480, 320)
  out gui.keyHeld(65)
end
```

### `gui.keyPressed() bool`

Whether the last key event was a press (not release).

```born
import gui

start
  gui.window("Hello", 480, 320)
  while gui.poll()
    out gui.keyPressed()
  end
end
```

### `gui.label(str, int, int, int, int) int`

Create a multi-line label; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("Hello Born", 16, 16, 200, 24)
  out title
end
```

### `gui.list(int, int, int, int) int`

Create a selectable list box; returns the widget id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var items = gui.list(16, 16, 200, 160)
  gui.listAdd(items, "one")
end
```

### `gui.listAdd(int, str)`

Append a row to a list box.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var items = gui.list(16, 16, 200, 160)
  gui.listAdd(items, "one")
end
```

### `gui.listClear(int)`

Remove all rows from a list box.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var items = gui.list(16, 16, 200, 160)
  gui.listClear(items)
end
```

### `gui.loadImage(str) int`

Decode a BMP or PNG file; returns an image id. Works before gui.window.

```born
import gui

start
  var img = gui.loadImage("photo.png")
  out img
end
```

### `gui.menu(str) int`

Add a menu to the menu bar (top 28 px); returns the menu id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var file = gui.menu("File")
  out file
end
```

### `gui.menuClicked(int) bool`

Whether the last poll chose this menu item.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var file = gui.menu("File")
  var quit = gui.menuItem(file, "Quit")
  while gui.poll()
    if gui.menuClicked(quit)
      gui.close()
    end
  end
end
```

### `gui.menuItem(int, str) int`

Add an item to a menu; returns the item id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var file = gui.menu("File")
  var quit = gui.menuItem(file, "Quit")
  out quit
end
```

### `gui.menuSeparator(int) int`

Add a separator line to a menu.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var file = gui.menu("File")
  gui.menuSeparator(file)
end
```

### `gui.mouseDown() bool`

Whether the left mouse button is held.

```born
import gui

start
  gui.window("Hello", 480, 320)
  out gui.mouseDown()
end
```

### `gui.mouseX() int`

Last known mouse x in the window.

```born
import gui

start
  gui.window("Hello", 480, 320)
  out gui.mouseX()
end
```

### `gui.mouseY() int`

Last known mouse y in the window.

```born
import gui

start
  gui.window("Hello", 480, 320)
  out gui.mouseY()
end
```

### `gui.poll() bool`

Wait for the next GUI event; false when the window closed.

```born
import gui

start
  gui.window("Hello", 480, 320)
  while gui.poll()
  end
end
```

### `gui.redraw()`

Redraw the whole window now (after canvas drawing).

```born
import gui

start
  gui.window("Hello", 480, 320)
  gui.redraw()
end
```

### `gui.row(int, int, int, int) int`

Row layout container: x, y, padding, gap. Add widgets with gui.add.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var row = gui.row(16, 16, 8, 8)
  out row
end
```

### `gui.selected(int) int`

Selected row index of a list box, or -1.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var items = gui.list(16, 16, 200, 160)
  out gui.selected(items)
end
```

### `gui.setChecked(int, bool)`

Set a checkbox state.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var agree = gui.checkbox("Agree", 16, 16, 160, 24)
  gui.setChecked(agree, true)
end
```

### `gui.setImage(int, int)`

Swap the image shown by an image widget.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var a = gui.loadImage("a.png")
  var b = gui.loadImage("b.png")
  var view = gui.image(a, 16, 16, 200, 150)
  gui.setImage(view, b)
end
```

### `gui.setPos(int, int, int)`

Move a widget; a container's children follow.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("Hi", 16, 16, 200, 24)
  gui.setPos(title, 32, 48)
end
```

### `gui.setText(int, str)`

Set the text of a label, button, input, or checkbox.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("old", 16, 16, 200, 24)
  gui.setText(title, "new")
end
```

### `gui.stopTimer(int)`

Stop a timer.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var tick = gui.timer(1000)
  gui.stopTimer(tick)
end
```

### `gui.text(int) str`

Current text of a label, button, input, or checkbox.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var name = gui.input("Xay", 16, 16, 200, 32)
  out gui.text(name)
end
```

### `gui.timer(int) int`

Repeating timer every ms; wakes gui.poll. Returns the timer id.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var tick = gui.timer(1000)
  out tick
end
```

### `gui.timerFired(int) bool`

Whether this timer fired in the last poll.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var tick = gui.timer(1000)
  while gui.poll()
    if gui.timerFired(tick)
      out "tick"
    end
  end
end
```

### `gui.w(int) int`

A widget's current width (containers auto-size).

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("Hi", 16, 16, 200, 24)
  out gui.w(title)
end
```

### `gui.width() int`

Current window client width in pixels.

```born
import gui

start
  gui.window("Hello", 480, 320)
  out gui.width()
end
```

### `gui.window(str, int, int)`

Open the window (client area w x h). One window per program.

```born
import gui

start
  gui.window("Hello", 480, 320)
  while gui.poll()
  end
end
```

### `gui.x(int) int`

A widget's current x position.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("Hi", 16, 16, 200, 24)
  out gui.x(title)
end
```

### `gui.y(int) int`

A widget's current y position.

```born
import gui

start
  gui.window("Hello", 480, 320)
  var title = gui.label("Hi", 16, 16, 200, 24)
  out gui.y(title)
end
```

## thread

Threads, mutexes, and int channels. Not on the wasm target.

```born
import thread
```

### `thread.channel(int) int`

Create a bounded int channel with the given capacity.

```born
import thread

start
  var ch = thread.channel(4)
  out ch
end
```

### `thread.close(int)`

Close a channel; blocked receivers wake with an error.

```born
import thread

start
  var ch = thread.channel(4)
  thread.close(ch)
end
```

### `thread.detach(int)`

Let a thread run without joining it.

```born
import thread

fun worker(n int) int
  ret n
end

start
  var t = thread.spawn(worker, 1)
  thread.detach(t)
end
```

### `thread.id() int`

Id of the current thread (main thread is 0).

```born
import thread

start
  out thread.id()
end
```

### `thread.join(int) int`

Wait for a thread and return its result.

```born
import thread

fun worker(n int) int
  ret n * 2
end

start
  var t = thread.spawn(worker, 21)
  out thread.join(t)
end
```

### `thread.lock(int)`

Lock a mutex.

```born
import thread

start
  var m = thread.mutex()
  thread.lock(m)
  thread.unlock(m)
end
```

### `thread.mutex() int`

Create a mutex; returns its id.

```born
import thread

start
  var m = thread.mutex()
  out m
end
```

### `thread.recv(int) int`

Receive an int from a channel; blocks while empty.

```born
import thread

start
  var ch = thread.channel(4)
  thread.send(ch, 42)
  out thread.recv(ch)
end
```

### `thread.send(int, int)`

Send an int on a channel; blocks while full.

```born
import thread

start
  var ch = thread.channel(4)
  thread.send(ch, 42)
end
```

### `thread.sleep(int)`

Sleep the current thread for ms milliseconds.

```born
import thread

start
  thread.sleep(100)
end
```

### `thread.spawn(worker fun(int) int, arg int) int`

Start a thread running a bare fun(int) int function name with one int argument. Returns the thread id.

```born
import thread

fun worker(n int) int
  ret n * 2
end

start
  var t = thread.spawn(worker, 21)
  out thread.join(t)
end
```

### `thread.unlock(int)`

Unlock a mutex.

```born
import thread

start
  var m = thread.mutex()
  thread.lock(m)
  thread.unlock(m)
end
```

### `thread.yield()`

Yield the CPU to another thread.

```born
import thread

start
  thread.yield()
end
```

## server

HTTP/HTTPS server. Not on the wasm target.

```born
import server
```

### `server.accept(int) int`

Accept the next client; returns the client id.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  out client
end
```

### `server.body(int) str`

Body of the current request.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  if server.next(client)
    out server.body(client)
  end
end
```

### `server.close(int)`

Close a listening server; existing clients keep working.

```born
import server

start
  var srv = server.listen(8080)
  server.close(srv)
end
```

### `server.closeClient(int)`

Close a client connection and free its id.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  server.closeClient(client)
end
```

### `server.header(int, str) str`

Header of the current request, or "".

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  if server.next(client)
    out server.header(client, "User-Agent")
  end
end
```

### `server.listen(int) int`

Listen for HTTP on a port (dual-stack IPv6+IPv4); returns the server id.

```born
import server

start
  var srv = server.listen(8080)
  out srv
end
```

### `server.listen6(int) int`

Listen for HTTP on a port, IPv6 only; returns the server id.

```born
import server

start
  var srv = server.listen6(8080)
  out srv
end
```

### `server.listenTls(int, str, str) int`

Listen for HTTPS on a port (dual-stack) with PEM cert and key files; returns the server id.

```born
import server

start
  var srv = server.listenTls(8443, "cert.pem", "key.pem")
  out srv
end
```

### `server.listenTls6(int, str, str) int`

Listen for HTTPS on a port, IPv6 only, with PEM cert and key files; returns the server id.

```born
import server

start
  var srv = server.listenTls6(8443, "cert.pem", "key.pem")
  out srv
end
```

### `server.method(int) str`

Method of the current request.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  if server.next(client)
    out server.method(client)
  end
end
```

### `server.next(int) bool`

Read the next request from a client; false when it disconnects.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  while server.next(client)
    server.respond(client, 200, "text/plain", "hello")
  end
end
```

### `server.path(int) str`

Path of the current request.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  if server.next(client)
    out server.path(client)
  end
end
```

### `server.respond(int, int, str, str)`

Respond to the current request: client, status, content type, body.

```born
import server

start
  var srv = server.listen(8080)
  var client = server.accept(srv)
  if server.next(client)
    server.respond(client, 200, "text/plain", "hello")
  end
end
```

## crypto

SHA-256, HMAC, OS random bytes, hex, and base64. There is no cipher; a hash is not encryption.

```born
import crypto
```

### `crypto.base64Decode(str) str`

Base64 as text. Invalid base64 is an error.

```born
import crypto

start
  out crypto.base64Decode("aGVsbG8=")
end
```

### `crypto.base64DecodeBytes(str) list int`

Base64 as bytes. Invalid base64 is an error.

```born
import crypto

start
  out crypto.base64DecodeBytes("aGk=")[0]
end
```

### `crypto.base64Encode(str) str`

Text as base64.

```born
import crypto

start
  out crypto.base64Encode("hello")
end
```

### `crypto.base64EncodeBytes(list int) str`

Bytes as base64.

```born
import crypto

start
  out crypto.base64EncodeBytes([104, 105])
end
```

### `crypto.hexDecode(str) list int`

Hex text (either case) as bytes. Invalid hex is an error.

```born
import crypto

start
  out crypto.hexDecode("6869")[0]
end
```

### `crypto.hexEncode(list int) str`

Bytes as lowercase hex text.

```born
import crypto

start
  out crypto.hexEncode([104, 105])
end
```

### `crypto.hmac(str, str) str`

HMAC-SHA256 of msg under key, as lowercase hex.

```born
import crypto

start
  out crypto.hmac("key", "message")
end
```

### `crypto.randomBytes(int) list int`

n bytes from the OS random source. Fails clearly where none exists (wasm).

```born
import crypto

start
  out len(crypto.randomBytes(16))
end
```

### `crypto.sha256(str) str`

SHA-256 of text as lowercase hex.

```born
import crypto

start
  out crypto.sha256("abc")
end
```

### `crypto.sha256Bytes(list int) list int`

SHA-256 of bytes as a list of 32 bytes.

```born
import crypto

start
  out len(crypto.sha256Bytes([97, 98, 99]))
end
```

## db

Embedded persistent key-value store: tables of string keys to binary-safe string values, CRC-checked on open. One handle is not thread-safe.

```born
import db
```

### `db.close(int)`

Close a database handle. Later use of it is an error.

```born
import db

start
  var db = db.open("app.db")
  db.close(db)
end
```

### `db.count(int, str) int`

Number of keys in a table.

```born
import db

start
  var db = db.open("app.db")
  out db.count(db, "users")
end
```

### `db.delete(int, str, str) bool`

Delete table/key and persist. False when it did not exist.

```born
import db

start
  var db = db.open("app.db")
  out db.delete(db, "users", "xay")
end
```

### `db.get(int, str, str) str`

Value for table/key. A missing key is an error; db.has tests first.

```born
import db

start
  var db = db.open("app.db")
  out db.get(db, "users", "xay")
end
```

### `db.has(int, str, str) bool`

Whether table/key exists.

```born
import db

start
  var db = db.open("app.db")
  out db.has(db, "users", "xay")
end
```

### `db.keys(int, str) list str`

Sorted keys in a table.

```born
import db

start
  var db = db.open("app.db")
  out len(db.keys(db, "users"))
end
```

### `db.open(str) int`

Open (or create) an embedded database file; returns the handle. A corrupt file is an error.

```born
import db

start
  var db = db.open("app.db")
  out db
end
```

### `db.put(int, str, str, str) bool`

Store value under table/key and persist it. Binary-safe.

```born
import db

start
  var db = db.open("app.db")
  out db.put(db, "users", "xay", "admin")
end
```

### `db.tables(int) list str`

Sorted names of tables that hold at least one key.

```born
import db

start
  var db = db.open("app.db")
  out len(db.tables(db))
end
```

## regex

Regular expressions with bounded backtracking; a too-expensive pattern is an error, never a hang.

```born
import regex
```

### `regex.find(str, str) str`

First match of pattern in text, or empty when there is none.

```born
import regex

start
  out regex.find("[0-9]+", "abc123")
end
```

### `regex.findAll(str, str) list str`

All non-overlapping matches of pattern in text.

```born
import regex

start
  out len(regex.findAll("[0-9]+", "a1 b22"))
end
```

### `regex.match(str, str) bool`

Whether pattern matches anywhere in text. Anchor with ^...$ for a full match.

```born
import regex

start
  out regex.match("[0-9]+", "abc123")
end
```

### `regex.replace(str, str, str) str`

text with every match replaced by the literal replacement.

```born
import regex

start
  out regex.replace("[0-9]+", "a1b2", "#")
end
```

### `regex.split(str, str) list str`

text split at every match of pattern.

```born
import regex

start
  out regex.split("[,;]", "a,b;c")[2]
end
```

## zip

Zip archives: deflate write, CRC-verified read, traversal entry names rejected.

```born
import zip
```

### `zip.has(str, str) bool`

Whether a zip archive holds an entry.

```born
import zip

start
  out zip.has("out.zip", "a.txt")
end
```

### `zip.list(str) list str`

Entry names in a zip archive, in archive order.

```born
import zip

start
  out len(zip.list("out.zip"))
end
```

### `zip.read(str, str) str`

Contents of one zip entry, CRC-verified. Binary-safe.

```born
import zip

start
  out zip.read("out.zip", "a.txt")
end
```

### `zip.write(str, list str, list str) bool`

Write a zip archive (deflate) with the given entry names and contents.

```born
import zip

start
  out zip.write("out.zip", ["a.txt"], ["hello"])
end
```

## csv

CSV text with quoted fields, embedded commas/newlines, and CRLF.

```born
import csv
```

### `csv.parse(str) list list str`

Parse CSV text into rows of fields. Quoted fields may hold commas, quotes, and newlines.

```born
import csv

start
  out csv.parse("a,b\n1,2\n")[1][0]
end
```

### `csv.parseLine(str) list str`

Parse one CSV row into fields.

```born
import csv

start
  out csv.parseLine("a,\"b,c\"")[1]
end
```

### `csv.write(list list str) str`

Rows as CSV text with CRLF row ends; fields are quoted only when needed.

```born
import csv

start
  out csv.write([["a", "b"], ["1", "2"]])
end
```

### `csv.writeLine(list str) str`

One row as CSV text, without a trailing newline.

```born
import csv

start
  out csv.writeLine(["a", "b,c"])
end
```

## audio

Tones and WAV playback where the platform has audio; honest `false` where it does not.

```born
import audio
```

### `audio.beep(int, int) bool`

Play a tone: frequency Hz, duration ms. False when no audio output is available.

```born
import audio

start
  out audio.beep(880, 200)
end
```

### `audio.playWav(str) bool`

Play a WAV file to completion. False when no audio output is available.

```born
import audio

start
  out audio.playWav("sound.wav")
end
```

## notify

Desktop/Android notifications where available; honest `false` where not.

```born
import notify
```

### `notify.show(str, str) bool`

Show a desktop/Android notification. False where notifications are unavailable.

```born
import notify

start
  out notify.show("Born", "Build finished")
end
```

## game

Pure game math helpers.

```born
import game
```

### `game.circleHit(float, float, float, float, float, float) bool`

Whether two circles (x, y, r each) touch or overlap.

```born
import game

start
  out game.circleHit(0.0, 0.0, 5.0, 6.0, 0.0, 5.0)
end
```

### `game.clamp(float, float, float) float`

x limited to the lo..hi range (bounds may be given in either order).

```born
import game

start
  out game.clamp(15.0, 0.0, 10.0)
end
```

### `game.distance(float, float, float, float) float`

Distance between two points.

```born
import game

start
  out game.distance(0.0, 0.0, 3.0, 4.0)
end
```

### `game.lerp(float, float, float) float`

Linear interpolation from a to b by t (t is not clamped).

```born
import game

start
  out game.lerp(0.0, 100.0, 0.25)
end
```

### `game.rectHit(float, float, float, float, float, float, float, float) bool`

Whether two rectangles (x, y, w, h each) overlap with positive area.

```born
import game

start
  out game.rectHit(0.0, 0.0, 10.0, 10.0, 5.0, 5.0, 10.0, 10.0)
end
```

## ffi

UNSAFE foreign functions: load a native `.dll`/`.so` and call C functions. A wrong signature can crash the program. Not on the wasm target.

```born
import ffi
```

### `ffi.callFloat(int, str, list float) float`

UNSAFE: call a C function with double arguments (max 8) returning double.

```born
import ffi

start
  var lib = ffi.load("libm.so.6")
  out ffi.callFloat(lib, "sqrt", [16.0])
end
```

### `ffi.callInt(int, str, list int) int`

UNSAFE: call a C function with integer/pointer arguments (max 8); returns integer/pointer.

```born
import ffi

start
  var lib = ffi.load("libc.so.6")
  out ffi.callInt(lib, "abs", [-42])
end
```

### `ffi.callStr(int, str, list int) str`

UNSAFE: call a C function returning char*; the string is copied. NULL is an error.

```born
import ffi

start
  var lib = ffi.load("libc.so.6")
  out ffi.callStr(lib, "strerror", [2])
end
```

### `ffi.callVoid(int, str, list int) bool`

UNSAFE: call a C void function with integer/pointer arguments (max 8).

```born
import ffi

start
  var lib = ffi.load("libc.so.6")
  out ffi.callVoid(lib, "srand", [1])
end
```

### `ffi.close(int) bool`

Unload a library handle. Pointers from it must not be used afterwards.

```born
import ffi

start
  var lib = ffi.load("libc.so.6")
  out ffi.close(lib)
end
```

### `ffi.cstr(str) int`

NUL-terminated copy of text as a pointer for C calls; free with ffi.freeCstr.

```born
import ffi

start
  var text = ffi.cstr("hello")
  out text
end
```

### `ffi.freeCstr(int) bool`

Free a pointer from ffi.cstr. C must not use it afterwards.

```born
import ffi

start
  var text = ffi.cstr("hello")
  out ffi.freeCstr(text)
end
```

### `ffi.has(int, str) bool`

Whether the library exports a function with this name.

```born
import ffi

start
  var lib = ffi.load("libc.so.6")
  out ffi.has(lib, "strlen")
end
```

### `ffi.load(str) int`

UNSAFE: load a native shared library (.dll/.so); returns a handle. Only load libraries you trust.

```born
import ffi

start
  var lib = ffi.load("libc.so.6")
  out lib
end
```

### `ffi.readCstr(int) str`

Copy a NUL-terminated C string at a pointer into a Born string.

```born
import ffi

start
  var text = ffi.cstr("hello")
  out ffi.readCstr(text)
end
```

## socket

Raw TCP and UDP sockets. Data is binary-safe strings. Default timeout 30 seconds; `socket.setTimeout(id, 0)` waits forever. No TLS here (use `net`/`server`). Not on the wasm target.

```born
import socket
```

### `socket.accept(int) int`

Accept the next TCP connection on a listener; returns the new socket id.

```born
import socket

start
  var listener = socket.listen(8080)
  var peer = socket.accept(listener)
  out peer
end
```

### `socket.close(int) bool`

Close a socket. False when the id is bad or already closed.

```born
import socket

start
  var listener = socket.listen(0)
  out socket.close(listener)
end
```

### `socket.connect(str, int) int`

TCP connect to host:port (name, IPv4, or IPv6); returns the socket id.

```born
import socket

start
  var conn = socket.connect("127.0.0.1", 8080)
  out conn
end
```

### `socket.fromHost(int) str`

Sender host of the last datagram received on this UDP socket.

```born
import socket

start
  var udp = socket.udpBind(9000)
  var data = socket.recvFrom(udp, 4096)
  out socket.fromHost(udp)
end
```

### `socket.fromPort(int) int`

Sender port of the last datagram received on this UDP socket.

```born
import socket

start
  var udp = socket.udpBind(9000)
  var data = socket.recvFrom(udp, 4096)
  out socket.fromPort(udp)
end
```

### `socket.listen(int) int`

TCP listener on a port (0 picks a free port, dual-stack); returns the socket id.

```born
import socket

start
  var listener = socket.listen(0)
  out socket.localPort(listener)
end
```

### `socket.localPort(int) int`

Local port this socket is bound to (after listen/udpBind with port 0).

```born
import socket

start
  var listener = socket.listen(0)
  out socket.localPort(listener)
end
```

### `socket.recv(int, int) str`

Receive up to maxBytes from a TCP socket. Empty string means the peer closed; timeout is an error.

```born
import socket

start
  var conn = socket.connect("127.0.0.1", 8080)
  out socket.recv(conn, 4096)
end
```

### `socket.recvFrom(int, int) str`

Receive one UDP datagram (up to maxBytes). Sender via socket.fromHost/fromPort.

```born
import socket

start
  var udp = socket.udpBind(9000)
  out socket.recvFrom(udp, 4096)
end
```

### `socket.send(int, str) int`

Send all of data on a TCP socket; returns the byte count. Binary-safe.

```born
import socket

start
  var conn = socket.connect("127.0.0.1", 8080)
  out socket.send(conn, "hello")
end
```

### `socket.sendTo(int, str, int, str) int`

Send one UDP datagram to host:port; returns the byte count. Binary-safe.

```born
import socket

start
  var udp = socket.udpBind(0)
  out socket.sendTo(udp, "127.0.0.1", 9000, "ping")
end
```

### `socket.setTimeout(int, int) bool`

Timeout in ms for recv/send/accept/recvFrom; 0 waits forever. Default 30000.

```born
import socket

start
  var conn = socket.connect("127.0.0.1", 8080)
  out socket.setTimeout(conn, 5000)
end
```

### `socket.udpBind(int) int`

UDP socket bound to a local port (0 picks a free port); returns the socket id.

```born
import socket

start
  var udp = socket.udpBind(0)
  out socket.localPort(udp)
end
```

## stream

Buffered file streams (64 KiB buffers) for large files: line and byte reads/writes without loading the file whole. Works on the wasm target's virtual file system.

```born
import stream
```

### `stream.close(int) bool`

Flush (writers) and close a stream. False when already closed.

```born
import stream

start
  var w = stream.openWrite("out.txt")
  out stream.close(w)
end
```

### `stream.eof(int) bool`

Whether a reader has reached end of file (no buffered bytes left).

```born
import stream

start
  var r = stream.openRead("big.txt")
  out stream.eof(r)
end
```

### `stream.flush(int) bool`

Write buffered bytes to the file now.

```born
import stream

start
  var w = stream.openWrite("out.txt")
  stream.write(w, "hello")
  out stream.flush(w)
end
```

### `stream.openAppend(str) int`

Open a buffered file writer appending to the end; returns the stream id.

```born
import stream

start
  var w = stream.openAppend("log.txt")
  out w
end
```

### `stream.openRead(str) int`

Open a buffered file reader; returns the stream id.

```born
import stream

start
  var r = stream.openRead("big.txt")
  out r
end
```

### `stream.openWrite(str) int`

Open a buffered file writer (truncates); returns the stream id.

```born
import stream

start
  var w = stream.openWrite("out.txt")
  out w
end
```

### `stream.readBytes(int, int) list int`

Up to n bytes as a list of byte values; fewer at end of file.

```born
import stream

start
  var r = stream.openRead("data.bin")
  out len(stream.readBytes(r, 100))
end
```

### `stream.readLine(int) str`

Next line without its newline. Empty plus stream.eof true at end of file.

```born
import stream

start
  var r = stream.openRead("big.txt")
  out stream.readLine(r)
end
```

### `stream.write(int, str) bool`

Buffer text for writing; flushed when full, on flush, or on close.

```born
import stream

start
  var w = stream.openWrite("out.txt")
  out stream.write(w, "hello")
end
```

### `stream.writeBytes(int, list int) bool`

Buffer a list of byte values for writing.

```born
import stream

start
  var w = stream.openWrite("data.bin")
  out stream.writeBytes(w, [104, 105])
end
```

### `stream.writeLine(int, str) bool`

Buffer text plus a newline for writing.

```born
import stream

start
  var w = stream.openWrite("out.txt")
  out stream.writeLine(w, "hello")
end
```

## big

Exact arbitrary-precision integers as decimal strings. Division truncates toward zero; the remainder takes the dividend's sign.

```born
import big
```

### `big.add(str, str) str`

Exact sum of two big integer strings.

```born
import big

start
  out big.add("12345678901234567890", "1")
end
```

### `big.cmp(str, str) int`

Compare big integers: -1, 0, or 1.

```born
import big

start
  out big.cmp("1000", "999")
end
```

### `big.div(str, str) str`

Truncating quotient of two big integer strings; division by zero is an error.

```born
import big

start
  out big.div("-100", "7")
end
```

### `big.fromInt(int) str`

Big integer string from an int.

```born
import big

start
  out big.fromInt(42)
end
```

### `big.mod(str, str) str`

Remainder of big division; sign follows the dividend.

```born
import big

start
  out big.mod("-100", "7")
end
```

### `big.mul(str, str) str`

Exact product of two big integer strings.

```born
import big

start
  out big.mul("99999999999999999999", "9")
end
```

### `big.pow(str, int) str`

Big integer to a non-negative int power, exact.

```born
import big

start
  out big.pow("2", 64)
end
```

### `big.sub(str, str) str`

Exact difference of two big integer strings.

```born
import big

start
  out big.sub("100000000000000000000", "1")
end
```

## dec

Exact fixed-point decimals as strings, for money-safe arithmetic. Add/sub keep the larger scale, mul adds scales, div/round round half away from zero.

```born
import dec
```

### `dec.add(str, str) str`

Exact decimal sum; result scale is the larger input scale.

```born
import dec

start
  out dec.add("0.1", "0.2")
end
```

### `dec.cmp(str, str) int`

Compare decimals: -1, 0, or 1.

```born
import dec

start
  out dec.cmp("1.10", "1.1")
end
```

### `dec.div(str, str, int) str`

Decimal quotient at the given scale, rounding half away from zero.

```born
import dec

start
  out dec.div("100", "3", 2)
end
```

### `dec.mul(str, str) str`

Exact decimal product; result scale is the sum of input scales.

```born
import dec

start
  out dec.mul("19.99", "3")
end
```

### `dec.round(str, int) str`

Round a decimal to the given scale, half away from zero.

```born
import dec

start
  out dec.round("2.675", 2)
end
```

### `dec.sub(str, str) str`

Exact decimal difference; result scale is the larger input scale.

```born
import dec

start
  out dec.sub("5", "5.00")
end
```
