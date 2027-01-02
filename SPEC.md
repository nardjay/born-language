# Born Language Specification

Born is a programming language designed to be easy for humans and AI to
write, and stupidly fast to run. It has a C++-like structure with cleaner
syntax, and it compiles directly to native x86-64 machine code or,
since 2.7.0, to a WebAssembly module. There is
no interpreter and no transpiler: a Born program becomes a native
executable or a real `.wasm` module.

- Target platforms: Windows PC (`.exe`) and Linux (ELF) with the same
  semantics, plus WebAssembly (`.wasm`, section 13.2) for the console
  core of the language.
- Source files use the `.born` extension.
- Born is open source under the MIT license (see `LICENSE`).

This document is the complete reference for the language: grammar,
semantics, the standard library, error behavior, and the compiler CLI.
A reader who follows this specification can write correct Born programs.

## 1. Design principles

- **Easy to write.** One clear way to do each thing. Readable symbols and
  short keywords. No semicolons, no braces for blocks.
- **Stupidly fast.** Direct native x86-64 machine code, no runtime
  interpreter in the way.
- **Small core, tools by import.** The core language is deliberately
  small. Heavier tools live in importable standard library modules
  (`fs`, `net`, `json`, `math`, `time`, `str`, `os`, `bit`, `gc`) and are only present
  when imported. A program can also be split across files with
  `import "helper.born"` (section 3.1).
- **Clear errors.** Compile errors point at the exact position and
  suggest corrections for mistyped names. Failures at run time are
  explicit: `try ... else err ... end` handles them, `fail` raises
  them, and library failures are never silent (section 11).

Non-goals: Born has no package manager, no classes or OOP, and no
English-sentence syntax. The GUI (section 10.10) is deliberately
small: one window, five widgets, poll events. Memory is garbage-collected
(section 12); there is no manual free.

## 2. Lexical structure

### 2.1 Keywords

Born has exactly 23 keywords:

```text
start end fun ret var fix if else for while
break continue import type out ask and or not
true false try fail
```

Keywords cannot be used as variable, function, or type names.

The built-in type names `int`, `float`, `bool`, `str`, `list`, and
`map` are used in type annotations (section 4). The built-in
functions `int(x)`, `float(x)`, `str(x)`, `len(x)`, `push(xs, value)`,
`map()`, `has(m, key)`, `erase(m, key)`, `keys(m)`, and `sort(xs)`
are described in section 9.

### 2.2 Comments

A comment starts with `//` and runs to the end of the line.

```text
// this is a comment
var age = 20   // comments may follow code
```

### 2.3 Identifiers

An identifier is a name for a variable, function, type, field, or
parameter. Identifiers consist of letters, digits, and underscores, and
do not start with a digit.

### 2.4 Literals

| Kind   | Examples                          |
|--------|-----------------------------------|
| `int`  | `42`, `0`, `-7` (unary minus)     |
| `float`| `3.14`, `0.5`, `-2.25`            |
| `bool` | `true`, `false`                   |
| `str`  | `"hello"`                         |
| list   | `[1, 2, 3]`, `["sword", "shield"]`|

String literals are written in double quotes. The escape sequences are:

| Escape | Meaning        |
|--------|----------------|
| `\n`   | newline        |
| `\t`   | tab            |
| `\"`   | double quote   |
| `\\`   | backslash      |
| `\{`   | literal `{`    |
| `\}`   | literal `}`    |

Inside a string literal, `{expr}` interpolates an expression: the
expression is evaluated, converted to text, and inserted into the
string. The expression may be a variable or any expression.

```text
var name = "Xay"
var age = 20
out "hello {name}, age {age}"     // hello Xay, age 20
out "next year: {age + 1}"         // next year: 21
out "literal brace: \{name\}"      // literal brace: {name}
```

### 2.5 Statements and blocks

There are no semicolons. Each statement is written on its own line.
Blocks are not marked with braces; every block closes with the keyword
`end`.

```text
if age >= 18
  out "adult"
end
```

## 3. Program structure

The main file of a Born program contains, at the top level:

- `import` declarations,
- global `fix` and `var` declarations,
- `type` record declarations,
- `fun` function definitions,
- exactly one `start ... end` block, the program entry point.

```text
import fs

fix PI = 3.14

type Player
  name str
  hp int
end

fun add(a int, b int) int
  ret a + b
end

start
  out add(2, 3)
end
```

Rules:

- There is exactly one `start ... end` block per program. Execution
  begins there, like `int main()` in C++.
- Functions and types are visible throughout the whole file. The
  compiler collects all declarations before checking bodies, so a
  function may be called from code that appears before its definition,
  and functions may call themselves (recursion) and each other.
- Global variables are allowed. Global initializers run in the order
  they are written, before `start` begins.
- A standard library module must be imported before use
  (section 10). Module imports are per file: a file may use `fs`
  only if that file itself says `import fs`.

### 3.1 Multi-file programs

`import "helper.born"` brings another Born file into the program.
The path is relative to the importing file (subfolders work:
`import "lib/helper.born"`). The imported file's functions, types,
and globals become part of the program and can be used directly, by
name, from every file:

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
  out shout("xay")     // hello xay
end
```

Rules:

- Only the main file may contain `start`. An imported file with a
  `start` block is a compile error.
- Imported files may import further files. A file imported more than
  once (directly or through different paths) is included once.
- Circular imports are a compile error that names the cycle.
- Plain imports share one program-wide namespace: defining the
  same function, type, or global in two plainly-imported files is
  a compile error naming both files. Namespaced imports
  (section 3.2) and packages (section 3.3) do not collide.
- Global initializers run before `start`, imported files first (in
  import order), then the main file's globals.
- Compile errors in an imported file report that file and line.
- A missing imported file is a compile error at the import line.
- Standard library modules are per file: a file must `import fs`
  itself to use `fs`, even if another file in the program imports
  it. Using a module the file did not import is a compile error
  naming the missing `import` line.

### 3.2 Namespaces

`import "mathx.born" as mathx` imports a file as its own
namespace. Only declarations marked `pub` are visible through the
alias; everything else is private to the module.

```text
// mathx.born
pub fix TAU = 6.283185307

pub type Vec
  x int
  y int
end

fun double(n int) int
  ret n * 2
end

pub fun describe(n int) str
  ret "mathx doubled {n} to {double(n)}"
end
```

```text
// main.born
import "mathx.born" as mathx
import "textx.born" as textx

start
  out mathx.describe(21)     // mathx doubled 21 to 42
  out textx.describe(21)     // same name, different namespace
  var v = mathx.Vec { x: 3, y: 4 }
  out mathx.TAU
end
```

Rules:

- `pub` is a contextual word, not a 24th keyword: `pub fun`,
  `pub type`, `pub fix`, and `pub var` at the top level export a
  declaration. `pub` and `as` remain usable as ordinary names
  elsewhere.
- Access through an alias covers functions (`mathx.describe(21)`),
  constants and variables (`mathx.TAU`, `mathx.counter = 1`,
  `mathx.counter += 1`), record types in annotations and literals
  (`var v mathx.Vec`, `list mathx.Vec`, `mathx.Vec { x: 3, y: 4 }`),
  and `thread.spawn(mathx.worker, 1)`.
- A private name is a compile error:
  `'double' is private in module 'mathx' (mark it pub to export it)`.
  An unknown name is a compile error:
  `module 'mathx' has no 'nope'`.
- The alias must not be a standard library module name, a keyword,
  another alias in the same file, or a top-level name in the same
  file. A local variable with the alias's name shadows the alias
  for field access (`mathx.x` reads the local's field).
- A namespaced module is its entry file plus every file it
  plain-imports, transitively: plain imports inside a namespaced
  file join that namespace, and their `pub` declarations are
  exported through the entry alias. Inside the namespace, names
  are used unqualified; import each internal file you use.
  Namespaced imports inside a module are separate namespaces.
- Importing the same module file under several aliases, or from
  several files, is one module instance: its globals are shared.
  The same file plain-imported at program level and also imported
  as a namespace (or internal to two namespaces) is two separate
  instances with separate globals.
- Plain `import "helper.born"` is unchanged: all of its names are
  visible unqualified, `pub` or not.
- Namespaces work on every target, including WebAssembly.

### 3.3 Packages

A package is a folder with a `born.toml` manifest. A program
imports a dependency by name; the package name is its namespace
alias:

```text
import "mathx"
import "textx" as tx

start
  out mathx.describe(21)
  out tx.describe(21)
end
```

The manifest is a small TOML subset:

```toml
[package]
name = "app"
version = "0.1.0"
main = "main.born"

[dependencies]
mathx = { git = "https://github.com/user/mathx", tag = "v1.0.0" }
textx = { git = "https://github.com/user/textx", branch = "main" }
localx = { path = "../localx" }
```

- Package names are lowercase letters, digits, and underscores,
  starting with a letter, so a name is always a valid alias.
- A dependency is a git URL with at most one of `tag`, `branch`,
  or `rev`, or a local `path`. A plain string dependency is a git
  URL with no ref. There is no central registry in this version;
  git is the distribution mechanism.
- The entry file is `[package] main`, else `main.born`, else
  `<name>.born`, else `src/main.born`. It must stay inside the
  package folder. A dependency's manifest name must match the
  dependency name.
- Transitive dependencies are resolved flat: two packages asking
  for the same dependency name with different sources or refs is
  a conflict error; identical requests are shared.
- `born install` fetches git dependencies into a cache
  (`$BORN_CACHE`, else `~/.born/cache`) using the system `git`,
  and writes `born.lock` next to the manifest with each
  package's source, ref, commit, and a SHA-256 hash of its files.
  Installing never runs package code.
- `born build` and `born check` resolve dependencies from the
  nearest `born.toml` at or above the source file (then the
  current folder), verify every package against `born.lock`
  before compiling, and fail on a hash mismatch. With
  `--offline` nothing is fetched: the cache and path dependencies
  must already satisfy the lock.
- `born init [name]` creates `born.toml` and a hello `main.born`.
  `born add <git-url>[@ref]` and `born add --path <dir>` add a
  dependency, install it, and update the lock.
- `born build` with no file builds the manifest's `main` and
  names the executable after the package.
- Importing a package that is not a resolved dependency is a
  compile error naming the fix:
  `unknown package 'mathx' (add it to born.toml dependencies and run: born install)`.
- Package imports need the file system, so they do not resolve in
  the browser playground; namespaced file imports do.


## 4. Types

| Type       | Meaning                          | Example values        |
|------------|----------------------------------|-----------------------|
| `int`      | 64-bit signed integer            | `42`, `-7`            |
| `float`    | 64-bit floating point            | `3.14`, `0.5`         |
| `bool`     | boolean                          | `true`, `false`       |
| `str`      | text string                      | `"hello"`             |
| `list T`   | list of elements of type `T`     | `[1, 2, 3]`           |
| `map str T`| hash map from `str` keys to `T`  | `map()` (see below)   |
| record     | a `type` declared by the program | `Player { ... }`      |

A list type is written `list` followed by the element type:
`list int`, `list str`, `list float`, and so on. A record type is
written by its declared name, for example `Player`.

Type annotations are optional where the compiler can infer the type
from the initializer:

```text
var name = "Xay"       // inferred str
var age int = 20       // annotated int
var scores list int = [10, 20, 30]
```

An empty list has no elements to infer from, so it requires an
annotation:

```text
var xs list int = []
```

A map is created with `map()` and likewise needs its type written:

```text
var symbols map str int = map()
symbols["main"] = 4096
out symbols["main"]              // 4096
out has(symbols, "helper")       // false
```

Map keys are always `str`; values can be any type, including lists,
records, and other maps. Reading a missing key is a runtime error
(section 11), catchable with `try`; test with `has` first when a key
may be absent. Writing an existing key replaces its value.
`erase(m, key)` removes a key and returns whether it was present.
`keys(m)` returns the keys as a `list str`, and `for k in m` visits
keys, both in deterministic insertion order (re-inserting an erased
key puts it at the end). `len(m)` is the number of entries. Maps are
hash tables: lookup and insert stay fast at compiler symbol-table
sizes (100k entries is routine).

Numeric promotion: when an `int` and a `float` are combined in an
arithmetic or comparison operation, the `int` is promoted to `float`
and the result is `float`.

```text
out 1 + 0.5      // 1.5 (float)
out 7 / 2        // 3 (int division, truncating)
out 7.0 / 2      // 3.5 (float division)
```

## 5. Variables and assignment

`var` declares a mutable variable. `fix` declares a constant whose
value cannot be changed after declaration.

```text
var count = 0
fix PI = 3.14

count = count + 1
count += 1       // same as count = count + 1
count -= 1
count *= 2
count /= 2
```

- Assignment uses `=`. The compound forms `+=`, `-=`, `*=`, and `/=`
  combine an operation with assignment and are optional shortcuts.
- Assigning to a `fix` constant is a compile error.
- Variables may be declared at global scope (section 3) or inside
  `start`, functions, and blocks.
- A variable must be declared before it is used in its scope.

## 6. Expressions and operators

### 6.1 Arithmetic

```text
+  -  *  /  %
```

- `+`, `-`, `*`, `/` work on `int` and `float`.
- `int / int` is truncating integer division: `7 / 2` is `3`.
- `%` is the remainder operator on `int` values: `7 % 3` is `1`.
- Unary `-` negates a number: `-x`.
- `+` on two strings concatenates them: `"hello " + name`.
- Division by zero, for both `int` and `float`, is a runtime error
  (section 11).

### 6.2 Comparison

```text
==  !=  <  >  <=  >=
```

- Comparisons work on numbers (with int/float promotion) and produce a
  `bool`.
- String comparisons are lexicographic (dictionary order by character
  code): `"apple" < "banana"` is `true`. `==` and `!=` test string
  equality.
- `==` and `!=` also work on `bool` values. Lists and records do not
  support comparison operators.

### 6.3 Logic

```text
and  or  not
```

Logic uses words, not symbols. `and` and `or` short-circuit: the right
side is only evaluated when the left side does not already decide the
result. `not` negates a `bool`.

```text
if age >= 18 and alive
  out "ok"
end

if not done
  out "still working"
end
```

### 6.4 Precedence and parentheses

From loosest to tightest binding:

1. `or`
2. `and`
3. `not`
4. comparison (`== != < > <= >=`)
5. addition and subtraction (`+ -`)
6. multiplication, division, remainder (`* / %`)
7. unary minus
8. function calls, indexing, and field access

Parentheses group expressions explicitly and override precedence.

```text
out 2 + 3 * 4        // 14
out (2 + 3) * 4      // 20
```

### 6.5 Indexing

Indexing uses square brackets and is zero-based:

```text
var items = ["sword", "shield", "potion"]
out items[0]         // sword
out items[2]         // potion

var word = "Born"
out word[0]          // B (a 1-character str)
```

- `xs[i]` reads element `i` of a list. `xs[i] = value` writes an
  element, and `xs[i] += value` and the other compound forms work too.
- `m[key]` reads and writes a map entry; the key is a `str`.
- `s[i]` reads character `i` of a string and returns a 1-character
  `str`.
- An index outside the valid range is a runtime error (section 11).

### 6.6 Field access

Record fields are read and written with dot notation (section 8):

```text
out p.hp
p.hp = 90
p.hp += 1
```

## 7. Statements

### 7.1 Output: `out`

`out expr` prints the value of the expression followed by a newline.
`out` with no expression prints an empty line.

```text
out "hello"
out name
out 2 + 3
out              // empty line
```

### 7.2 Input: `ask`

`ask "prompt"` prints the prompt, reads one line from standard input,
and returns it as a `str` without the trailing newline. The prompt may
also be a parenthesized `str` expression, and bare `ask` reads a line
with no prompt. At end of input, `ask` returns an empty string.

```text
var name = ask "what is your name? "
out "hello {name}"
```

Input always arrives as text. Convert it with `int(x)` or `float(x)`
(section 9) when a number is needed:

```text
var age = int(ask "age? ")
out "next year you are {age + 1}"
```

### 7.3 Conditionals: `if` / `else if` / `else`

```text
if age >= 18
  out "adult"
else if age >= 13
  out "teen"
else
  out "minor"
end
```

The condition must be a `bool`. `else if` chains and a final `else`
are optional. The whole construct closes with one `end`.

### 7.4 Loops: `for`

Range loops count upward by 1. `1..10` is exclusive of the end
(1 through 9); `1..=10` is inclusive (1 through 10).

```text
for i in 1..10
  out i          // 1 2 3 4 5 6 7 8 9
end

for i in 1..=10
  out i          // 1 2 3 4 5 6 7 8 9 10
end
```

The range bounds are `int` expressions. The loop variable is declared
by the loop and is in scope inside the loop body.

A `for` loop can also iterate over a list, visiting each element in
order, or over a map, visiting its keys in insertion order:

```text
var items = ["sword", "shield", "potion"]
for item in items
  out item
end
```

### 7.5 Loops: `while`

```text
var count = 0
while count < 3
  out count
  count += 1
end
```

The condition must be a `bool` and is checked before each iteration.

### 7.6 `break` and `continue`

Inside any loop, `break` exits the loop immediately and `continue`
skips to the next iteration.

```text
for i in 1..100
  if i == 5
    break
  end
  if i % 2 == 0
    continue
  end
  out i
end
```

### 7.7 Return: `ret`

`ret expr` returns a value from a function. `ret` with no value exits
the function immediately. In `start`, `ret` with an `int` value sets
the process exit code; finishing `start` without one exits with
code 0.

```text
fun add(a int, b int) int
  ret a + b
end

start
  ret 0
end
```

### 7.8 Errors: `try` / `else` / `fail`

A `try` block runs its statements; if any of them fails, execution
jumps to the `else` block with the failure message in the named
variable (a `str`, read-only, scoped to the `else` block). The
`else` block is required — an error is never silently swallowed.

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

What counts as a failure inside `try`:

- a library call that fails: `fs.read` on a missing file,
  `fs.write`/`fs.append`/`fs.remove`/`fs.list` that cannot do their
  work, a `net` request that cannot connect, fails TLS or
  certificate verification, or gets a bad response, and
  `json.get`/`getInt`/`getFloat`/`getBool` when the key is missing
  or the JSON is invalid;
- a checked runtime error: division by zero, or a list/string index
  out of bounds;
- a `fail` statement (below), in this function or any function it
  calls.

`fail "message"` raises a failure with the given message. Inside a
`try` it is caught by the nearest enclosing `else`; with no
enclosing `try` it prints `runtime error: message` and exits with
code 1. Functions use `fail` to report problems to their caller:

```text
fun loadName(path str) str
  try
    ret fs.read(path)
  else err
    fail "cannot load name: {err}"
  end
end
```

`break`, `continue`, and `ret` work normally inside `try` (the
handler is removed on the way out). `try` blocks nest. Variables
declared inside the `try` block are scoped to it; assign to an outer
variable to keep a result, as in the first example. Assignments to
globals and to outer variables made before the failure stand.

Outside `try`, library calls keep their historical sentinel returns
(`""`, `false`, `0`, empty list) so existing programs keep working,
and the failure message is available from `lastError()` (section 9).
A successful library call clears `lastError()` to `""`.
`fs.exists` returning `false` and `json.valid` returning `false` are
answers, not failures, and never raise.

## 8. Functions and records

### 8.1 Functions

```text
fun add(a int, b int) int
  ret a + b
end

fun greet(name str)
  out "hello {name}"
end
```

- The form is `fun name(param type, ...) returnType`, then the body,
  then `end`.
- Every parameter is written as a name followed by its type.
- The return type follows the parameter list. No return type means the
  function returns nothing.
- A function that declares a return type returns a value with
  `ret expr`.
- Functions may call themselves (recursion) and may be called from
  code that appears before their definition in the file (section 3).
- A function takes at most 8 parameters.

```text
fun fib(n int) int
  if n < 2
    ret n
  end
  ret fib(n - 1) + fib(n - 2)
end
```

### 8.2 Records: `type`

A `type` declares a record: a named group of typed fields.

```text
type Player
  name str
  hp int
end
```

A record value is created with a literal naming the type and giving
each field a value:

```text
var p = Player { name: "Xay", hp: 100 }
out p.name       // Xay
out p.hp         // 100
p.hp = 90
p.hp += 1
out p.hp         // 91
```

Fields are read with `p.hp`, assigned with `p.hp = 90`, and support
the compound assignments `+=`, `-=`, `*=`, `/=`. A record literal must
give every field exactly once; fields may be written in any order.

## 9. Built-in functions

These functions are always available; no import is needed.

| Function          | Meaning                                                        |
|-------------------|----------------------------------------------------------------|
| `int(x)`          | Convert `x` to `int`: parses a `str`, truncates a `float`.    |
| `float(x)`        | Convert `x` to `float`: parses a `str`, widens an `int`.      |
| `str(x)`          | Convert a value to its text form.                              |
| `len(x)`          | Length of a `str` (bytes), a list (elements), or a map (entries), as `int`. |
| `push(xs, value)` | Append `value` to the end of list `xs`.                        |
| `map()`           | New empty map; needs a `map str T` annotation.                |
| `has(m, key)`     | Whether map `m` has `key`.                                     |
| `erase(m, key)`   | Remove `key` from map `m`; returns whether it was present.     |
| `keys(m)`         | Map keys as `list str`, in insertion order.                    |
| `sort(xs)`        | Sort list `xs` in place, ascending, stable. `list int`, `list float` (NaN last), `list str`, `list bool`. |
| `lastError()`     | Message of the most recent library failure, or `""` if the last library call succeeded. |

```text
var age = int("20")
var price = float("3.14")
var label = str(42)
out len("Born")          // 4

var items = ["sword", "shield"]
push(items, "potion")
out len(items)           // 3
out items[2]             // potion
```

Float values print in plain decimal notation with trailing zeros
trimmed; integral floats print without a decimal point (`39.0`
prints as `39`, `math.sqrt(16.0)` as `4`). Very large or small
magnitudes use scientific notation. `int("abc")` and
`float("abc")` return `0` and `0.0` when the text has no number.
`str(true)` is `"true"` and `str(false)` is `"false"`.

## 10. Standard library

Modules are brought in with `import` and must be imported before use.
Functions and constants are accessed through the module name:
`fs.read("notes.txt")`.

```text
import fs
import net
import json
import math
import time
import str
import os
import bit
import gc
import gui
import thread
import server
```

On the WebAssembly target (section 13.2), `net`, `gui`, `thread`,
and `server` are unsupported and importing one is a compile error;
the other modules work, with `fs`/`os` backed by the host's virtual
file system.

### 10.1 `fs` — files

| Function                  | Returns     | Meaning                                          |
|---------------------------|-------------|--------------------------------------------------|
| `fs.read(path)`           | `str`       | Contents of the file. Failure (missing/unreadable) raises in `try`, else returns `""`. |
| `fs.write(path, text)`    | `bool`      | Write `text` to the file, replacing its contents. `true` on success. |
| `fs.append(path, text)`   | `bool`      | Append `text` to the end of the file. `true` on success. |
| `fs.exists(path)`         | `bool`      | Whether the path exists.                          |
| `fs.remove(path)`         | `bool`      | Delete the file. `true` on success.               |
| `fs.list(dir)`            | `list str`  | Names of the entries in a directory. Failure raises in `try`, else returns an empty list. |
| `fs.readBytes(path)`      | `list int`  | File contents as bytes (0..255), exactly, NUL bytes included. Failure like `fs.read`. |
| `fs.writeBytes(path, bytes)` | `bool`   | Write `list int` bytes (each 0..255, validated) exactly. |
| `fs.appendBytes(path, bytes)` | `bool`  | Append bytes exactly. |
| `fs.size(path)`           | `int`       | File size in bytes; failure raises in `try`, else `-1`. |
| `fs.isDir(path)`          | `bool`      | Whether the path is a directory. `false` is an answer, not a failure. |
| `fs.mkdir(path)`          | `bool`      | Create a directory; `true` if it exists as a directory afterwards. |
| `fs.join(a, b)`           | `str`       | Join two path parts with `/` as needed. |
| `fs.dirname(path)`        | `str`       | Directory part of a path (`.` when there is none). |
| `fs.basename(path)`       | `str`       | Final component of a path. |
| `fs.chmod(path, mode)`    | `bool`      | Set file permissions. `mode` is a decimal number 0..4095 (see below). `true` on success. |

`fs.chmod` takes a decimal permission number, because Born has
no octal literals: `493` is rwxr-xr-x, `420` is rw-r--r--,
`384` is rw-------, `256` is r--------. The value is the usual
Unix permission bits (owner/group/other, read=4, write=2,
execute=1 per digit) written in decimal. A mode outside 0..4095
or a path containing a NUL byte is a failure (raises inside
`try`, returns `false` outside, `lastError()` set), as is a
missing file. On Windows there are no permission bits: only the
owner-write bit (128) is applied, as the read-only attribute
(clearing it makes the file read-only); the other bits are
accepted and ignored, and `.exe` files run either way.

```text
import fs

fs.write("notes.txt", "hello\n")
fs.append("notes.txt", "world\n")
if fs.exists("notes.txt")
  out fs.read("notes.txt")
end
for name in fs.list(".")
  out name
end
```

### 10.2 `math` — mathematics

| Function            | Returns              | Meaning                          |
|---------------------|----------------------|----------------------------------|
| `math.sqrt(x)`      | `float`              | Square root.                     |
| `math.pow(a, b)`    | `float`              | `a` raised to the power `b`.     |
| `math.abs(x)`       | same numeric type    | Absolute value.                  |
| `math.min(a, b)`    | same numeric type    | The smaller of the two values.   |
| `math.max(a, b)`    | same numeric type    | The larger of the two values.    |
| `math.floor(x)`     | `int`                | Round down to an integer.        |
| `math.ceil(x)`      | `int`                | Round up to an integer.          |
| `math.round(x)`     | `int`                | Round to the nearest integer.    |
| `math.sin(x)`       | `float`              | Sine of `x` radians.             |
| `math.cos(x)`       | `float`              | Cosine of `x` radians.           |
| `math.PI`           | `float`              | The constant pi.                 |
| `math.E`            | `float`              | The constant e.                  |

```text
import math

out math.sqrt(16.0)      // 4
out math.pow(2.0, 10.0)  // 1024
out math.abs(-7)         // 7
out math.floor(3.9)      // 3
out math.PI
```

### 10.3 `time` — clock and dates

| Function           | Returns | Meaning                                        |
|--------------------|---------|------------------------------------------------|
| `time.now()`       | `int`   | Current Unix time in seconds.                  |
| `time.millis()`    | `int`   | Monotonic time in milliseconds, for measuring elapsed time. |
| `time.sleep(ms)`   | —       | Pause execution for `ms` milliseconds.         |
| `time.date()`      | `str`   | Current date in UTC, format `YYYY-MM-DD`.      |

```text
import time

out time.date()
var t0 = time.millis()
time.sleep(100)
out time.millis() - t0
```

### 10.4 `json` — JSON text

| Function                  | Returns | Meaning                                          |
|---------------------------|---------|--------------------------------------------------|
| `json.valid(text)`        | `bool`  | Whether `text` is valid JSON.                    |
| `json.get(text, key)`     | `str`   | String value of `key` in the JSON object `text`. |
| `json.getInt(text, key)`  | `int`   | Integer value of `key`.                          |
| `json.getFloat(text, key)`| `float` | Floating point value of `key`.                   |
| `json.getBool(text, key)` | `bool`  | Boolean value of `key`.                          |
| `json.escape(text)`       | `str`   | `text` with JSON special characters escaped.     |
| `json.quote(text)`        | `str`   | `text` escaped and wrapped in double quotes, as a JSON string. |

```text
import json

var doc = "\{\"name\": \"Xay\", \"age\": 20\}"
if json.valid(doc)
  out json.get(doc, "name")     // Xay
  out json.getInt(doc, "age")   // 20
end
out json.quote("he said \"hi\"")
```

`json.get` searches the top-level object. A missing key (or invalid
JSON) is a failure: inside `try` it raises; outside `try` it returns
`""` from `json.get`, `0` from `json.getInt`, `0.0` from
`json.getFloat`, and `false` from `json.getBool`, with the message in
`lastError()`. For non-string values, `json.get`
returns the value's JSON text. Literal braces inside a Born string
must be escaped as `\{` and `\}` so they are not read as
interpolation.

### 10.5 `net` — HTTP and HTTPS

| Function                       | Returns | Meaning                                       |
|--------------------------------|---------|-----------------------------------------------|
| `net.get(url)`                 | `str`   | Body of an HTTP or HTTPS GET request.         |
| `net.post(url, body)`          | `str`   | Body of the response to an HTTP or HTTPS POST with the given request body. |
| `net.getH(url, headers)`       | `str`   | Like `net.get`, with custom request headers.  |
| `net.postH(url, body, headers)`| `str`   | Like `net.post`, with custom request headers. |
| `net.status()`                 | `int`   | Status code of the most recent response.      |
| `net.header(name)`             | `str`   | A header from the most recent response.       |

```text
import net

start
  try
    var page = net.get("https://example.com/")
    out len(page)
  else err
    out "request failed: {err}"
  end
end
```

- Both `http://` and `https://` URLs work. The default port is 80
  for HTTP and 443 for HTTPS; an explicit port (`https://host:8443/`)
  is honored. The response body is returned whatever the HTTP status
  code; chunked transfer encoding is decoded.
- HTTPS is real TLS with certificate verification, always on:
  WinHTTP (the Windows operating system TLS stack) on Windows, and
  the system OpenSSL (`libssl.so.3`, dynamically linked) on Linux.
  A certificate that does not verify — wrong host, expired, or
  untrusted issuer — is a failure, never silently accepted.
- A failure (invalid URL, invalid header, cannot connect, TLS or
  certificate failure, bad response, too many redirects) raises
  inside `try`; outside `try` it returns `""` and `lastError()`
  holds the message. A whole request, redirect chain included, has
  a 30 second deadline.
- On Linux, a program that uses `net` dynamically links
  `libssl.so.3` (present on most Linux systems). Programs that do
  not use `net` have no library dependencies at all. On Windows,
  `net` uses the operating system's `ws2_32.dll` and `winhttp.dll`.
- POST sends the body as `Content-Type: text/plain` unless a custom
  `Content-Type` header overrides it.

Custom headers are a `map str str`, sent in insertion order:

```text
import net

start
  var headers map str str = map()
  headers["Authorization"] = "Bearer token"
  headers["Content-Type"] = "application/json"
  var reply = net.postH("https://api.example.com/items", "{}", headers)
  out net.status()
end
```

- Header names must be HTTP tokens (letters, digits and
  `!#$%&'*+-.^_`|~`); header values must not contain control bytes
  (tab is allowed). A name or value containing CR or LF is a failure
  and nothing is sent, so a header can never inject extra headers
  or a second request. Leading and trailing spaces in a value are
  trimmed. At most 64 headers, each value at most 8192 bytes.
- Headers Born manages itself cannot be set: `Host`,
  `Content-Length`, `Connection`, `Transfer-Encoding`, `Trailer`,
  `Upgrade`, `Expect`, `Keep-Alive`, `Proxy-Connection` and `TE`.
  Setting one, or the same header twice under different casing, is
  a failure. `Content-Type` may be set.

Redirects are followed by all four request functions:

- A 301, 302, 303, 307 or 308 response with a `Location` header is
  followed, at most 5 redirects; a sixth is a failure
  (`net: too many redirects (max 5)`), so loops always end. A
  redirect status without `Location` returns its body as usual.
- Relative locations are resolved against the current URL
  (`/path`, `path`, `../path`, `?query` and `//host/path` all
  work). Only `http` and `https` targets are followed.
- A redirect from `https` to `http` is refused
  (`net: refusing redirect from https to http`); `http` to `https`
  is followed. Certificates are verified on every hop.
- 303 turns a POST into a GET without a body, and so do 301 and
  302; 307 and 308 keep the method and body. When the body is
  dropped, `Content-*` custom headers are dropped with it.
- Custom headers are resent on each hop, except `Authorization`,
  `Cookie` and `Proxy-Authorization`, which are dropped when the
  redirect changes origin (scheme, host or port) so credentials
  never leak to a different server.

`net.status()` and `net.header(name)` describe the most recent
response received — the final hop after redirects, or the last
response before a failure such as a refused downgrade. Before any
response, `net.status()` is `0` and `net.header(name)` is `""`.
Header names match case-insensitively, a repeated header is joined
with `", "`, and a missing header is `""`. There is no cookie jar:
pass a `Cookie` header with `getH`/`postH` and read `Set-Cookie`
with `net.header("Set-Cookie")` if a program needs cookies.

### 10.6 `str` — string tools

Strings are byte strings. These tools work on bytes: `upper`/`lower`
change ASCII letters only, `trim` removes ASCII whitespace (space,
tab, newline, carriage return), and the others match byte sequences
exactly, so UTF-8 text passes through unchanged and can be matched
as bytes.

| Function                    | Returns     | Meaning                                          |
|-----------------------------|-------------|--------------------------------------------------|
| `str.split(s, sep)`         | `list str`  | Parts of `s` separated by `sep`. Empty `sep` splits into single bytes. `split("", ",")` is `[""]`; `split("", "")` is `[]`. |
| `str.join(parts, sep)`      | `str`       | `parts` joined with `sep` between them.          |
| `str.byte(s, i)`            | `int`       | Byte at position `i` (0..255). Out of range is a runtime error. |
| `str.char(code)`            | `str`       | 1-byte string for `code` 0..255; outside is a runtime error. |
| `str.slice(s, start, end)`  | `str`       | Bytes `start` up to `end`, clamped to the string; never fails on range. |
| `str.indexOf(s, sub)`       | `int`       | First position of `sub` in `s`, or `-1`. Empty `sub` is `0`. |
| `str.repeat(s, n)`          | `str`       | `s` repeated `n` times; negative `n` is a runtime error. |
| `str.trim(s)`               | `str`       | `s` without leading/trailing ASCII whitespace.   |
| `str.contains(s, sub)`      | `bool`      | Whether `sub` occurs in `s`. Empty `sub` is `true`. |
| `str.replace(s, from, to)`  | `str`       | `s` with every `from` replaced by `to`. Empty `from` returns `s` unchanged. |
| `str.upper(s)` / `str.lower(s)` | `str`   | ASCII upper/lower case.                          |
| `str.startsWith(s, pre)`    | `bool`      | Whether `s` starts with `pre`. Empty `pre` is `true`. |
| `str.endsWith(s, suf)`      | `bool`      | Whether `s` ends with `suf`. Empty `suf` is `true`. |

```text
import str

start
  var parts = str.split("sword,shield,potion", ",")
  out str.join(parts, " + ")        // sword + shield + potion
  out str.trim("  hi  ")            // hi
  out str.replace("hello world", "world", "Born")
  out str.upper("born")             // BORN
end
```

To build a large string, push parts into a `list str` and
`str.join` once at the end: that is linear. Repeated `s += part`
copies the whole string each time and is quadratic for many parts.

### 10.7 `os` — process and environment

| Function        | Returns     | Meaning                                          |
|-----------------|-------------|--------------------------------------------------|
| `os.args()`     | `list str`  | Command-line arguments after the program name. Empty when none. Byte strings (Windows: ANSI code page; quoted arguments with spaces are grouped). |
| `os.env(name)`  | `str`       | Environment variable value, or `""` when unset (an answer, not a failure). |
| `os.exit(code)` | —           | Exit the process immediately with `code`.         |
| `os.err(text)`  | —           | Print `text` plus a newline to standard error.   |
| `os.name()`     | `str`       | `"windows"`, `"linux"`, or `"wasm"`, the target the program was built for. |
| `os.cwd()`      | `str`       | Current working directory. Failure raises in `try`, else `""`. |
| `os.run(cmd)`   | `int`       | Run a program directly, no shell: `cmd` is a `list str`, program first (searched on `PATH`), then arguments. Inherits stdout/stderr; returns the exit code (128 + signal when killed on Linux). Cannot-start is a catchable failure. |
| `os.capture(cmd)` | `str`     | Like `os.run`, but stdout is captured and returned; stderr is inherited. A nonzero exit or cannot-start is a catchable failure. |

`os.run` and `os.capture` run real programs with the caller's
permissions; never build the command list from untrusted input
without checking it. On the wasm target both fail catchably:
`os.run is not supported on the wasm target`.

```text
import os

start
  var args = os.args()
  if len(args) == 0
    os.err("usage: app <file>")
    os.exit(1)
  end
  out args[0]
end
```

### 10.8 `bit` — bit operations

Bit operations are functions, not operators, so the logical words
`and`/`or`/`not` keep exactly one meaning.

| Function          | Returns | Meaning                                       |
|-------------------|---------|-----------------------------------------------|
| `bit.and(a, b)`   | `int`   | Bitwise AND.                                  |
| `bit.or(a, b)`    | `int`   | Bitwise OR.                                   |
| `bit.xor(a, b)`   | `int`   | Bitwise XOR.                                  |
| `bit.not(a)`      | `int`   | Bitwise NOT (all 64 bits flipped).            |
| `bit.shl(a, n)`   | `int`   | Shift left by `n`.                            |
| `bit.shr(a, n)`   | `int`   | Arithmetic shift right (sign extends).        |
| `bit.ushr(a, n)`  | `int`   | Logical shift right (zeros enter).            |

Shift counts must be 0..63. A count outside that range is a
catchable runtime error, never silently masked.

### 10.9 `gc` — garbage collector control and statistics

Memory is managed automatically (section 12); importing `gc` is
never required. The module exists for programs that want to force a
collection at a quiet moment or observe the heap.

| Function            | Returns | Meaning                                       |
|---------------------|---------|-----------------------------------------------|
| `gc.collect()`      | —       | Run a full collection now.                    |
| `gc.liveBytes()`    | `int`   | Live heap bytes measured at the last collection (before any collection, heap bytes in use). |
| `gc.heapUsed()`     | `int`   | Heap bytes ever bump-allocated (the high-water region collections manage; flat in a garbage-churning program once reuse starts). |
| `gc.collections()`  | `int`   | Collections run so far.                       |
| `gc.allocations()`  | `int`   | Heap allocations so far (including list/map growth extensions). |

### 10.10 `gui` — desktop window and widgets (since 2.5.0)

One dark-themed window with custom-drawn widgets, the same API and
look on Windows (native Win32: `user32`/`gdi32`, no toolkit) and
Linux (X11 via `libX11.so.6`). Born has no closures, so events use a
poll model: `gui.poll()` waits for the next event, then your code
checks which widget was clicked or changed. Widgets are positioned
in pixels (`x`, `y`, `w`, `h` from the window's top-left); there is
no layout engine in v1 — after a resize `gui.poll()` returns `true`
and `gui.width()` / `gui.height()` give the new size, so your code
can reposition by recreating or simply leave widgets where they are.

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

| Function | Returns | Meaning |
|----------|---------|---------|
| `gui.window(title, w, h)` | — | Open the window (client area `w`×`h`, 80×60 to 16384×16384). One window per program; a second call, or no display, is a library failure. |
| `gui.label(text, x, y, w, h)` | `int` | Multi-line text label (`\n` breaks lines). Returns the widget id. |
| `gui.button(text, x, y, w, h)` | `int` | Push button. |
| `gui.input(text, x, y, w, h)` | `int` | Single-line text input with cursor, Backspace/Delete, Left/Right/Home/End. |
| `gui.checkbox(text, x, y, w, h)` | `int` | Checkbox with label. |
| `gui.list(x, y, w, h)` | `int` | Scrollable list box (mouse wheel, Up/Down keys). |
| `gui.listAdd(id, text)` | — | Append an item to a list widget. |
| `gui.listClear(id)` | — | Remove all items; selection resets to -1. |
| `gui.selected(id)` | `int` | Selected list index, or -1 when nothing is selected. |
| `gui.setText(id, text)` | — | Replace a widget's text. |
| `gui.text(id)` | `str` | A widget's current text (for input: what the user typed). |
| `gui.setChecked(id, checked)` | — | Set a checkbox state. |
| `gui.checked(id)` | `bool` | A checkbox state. |
| `gui.poll()` | `bool` | Wait for the next event; `true` when something happened (click, change, resize), `false` when the window closed. |
| `gui.clicked(id)` | `bool` | Whether the last `poll()` was a click on this button or checkbox. |
| `gui.changed(id)` | `bool` | Whether the last `poll()` changed this input (typing/Enter), checkbox, or list selection. |
| `gui.close()` | — | Close the window; the next `poll()` returns `false`. |
| `gui.width()` / `gui.height()` | `int` | Current window client size. |

Keyboard: Tab cycles focus between widgets; Space activates a
focused button or checkbox; Enter activates a focused button and
reports `changed` for a focused input; Escape does nothing (close
with the window's close button). At most 256 widgets. Widget ids
are small integers; using an id that does not exist, calling widget
functions before `gui.window`, or `gui.listAdd` on a non-list is a
library failure (catchable in `try`, sentinel outside). Widget text
and list items are GC-rooted by the runtime, so collections between
events cannot free them.

Platform notes: a Windows program that imports `gui` is built as a
GUI-subsystem executable (no console window; `out` output has
nowhere to go — use `os.err` only while debugging under a console).
A Linux program that imports `gui` links `libX11.so.6`; programs
that do not import it stay fully static. Text is drawn with one
built-in font size; strings are bytes (section 12), and text input
accepts printable ASCII in v1 — multi-byte UTF-8 typing is not yet
supported, though UTF-8 text passed to labels/buttons renders as
the platform font allows. No images, menus, dialogs, or layout
engine in v1.

### 10.11 `thread` — OS threads, mutexes, channels (since 2.6.0)

True operating-system threads: Linux `clone` + futex (no pthread;
programs stay fully static), Windows `CreateThread` +
`WaitOnAddress`. Born has no closures or function values, so a
worker is named directly: `thread.spawn(worker, arg)` where
`worker` is the bare name of a `fun(int) int` function. Anything
else — an unknown name, a variable, a function with a different
signature — is a compile error. The worker receives one `int`
argument and returns one `int`; pass more data through globals
guarded by a mutex, or through a channel.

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

start
  lock = thread.mutex()
  var a = thread.spawn(bumper, 10000)
  var b = thread.spawn(bumper, 10000)
  thread.join(a)
  thread.join(b)
  out counter
end
```

| Function | Returns | Meaning |
|----------|---------|---------|
| `thread.spawn(worker, arg)` | `int` | Start `worker(arg)` on a new OS thread; returns the thread id. At most 255 workers at once. |
| `thread.join(id)` | `int` | Wait for the worker and return its result. Joining once only: a bad, stale, already-joined, or detached id, joining the main thread, or joining yourself is a library failure. |
| `thread.detach(id)` | — | Give up the right to join: the runtime reaps the thread when it finishes (lazily, on later spawn/detach calls), so a long-running program spawning workers it never joins — a server with a thread per client — does not fill the thread table. The worker's result and uncaught error are discarded, so detached workers should catch their own failures. Detaching a bad, already-joined, or already-detached id, or the main thread, is a library failure. |
| `thread.sleep(ms)` | — | Sleep this thread for `ms` milliseconds (`ms <= 0` returns at once). |
| `thread.yield()` | — | Offer the CPU to another thread. |
| `thread.id()` | `int` | This thread's id (the main thread is 1). |
| `thread.mutex()` | `int` | Create a mutex; returns its id (at most 4096 per process, never reused). |
| `thread.lock(m)` | — | Lock mutex `m`, waiting while another thread holds it. Locking a mutex this thread already holds is a library failure (mutexes are not recursive). |
| `thread.unlock(m)` | — | Unlock a mutex this thread holds. Unlocking one it does not hold is a library failure. |
| `thread.channel(cap)` | `int` | Create a bounded channel holding `cap` ints (1..65536; at most 256 channels at once). |
| `thread.send(ch, value)` | — | Send an int, waiting while the channel is full. Sending on a closed channel is a library failure. |
| `thread.recv(ch)` | `int` | Receive the oldest int, waiting while the channel is empty. Receiving from a closed, drained channel is a library failure. |
| `thread.close(ch)` | — | Close a channel: blocked senders/receivers wake, buffered values can still be received, then `recv` fails. Closing twice is a library failure. |

Semantics that matter:

- **Errors are per-thread.** `try`/`else`, `fail`, `lastError()`,
  and the `net` response state (`net.status()` / `net.header()`)
  belong to the calling thread. A `fail` or checked runtime error
  inside a worker unwinds only that thread; if it escapes the
  worker, `thread.join` rethrows it in the joining thread
  (catchable there), instead of killing the process. Outside
  `try`, `join` returns 0 and sets `lastError()`.
- **Shared data is your responsibility.** Globals, lists, maps,
  and records are shared memory. Guard shared mutation with a
  mutex or pass values through a channel; unsynchronized
  concurrent mutation is a data race with unspecified results
  (the GC itself stays safe regardless — section 12). A worker
  that fails while holding a mutex leaves it locked.
- **Output/input are serialized** once any thread has been
  spawned: each `out`/`write` call is atomic against other
  threads, and one `ask` reads at a time. `gui` calls are
  main-thread only; calling them from a worker is a library
  failure.
- **Exit:** `start` returning (or `os.exit` from any thread)
  exits the whole process even if workers are still running.
  Join the workers you care about.
- Each worker gets an 8 MiB stack with a guard page; unbounded
  recursion in a worker ends with the same clean
  `runtime error: stack overflow` process exit as on the main
  thread (not catchable).
- Ids are opaque ints with a generation encoded, so a stale id
  is rejected instead of acting on a recycled thread/channel.

### 10.12 `server` — HTTP server (since 2.6.0)

A small HTTP/1.1 server. Plain HTTP only — there is no HTTPS
server yet (the `net` client does TLS); put a TLS-terminating
proxy in front for public use. The listener binds `0.0.0.0` (all
interfaces). The intended shape is one thread per client; see
`examples/apps/api-server/` for a complete concurrent JSON API.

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

| Function | Returns | Meaning |
|----------|---------|---------|
| `server.listen(port)` | `int` | Listen on `0.0.0.0:port` (1..65535); returns the server id. A port already in use is a library failure. At most 64 servers at once. |
| `server.accept(srv)` | `int` | Block until a client connects; returns the client id. At most 256 clients at once. |
| `server.next(client)` | `bool` | Read and parse one HTTP request. `true` when a request is ready for `method`/`path`/`body`/`header`/`respond`; `false` when the connection is closed (client went away, timed out, malformed request answered 400, oversize answered 413/431, or `Connection: close` after the last response). Calling `next` before responding to the current request is a library failure. |
| `server.method(client)` | `str` | Request method as sent (`"GET"`, `"POST"`, ...), or `""` with no current request. |
| `server.path(client)` | `str` | Request target as sent, query string included (absolute-form targets lose scheme and authority). |
| `server.body(client)` | `str` | Request body bytes (may contain NUL bytes), or `""`. |
| `server.header(client, name)` | `str` | A request header value, matched case-insensitively; repeated headers join with `", "`; missing gives `""`. |
| `server.respond(client, status, contentType, body)` | — | Send the response: status line, `Content-Type`, `Content-Length`, `Connection`, `Server: Born`, then the body bytes. Status must be 100..599; the content type must not contain control characters. For `HEAD` requests the body bytes are suppressed but `Content-Length` is kept. Responding twice, or with no request waiting, is a library failure. |
| `server.closeClient(client)` | — | Close the client connection and free the id. Closing twice is a library failure. |
| `server.close(srv)` | — | Close the listener. Existing clients keep working. Closing a listener from another thread does not reliably wake a blocked `accept`. |

Rules and limits:

- Header block at most 16 KiB and at most 128 headers (answered
  `431`, connection closed); body at most 1 MiB (answered `413`);
  malformed request line/headers/framing answered `400`.
  Receive and send timeouts are 10 seconds; a timeout or client
  close makes `next` return `false` with no response.
- Keep-alive is supported by looping on `next`: HTTP/1.1 keeps
  the connection unless `Connection: close`; HTTP/1.0 closes
  unless `Connection: keep-alive`. Pipelined requests already in
  the read buffer are handled.
- `Content-Length` and chunked request bodies are both accepted
  (both together is malformed); `Expect: 100-continue` is
  answered before the body is read. Bare-LF line endings are
  accepted as well as CRLF.
- One client must be used from one thread at a time; concurrent
  operations on the same client from several threads are not
  supported. Different clients are fully independent.
- Request strings stay valid until the next `server.next` or
  `server.closeClient` on that client.


## 11. Errors

### 11.1 Compile errors

When the compiler rejects a program, it reports the file, line, and
column, shows the source line, marks the position with a caret, and
suggests a correction when a name looks mistyped:

```text
main.born:5:7: error: unknown name 'nme' (did you mean 'name'?)
    out "hello {nme}"
        ^
```

A program with compile errors produces no executable. With `--json`
(section 13) the same diagnostic is printed as one JSON object for
tools and AI. Malformed input always produces a clean error, never
a compiler crash: source nesting is capped at 256 levels,
expression depth at 8192, import chains at 512 files, and source
files at 64 MiB. NUL bytes in source are rejected.

### 11.2 Runtime errors and failures

Checked runtime conditions:

- division by zero (int and float),
- a list or string index outside the valid range, a missing map
  key, a shift count outside 0..63, or a byte/char code outside
  0..255,
- a `fail` statement,
- a library failure (`fs`/`net`/`json`/`thread`/`server`/`gui`, section 7.8).

Inside `try`, any of these jumps to the `else` block with the
message. Outside `try`, division by zero, index errors, and `fail`
print `runtime error: <message>` and exit with code 1; library
failures return their sentinel value and set `lastError()`. A
program that finishes normally exits with code 0, unless `ret` in
`start` sets a different code (section 7.7). Integer overflow wraps
modulo 2^64 and is not an error, including `INT64_MIN / -1`
(result `INT64_MIN`; `%` gives 0). Comparisons with NaN are false,
except `!=`, which is true. Unbounded recursion ends with
`runtime error: stack overflow` and exit code 1. `int(x)` for very
large, infinite, or NaN float `x` gives `-9223372036854775808`;
`int("...")` of an out-of-range number wraps. See SECURITY.md.

## 12. Memory model

Born memory is garbage-collected. Strings, lists, maps, and records
live on a heap managed by a conservative, non-moving mark-sweep
collector in the runtime (since 2.4.0; earlier versions used a
never-freed arena). Unreachable objects — including reference
cycles — are reclaimed automatically; there is no manual free and
no finalizer. Objects never move, so a value's identity is stable
for its whole life.

Collection runs when the bytes allocated since the last collection
exceed max(8 MiB, the live bytes measured at that
collection), when an allocation cannot otherwise be satisfied
(collect, retry, then a clean catchable `out of memory` error), or
when the program calls `gc.collect()` (section 10.9). The heap
region is 512 MiB; a program whose live data plus fragmentation
exceeds it fails with that same out-of-memory error. Because
scanning is conservative, a stale word that merely looks like a
heap pointer can retain some garbage longer than strictly
necessary; it can never free live data. Collection pauses are
proportional to the live heap. With threads (section 10.11) the
collector is stop-the-world: allocation is serialized by a lock
(taken only once a thread has been spawned, so single-threaded
programs pay one flag check), and a collection first stops every
other registered thread — a signal handler that copies the
interrupted registers and parks on Linux, `SuspendThread` +
`GetThreadContext` on Windows — then scans each stopped thread's
registers and stack as roots alongside the globals, so a heap
pointer held only in a worker's local or register survives.
Threads resume after the sweep. A long-running program that keeps
only a small live set therefore runs in bounded memory: the
reference stress program (42M allocations of strings, lists, maps,
and cyclic records with about 82 KB live) holds its heap flat at
about 8.5 MiB. See LIMITATIONS.md for the stated costs. On the
WebAssembly target the same collector and 512 MiB heap live inside
the module's linear memory (section 13.2). On the
WebAssembly target the same collector and 512 MiB heap live inside
the module's linear memory (section 13.2). On the
WebAssembly target the same collector and 512 MiB heap live inside
the module's linear memory (section 13.2).

## 13. Compiler CLI

The compiler is one binary with these commands:

```text
born build main.born                 compile main.born
born build main.born -o app          name the output executable "app"
born build main.born --target windows
born build main.born --target linux
born build main.born --target wasm      WebAssembly module + host .html
born build main.born --target wasm      WebAssembly module + host .html
born build main.born --target wasm      WebAssembly module + host .html
born check main.born                 check the program, produce no executable
born fmt main.born                   rewrite main.born in the canonical style
born fmt --check main.born           report whether main.born is formatted
born check --json main.born          machine-readable diagnostics
born init [name]                     create born.toml and main.born
born add <git-url>[@ref]             add a git dependency and install it
born add --path <dir>                add a local path dependency
born install [--offline]             resolve dependencies, write born.lock
born build                           build the manifest package
born --version                       print the compiler version
born emit-runtime runtime-born/main-linux.born --target linux
born emit-runtime runtime-born/main-wasm.born --target wasm
born emit-runtime runtime-born/main-wasm.born --target wasm
born emit-runtime runtime-born/main-wasm.born --target wasm
                                     compile the Born runtime to chunks (maintainers)
```

- `born build <file.born>` compiles the program (the main file plus
  everything it imports) to a native executable. The default target
  is the operating system the compiler itself is running on. On
  Windows the output is a `.exe`; on Linux it is an ELF executable.
- `--target windows|linux|wasm` selects the target explicitly.
  Windows and Linux have the same language semantics; `wasm`
  (section 13.2) writes a WebAssembly module (`<name>.wasm`) plus a
  small host page (`<name>.html`) beside it. With `-o <output>`,
  the module is `<output>` if it already ends in `.wasm`, else
  `<output>.wasm`, and the host page takes the same base name.
- `-o <output>` sets the output file name.
- `born check <file.born>` parses and type-checks the program and
  reports any errors, without producing an executable.
- `born fmt <file.born>` rewrites one file in the canonical style:
  two-space indent per block, spaces around operators, at most one
  blank line, final newline. Comments and string contents are
  preserved. Formatting is idempotent (`fmt(fmt(x))` equals
  `fmt(x)`), and a file with a syntax error is reported, not
  reformatted. `born fmt --check` exits nonzero without writing if
  the file is not already formatted.
- `--json` (with `build`, `check`, or `fmt`) prints exactly one
  JSON object on stdout and nothing else:
  `{"ok":true,"diagnostics":[]}` on success, or
  `{"ok":false,"diagnostics":[{"file":...,"line":...,"column":...,"message":...,"suggestion":...,"source":...}]}`
  on failure, where `suggestion` is the did-you-mean name or `null`.
  Exit codes are unchanged. This is the interface for editors, CI,
  and AI fix loops.
- Package commands (`init`, `add`, `install`, and manifest-aware
  `build`/`check`) are specified in section 3.3. `born install`
  prints `ok: N package(s) installed` on success.
- `born --version` prints the compiler version.

### 13.1 `import raw` — runtime-only intrinsics (not for programs)

Since Born 2.2.0 the runtime itself is written in Born
(`runtime-born/`). A runtime needs raw memory access, syscalls,
and OS library calls, which normal Born deliberately does not
expose. The single mechanism for this is `import raw`, a set of
compiler intrinsics that is enabled **only** by
`born emit-runtime`. A normal program that writes `import raw`
is rejected with a compile error, so this unsafe surface is not
part of the language programs are written in and cannot be used
by accident.

The intrinsics are: `raw.load8/16/32/64(addr)` and
`raw.store8/16/32/64(addr, value)` (raw memory),
`raw.syscall(n, a, b, c, d, e, f)` (Linux),
`raw.call("dll", "Name", args...)` (an OS library call: a direct
PLT call on Linux, a DLL import on Windows; the dll and name must
be plain string literals), `raw.addr(x)` (address of a global, or
a pointer value), `raw.toStr(ptr)`, `raw.floatBits(f)` /
`raw.bitsFloat(bits)`, `raw.funcAddr("name")`,
`raw.band/bor/bxor/bnot/shl/shr/ushr` (unchecked bit operations),
`raw.sinX87/cosX87/powX87` (x87 math, matching the historical
runtime exactly), `raw.gcCollect()` (run the collector with all
registers pushed as roots; the runtime's allocation path and
`gc.collect()` go through it), `raw.tryEnter(frame)` /
`raw.throw(frame)` (try-frame capture and unwinding), and the
host intrinsics `raw.host*` (the WebAssembly `env` imports of
section 13.2, used only by `runtime-born/platform-wasm.born`), and
the host intrinsics `raw.host*` (the WebAssembly `env` imports of
section 13.2, used only by `runtime-born/platform-wasm.born`), and
the host intrinsics `raw.host*` (the WebAssembly `env` imports of
section 13.2, used only by `runtime-born/platform-wasm.born`), and
the threading intrinsics `raw.cas(addr, expected, desired)` /
`raw.atomicAdd(addr, delta)` (locked compare-exchange / fetch-add,
returning the previous value), `raw.callPtr(fn, arg)` (call a
Born-ABI function by address), `raw.fence()` / `raw.pause()`,
`raw.tid()` (OS thread id), `raw.cloneCall(fn, stackTop,
clearTidAddr)` (Linux thread creation), and
`raw.winThreadEntry()`, plus `raw.sigRestorer()` and
`raw.vehHandler()` (addresses of the compiler-emitted stubs:
the 9-byte Linux signal restorer, the 111-byte Windows
stack-overflow exception handler, and the 12-byte Windows thread
entry that moves the `CreateThread` parameter into the Born ABI
register — the only non-Born machine code in a shipped native
program, because they must run with almost no stack or before any
Born frame exists). On the wasm target the native-only intrinsics
(syscall, OS-library call, thread creation, stub addresses) lower
to harmless stubs that the wasm runtime never calls, and
`raw.host*` lowers to direct `env` import calls. `born
emit-runtime <file> --target windows|linux|wasm [-o out.json]`
compiles a runtime source file (no `start` block; `rt_*` functions
use the platform ABI generated code calls them with, helpers keep
the Born ABI) into the chunk/relocation JSON
that `tools/gen_runtime.py` embeds into both compilers. Both
compilers emit byte-identical JSON for the same runtime source,
and byte-identical `.wasm` modules and host pages for the same
program, with one known exception: compiling the compiler itself
to wasm differs in 2 bytes between the compilers (a pre-existing
Born-lexer float-literal rounding difference for
`9223372036854775808.0`, off by 1 ulp; LIMITATIONS.md).

### 13.2 WebAssembly target (since 2.7.0)

`born build main.born --target wasm` compiles the program to a
WebAssembly module with the Born runtime core linked in
(`runtime-born/main-wasm.born`: core + `fs`/`os` + `json` +
`platform-wasm.born`). JavaScript is host glue only; there is no
JavaScript implementation of Born. The same backend compiles the
Born compiler itself to the playground's `born.wasm`
(4,513,128 bytes in 2.7.0), which compiles a hello program in the
browser/Node in about 272 ms. A hello-world module is 54,711
bytes; like native builds, only the runtime parts a program uses
are linked.

Module shape:

- Exports: `memory` and `main() -> i32` (the exit code). There is
  no WASI; the host provides one import module, `env`.
- Imports (`env`, only the ones the linked runtime uses):
  `write`, `read_stdin`, `exit`, `now_ms`, `sleep_ms`,
  `sin`/`cos`/`pow`, the `fs_*` virtual-file-system calls
  (`fs_open_read`, `fs_read`, `fs_open_write`, `fs_write`,
  `fs_close`, `fs_exists`, `fs_remove`, `fs_size`, `fs_is_dir`,
  `fs_mkdir`, `fs_list`, `fs_chmod`), and `arg_count`, `arg_len`,
  `arg_copy`, `env_len`, `env_copy`, `cwd_copy`. The generated
  host `.html` page and `tools/wasm-host.mjs` (Node) implement
  this surface; the website playground implements the same surface
  in `playground.js`.
- Linear memory: initial 1024 pages (64 MiB), maximum 9216 pages
  (576 MiB), grown on demand. Layout: host scratch/null guard,
  runtime data, user data, a 16 MiB shadow stack (locals, temps,
  and GC roots live there, so the collector scans it exactly as it
  scans native stacks), an arena region, then the 512 MiB GC heap
  of section 12. Values are `i64`/`f64`; pointers are offsets into
  linear memory. Tail calls use `return_call` where the native
  backend tail-calls. `try`/`fail` uses a fail flag checked after
  calls that can fail, with the same observable semantics as
  native (section 7.8).
- `os.exit(code)` throws out of the module through the host
  `exit` import; the host reports that code. `main` returning
  normally yields its `ret` value, or 0.

Semantics and limits, stated plainly:

- **Unsupported modules.** `import net`, `import gui`,
  `import thread`, and `import server` are compile errors on this
  target, with the exact message
  `module 'net' is not supported on the wasm target` (module name
  substituted). Both compilers produce the same error. Everything
  else — core language, `fs`, `os`, `json`, `math`, `time`, `str`,
  `bit`, `gc` — works with native semantics.
- **`fs`/`os` are virtual.** Files live in the host's file system
  abstraction, not the real disk: in the playground (and the
  generated host page) that is an in-memory map that starts empty
  on every run; under `tools/wasm-host.mjs` it can be the real
  file system relative to the working directory. `os.args()` is
  exactly the host-provided argument list (no program name),
  `os.env` reads the host-provided environment, `os.cwd()` is the
  host-provided working directory (`"/"` in the playground), and
  `os.name()` returns `"wasm"`.
- **`ask` reads host stdin** (the playground's standard-input box,
  one line per answer). Output goes to the host's stdout/stderr.
- **`time.sleep` is a host busy-wait.** The playground caps a
  single sleep at 5 seconds so a program cannot freeze the tab
  for longer than that by sleeping; the Node host does not cap.
- **Recursion is host-stack limited.** Born's shadow stack and
  call-depth checks still apply, but each Born call is also a
  host (browser/Node) call, so very deep recursion can hit the
  host stack first. The host glue maps that to the same clean
  `runtime error: stack overflow`, exit code 1. Concretely, one
  deep-recursion test case fails under Node's default stack and
  passes with `--stack-size=8192` (129-deep recursion); the other
  118 applicable program cases pass, and 23
  `net`/`gui`/`thread`/`server` cases are skipped.
- **No preemption.** A program that loops forever runs forever:
  in the playground it freezes the tab (no Web Worker isolation
  yet). The same is true of a native program, but there the OS
  can kill the process; in a tab, only the browser can.


## 14. Complete example

```text
import fs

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
end
```

Output:

```text
hello Xay
45
55
```

## 15. Grammar sketch

```text
program     = { import | global | typeDecl | funDecl } startBlock
import      = "import" ( ident | stringLit )   // module, or "file.born"
global      = ("var" | "fix") ident [ type ] "=" expr
typeDecl    = "type" ident { ident type } "end"
funDecl     = "fun" ident "(" [ param { "," param } ] ")" [ type ]
              { statement } "end"
param       = ident type
startBlock  = "start" { statement } "end"
type        = "int" | "float" | "bool" | "str"
            | "list" type | "map" "str" type | ident

statement   = varDecl | assign | compoundAssign | outStmt
            | ifStmt | forStmt | whileStmt | tryStmt | failStmt
            | "break" | "continue" | retStmt | exprStmt
tryStmt     = "try" { statement } "else" ident { statement } "end"
failStmt    = "fail" expr
varDecl     = ("var" | "fix") ident [ type ] "=" expr
assign      = lvalue "=" expr
compoundAssign = lvalue ("+=" | "-=" | "*=" | "/=") expr
lvalue      = ident | expr "." ident
outStmt     = "out" [ expr ]
ifStmt      = "if" expr { statement }
              { "else" "if" expr { statement } }
              [ "else" { statement } ] "end"
forStmt     = "for" ident "in" ( expr (".." | "..=") expr | expr )
              { statement } "end"
whileStmt   = "while" expr { statement } "end"
retStmt     = "ret" [ expr ]

expr        = orExpr
orExpr      = andExpr { "or" andExpr }
andExpr     = notExpr { "and" notExpr }
notExpr     = "not" notExpr | comparison
comparison  = additive [ compOp additive ]
additive    = multiplicative { ("+" | "-") multiplicative }
multiplicative = unary { ("*" | "/" | "%") unary }
unary       = "-" unary | postfix
postfix     = primary { "(" [ expr { "," expr } ] ")"
                      | "[" expr "]" | "." ident }
primary     = intLit | floatLit | stringLit | "true" | "false"
            | ident | "(" expr ")"
            | "[" [ expr { "," expr } ] "]"
            | ident "{" ident ":" expr { "," ident ":" expr } "}"
            | "ask" stringLit
compOp      = "==" | "!=" | "<" | ">" | "<=" | ">="
```

Notes on the grammar:

- One statement per line; there are no semicolons. The line structure
  is what separates statements, so a statement does not continue onto
  the next line.
- In a `for` range, the bounds are `int` expressions; in a `for` over
  a list, the expression after `in` is a list value.
- `ask` takes a prompt string and is an expression, so its result can
  be assigned or converted directly: `var age = int(ask "age? ")`.
- String literals may contain `{expr}` interpolation (section 2.4).
