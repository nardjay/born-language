# Born Language Specification

Born is a programming language designed to be easy for humans and AI to
write, and stupidly fast to run. It has a C++-like structure with cleaner
syntax, and it compiles directly to native machine code — x86-64
for Windows and Linux, ARM64 for Android since 3.1.0 — or, since
2.7.0, to a WebAssembly module. There is
no interpreter and no transpiler: a Born program becomes a native
executable, an Android APK, or a real `.wasm` module.

- Target platforms: Windows PC (`.exe`), Linux (ELF), and Android
  (ARM64 APK or ELF, section 13.5) with the same semantics apart
  from the stated Android gaps, plus WebAssembly (`.wasm`,
  section 13.2) for the console core of the language.
- Source files use the `.born` extension.
- Born is open source under the MIT license (see `LICENSE`).

This specification describes Born 3.3.0. Compatibility across
releases is governed by [STABILITY.md](STABILITY.md): within
3.x, programs that compile keep compiling with the same meaning.

This document is the complete reference for the language: grammar,
semantics, the standard library, error behavior, and the compiler CLI.
A reader who follows this specification can write correct Born programs.

## 1. Design principles

- **Easy to write.** One clear way to do each thing. Readable symbols and
  short keywords. No semicolons, no braces for blocks.
- **Stupidly fast.** Direct native machine code (x86-64, and ARM64
  on Android), no runtime interpreter in the way.
- **Small core, tools by import.** The core language is deliberately
  small. Heavier tools live in importable standard library modules
  (`fs`, `net`, `json`, `math`, `time`, `str`, `os`, `bit`, `gc`) and are only present
  when imported. A program can also be split across files with
  `import "helper.born"` (section 3.1).
- **Clear errors.** Compile errors point at the exact position and
  suggest corrections for mistyped names. Failures at run time are
  explicit: `try ... else err ... end` handles them, `fail` raises
  them, and library failures are never silent (section 11).

Non-goals: Born has no classes or OOP and no
English-sentence syntax. The GUI (section 10.10) is deliberately
small: one window, widgets with layout/images/menus/timers/canvas, poll events. Memory is garbage-collected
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

String literals are written in double quotes. Source files are
UTF-8, and a literal holds the UTF-8 bytes as written, so
`"Welcome 😀 ñ"` is a 15-byte, 11-character string (section 10.6
for byte versus character counting). The escape sequences are:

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

[registry]
url = "https://example.com/born/index.json"

[dependencies]
mathx = { git = "https://github.com/user/mathx", tag = "v1.0.0" }
textx = { git = "https://github.com/user/textx", branch = "main" }
localx = { path = "../localx" }
```

- Package names are lowercase letters, digits, and underscores,
  starting with a letter, so a name is always a valid alias.
- A dependency is a git URL with at most one of `tag`, `branch`,
  or `rev` (plus an optional `subdir` naming the package folder
  inside a monorepo, since 2.14.0), or a local `path`. A plain
  string dependency is a git URL with no ref. Git is the
  distribution mechanism; since 2.14.0 a registry index
  (section 3.4) can name packages, and resolves to exactly
  these git dependencies. The optional `[registry] url` key
  selects that index.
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
  `born add <name>[@version]` (registry, section 3.4),
  `born add <git-url>[@ref]`, and `born add --path <dir>` add a
  dependency, install it, and update the lock.
- `born build` with no file builds the manifest's `main` and
  names the executable after the package.
- Importing a package that is not a resolved dependency is a
  compile error naming the fix:
  `unknown package 'mathx' (add it to born.toml dependencies and run: born install)`.
- Since 3.3.0 a git URL can be imported directly in code:
  `import "https://github.com/user/repo"`, optionally with a ref
  (`.../repo@v1.0.0`) and/or an alias (`as mylib`). This is sugar
  over the package system above, not a second one. Any URL the
  package system accepts works (`https://`, `http://`, `git@`,
  `ssh://`, `file://`). The package name is the sanitized repo
  basename (lowercased, non-`[a-z0-9_]` becomes `_`, leading
  non-letters dropped; if nothing usable remains, or the result
  collides with a standard module or keyword, an explicit
  `as alias` is required), and it must match the fetched
  package's `born.toml` name, exactly like `born add <url>`.
  The first `born build`/`born check` fetches the repo into the
  cache and pins commit + SHA-256 in `born.lock`: in the
  project's lock when a `born.toml` exists, otherwise in a
  `born.lock` beside the main source file (no `born.toml` is
  created). Later builds verify the pin and work `--offline`
  from the cache. A URL import with no pin yet is pinned and the
  lock rewritten; a pin left by a removed URL import is dropped
  when URL imports are in play; `born.toml` dependencies keep
  the strict lock behavior. Transitive URL imports inside a
  fetched package resolve the same way. Fetching never runs
  package code. The editor/LSP never fetches: an unresolved URL
  import there is a diagnostic telling you to run `born build`
  or `born check`. `born install` resolves `born.toml`
  dependencies; URL-import pins are maintained by build/check.
- Package imports need the file system, so they do not resolve in
  the browser playground; namespaced file imports do.


### 3.4 Package registry (since 2.14.0)

A registry is a single JSON index file that maps package names
to git repositories, so a package can be added by name instead
of by URL. There is no registry server or account: the default
index is `registry/index.json` in the Born repository, fetched
over HTTPS from
`https://raw.githubusercontent.com/nardjay/born-language/main/registry/index.json`,
and anyone can host their own index file.

```json
{
  "version": 1,
  "packages": {
    "mathx": {
      "description": "Small math helpers",
      "versions": {
        "1.0.0": { "git": "https://github.com/user/mathx",
                   "tag": "v1.0.0",
                   "sha256": "<64 hex digits>" },
        "1.1.0": { "git": "https://github.com/user/mathx",
                   "tag": "v1.1.0" }
      }
    }
  }
}
```

- `born add <name>` adds the highest version by
  semantic-version precedence (a prerelease ranks below its
  release); `born add <name>@<version>` adds exactly that
  version. Versions are `MAJOR.MINOR.PATCH` with optional
  `-prerelease` and `+build`. `born search [text]` lists
  packages whose name or description contains the text
  (case-insensitive; no text lists all), newest version first;
  with `--json` it prints
  `{"ok":true,"packages":[{"name":...,"versions":[...],"description":...}]}`.
- A version entry requires `git` and takes at most one of
  `tag` or `rev` (default: the tag `v<version>`), an optional
  `subdir` (the package folder inside a monorepo; also a
  `born.toml` dependency key for git dependencies), an
  optional `sha256` pinning the `born.lock` hash of the
  package files, and an optional `description` (also allowed
  once per package). The index is strictly parsed: unknown or
  duplicate keys, invalid package names (including names
  colliding with a standard library module or keyword),
  invalid versions, URLs, refs, or hashes, and an index over
  4 MiB are all `registry index at <url> is malformed: ...`
  errors.
- The registry URL comes from `$BORN_REGISTRY` if set, else
  `[registry] url` in the project's `born.toml`, else the
  default index above. A registry URL is `https://...`
  (fetched with the system `curl` or `wget`, TLS always
  verified, argument lists only, never a shell), `file://...`
  for a local index, or `http://127.0.0.1/...` /
  `http://localhost/...` for local development; plain
  `http://` to any other host is rejected. With `--offline`,
  `add`/`search` through an HTTPS registry fail before
  fetching; a `file://` registry still works offline.
- Adding by name writes an ordinary git dependency
  (`name = { git = "...", tag = "..." }`, plus `subdir` when
  the entry has one) into `born.toml` and installs it, so
  `born.lock` source/ref/commit/SHA-256 verification and
  offline cache builds are exactly as in section 3.3. Later
  builds never re-read the registry.
- A registry add refuses a name that collides with the root
  package's own name, or with an existing dependency from a
  different source (the same git URL at a new version is an
  upgrade and is allowed), so an index entry cannot silently
  replace a project's package. When the entry lists a
  `sha256`, the installed files are verified against it. On
  any failure during a registry add, `born.toml` and
  `born.lock` are restored to their previous contents.
- Publishing is a pull request adding an entry to the index
  (or hosting your own index): the code stays in the author's
  git repository. Name, versioning, and security rules are in
  `registry/README.md`. Installing still never runs package
  code.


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
| `len(x)`          | Length of a `str` (bytes, not characters; see `str.charLen` in section 10.6), a list (elements), or a map (entries), as `int`. |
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
import crypto
import db
import regex
import zip
import csv
import audio
import notify
import game
import ffi
import socket
import stream
import big
import dec
```

On the WebAssembly target (section 13.2), `net`, `gui`, `thread`,
`server`, `audio`, `notify`, `ffi`, and `socket` are unsupported
and importing one is a compile error; the other modules work,
with `fs`/`os`/`stream` backed by the host's virtual file
system. The 3.2.0 library pack (`crypto`, `db`, `regex`, `zip`,
`csv`, `audio`, `notify`, `game`, `ffi`, sections 10.13-10.21)
and the 3.3.0 additions (`socket`, `stream`, `big`, `dec`, plus
`math`/`str`/`gc` extensions, sections 10.22-10.25) are written
in Born in `runtime-born/` like the rest of the runtime. Every
public function (276) is also listed with an example in
[docs/STDLIB.md](docs/STDLIB.md), generated from the checker's
signature table.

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
| `math.gcd(a, b)`    | `int`                | Greatest common divisor, non-negative. `gcd(0, 0)` is `0`. Since 3.3.0. |
| `math.lcm(a, b)`    | `int`                | Least common multiple, non-negative. `lcm(0, b)` is `0`; overflow is a catchable error. Since 3.3.0. |
| `math.sum(xs)`      | `float`              | Sum of a `list float`; empty is `0.0`. Since 3.3.0. |
| `math.mean(xs)`     | `float`              | Mean of a `list float`; empty is a catchable error. Since 3.3.0. |
| `math.median(xs)`   | `float`              | Median (middle value, or mean of the two middle values); the caller's list is not reordered. Empty is an error. Since 3.3.0. |
| `math.variance(xs)` | `float`              | Population variance (divides by n). For a sample variance multiply by `n / (n - 1)`. Empty is an error. Since 3.3.0. |
| `math.stddev(xs)`   | `float`              | Population standard deviation. Empty is an error. Since 3.3.0. |
| `math.minOf(xs)` / `math.maxOf(xs)` | `float` | Smallest/largest value; empty is an error. Since 3.3.0. |
| `math.fixed(x, decimals)` | `str`          | `x` with exactly `decimals` digits after the point (0..15), rounding half away from zero on the shortest decimal form: `math.fixed(2.675, 2)` is `"2.68"`. Since 3.3.0. |
| `math.grouped(n)`   | `str`                | Integer with thousands separators: `math.grouped(1234567)` is `"1,234,567"`. Since 3.3.0. |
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
interpolation. JSON strings are UTF-8: `\u` escapes decode to
UTF-8 bytes, a surrogate pair combines into one code point, and
a lone surrogate becomes the replacement character U+FFFD.
`json.escape`/`json.quote` pass UTF-8 bytes through unchanged.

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

- Both `http://` and `https://` URLs work on Windows and Linux.
  On Android only plain HTTP works for now: an `https://` URL
  fails cleanly with a clear error (no app-accessible `libssl`;
  section 13.5), never a silent plaintext downgrade. The
  default port is 80
  for HTTP and 443 for HTTPS; an explicit port (`https://host:8443/`)
  is honored. The response body is returned whatever the HTTP status
  code; chunked transfer encoding is decoded.
- HTTPS is real TLS with certificate verification, always on:
  WinHTTP (the Windows operating system TLS stack) on Windows, and
  the system OpenSSL (`libssl.so.3`, dynamically linked) on Linux.
  A certificate that does not verify — wrong host, expired, or
  untrusted issuer — is a failure, never silently accepted. On
  Linux the client requires TLS 1.2 or newer and offers only
  strong ECDHE/DHE AEAD cipher suites (plus the TLS 1.3 AEAD
  suites); SNI is sent for DNS names, not IP literals, and IP
  literal hosts are verified against IP subject alternative
  names.
- IPv6 works for both HTTP and HTTPS (since 2.10.0). IPv6 literal
  hosts use URL brackets — `http://[::1]:8080/`,
  `https://[2001:db8::1]/` — and the `Host` header is bracketed
  the same way. Zone ids (`%eth0`, `%25eth0`) are rejected.
  Hostnames resolve IPv6 (AAAA) and IPv4 (A) addresses and try
  IPv6 first with fallback to IPv4; `localhost` tries `::1` then
  `127.0.0.1`. On Linux, resolution checks `/etc/hosts` (both
  families) and then DNS AAAA/A records via `/etc/resolv.conf`
  nameservers (IPv4 or IPv6, falling back to `8.8.8.8`); on
  Windows it uses `getaddrinfo`. Redirects to bracketed IPv6
  targets work the same way.
- A failure (invalid URL, invalid header, cannot connect, TLS or
  certificate failure, bad response, too many redirects) raises
  inside `try`; outside `try` it returns `""` and `lastError()`
  holds the message. A whole request, redirect chain included, has
  a 30 second deadline.
- On Linux, a program that uses `net` dynamically links
  `libssl.so.3` (present on most Linux systems) and `libc.so.6`.
  Programs that do not use `net`, `gui`, `thread`, or
  `server.listenTls` have no library dependencies at all. On
  Windows, `net` uses the operating system's `ws2_32.dll` and
  `winhttp.dll`.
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

Strings are byte strings. `len(s)`, `s[i]`, `str.byte`, and
`str.slice` count bytes, and the byte tools below match byte
sequences exactly, so UTF-8 text passes through unchanged and can
be matched as bytes. `trim` removes ASCII whitespace (space, tab,
newline, carriage return). Since 2.11.0 the `str.char*` tools
decode UTF-8 on top of the same bytes, and `upper`/`lower` also
map Latin-1 letters. Nothing about the byte tools changed.

A "character" in the `char*` tools is one Unicode code point, not
a grapheme cluster: a combining mark counts separately from its
base letter (the letter `e` followed by combining acute
U+0301 is 2 characters), and a flag or family emoji built from
several code points counts as several characters. Since 3.3.0
the `grapheme*` tools count user-perceived characters instead:
combining marks, variation selectors, emoji modifiers and ZWJ
sequences, regional-indicator flag pairs, Hangul jamo, spacing
marks in the main Indic blocks, keycaps, tag characters, and
CR LF stay in one cluster (a practical subset of Unicode
UAX #29; rare scripts may split where full UAX #29 would join).
There is no normalization or locale handling.

Every `char*` tool (and `reverse`, `chars`, `indexOfChar`)
requires the whole string to be valid UTF-8: overlong forms,
surrogate encodings, code points above U+10FFFF, stray
continuation bytes, and truncated sequences are a catchable
runtime error naming the function and the byte offset of the
first bad sequence, for example
`str.charLen: invalid UTF-8 at byte 5`. Outside `try` it prints
`runtime error: ...` and exits 1, like the other checked string
errors (section 11.2). Nothing is silently replaced; test with
`str.validUtf8` first when the bytes are untrusted.
`str.upper`/`str.lower` are the deliberate exception: they never
fail, and bytes that are not valid UTF-8 pass through unchanged,
preserving the pre-2.11 behavior for non-UTF-8 data.

| Function                    | Returns     | Meaning                                          |
|-----------------------------|-------------|--------------------------------------------------|
| `str.split(s, sep)`         | `list str`  | Parts of `s` separated by `sep`. Empty `sep` splits into single bytes. `split("", ",")` is `[""]`; `split("", "")` is `[]`. |
| `str.join(parts, sep)`      | `str`       | `parts` joined with `sep` between them.          |
| `str.byte(s, i)`            | `int`       | Byte at position `i` (0..255). Out of range is a runtime error. |
| `str.char(code)`            | `str`       | 1-byte string for `code` 0..255; outside is a runtime error. |
| `str.slice(s, start, end)`  | `str`       | Bytes `start` up to `end`, clamped to the string; never fails on range. |
| `str.indexOf(s, sub)`       | `int`       | First byte position of `sub` in `s`, or `-1`. Empty `sub` is `0`. |
| `str.repeat(s, n)`          | `str`       | `s` repeated `n` times; negative `n` is a runtime error. |
| `str.trim(s)`               | `str`       | `s` without leading/trailing ASCII whitespace.   |
| `str.contains(s, sub)`      | `bool`      | Whether `sub` occurs in `s`. Empty `sub` is `true`. |
| `str.replace(s, from, to)`  | `str`       | `s` with every `from` replaced by `to`. Empty `from` returns `s` unchanged. |
| `str.upper(s)` / `str.lower(s)` | `str`   | ASCII and Latin-1 upper/lower case (below). Never fails. |
| `str.startsWith(s, pre)`    | `bool`      | Whether `s` starts with `pre`. Empty `pre` is `true`. |
| `str.endsWith(s, suf)`      | `bool`      | Whether `s` ends with `suf`. Empty `suf` is `true`. |
| `str.charLen(s)`            | `int`       | Number of Unicode code points in `s`. Since 2.11.0. |
| `str.charAt(s, i)`          | `str`       | The `i`-th code point as a 1-character string. Out of range is a runtime error. Since 2.11.0. |
| `str.codePointAt(s, i)`     | `int`       | The code point at character index `i`. Out of range is a runtime error. Since 2.11.0. |
| `str.charSlice(s, start, end)` | `str`    | Characters `start` up to `end`, clamped like `str.slice`; never fails on range. Since 2.11.0. |
| `str.fromCodePoint(cp)`     | `str`       | 1-character string for code point `cp`, 0..1114111 excluding surrogates 55296..57343; outside is a runtime error. Since 2.11.0. |
| `str.validUtf8(s)`          | `bool`      | Whether `s` is valid UTF-8. Never fails. Since 2.11.0. |
| `str.reverse(s)`            | `str`       | `s` with its code points in reverse order (combining marks move too). Since 2.11.0. |
| `str.chars(s)`              | `list str`  | `s` split into its code points, one 1-character string each. `chars("")` is `[]`. Since 2.11.0. |
| `str.indexOfChar(s, sub)`   | `int`       | First character position of `sub` in `s`, or `-1`. Empty `sub` is `0`. Both must be valid UTF-8. Since 2.11.0. |
| `str.padLeft(s, width, pad)` | `str`      | Pad on the left to `width` code points, repeating/truncating `pad`. Already wide enough returns `s`. Empty pad or negative width is an error. Since 3.3.0. |
| `str.padRight(s, width, pad)` | `str`     | Pad on the right to `width` code points. Since 3.3.0. |
| `str.center(s, width, pad)` | `str`       | Pad both sides to `width` code points; the extra pad goes on the right. Since 3.3.0. |
| `str.graphemes(s)`          | `list str`  | `s` split into grapheme clusters. Invalid UTF-8 is an error like the `char*` tools. Since 3.3.0. |
| `str.graphemeLen(s)`        | `int`       | Number of grapheme clusters in `s`. Since 3.3.0. |
| `str.graphemeSlice(s, start, end)` | `str` | Clusters `start` up to `end`, clamped like `str.charSlice`. Since 3.3.0. |

`str.upper`/`str.lower` map ASCII letters and the Latin-1
letters À-Þ (U+00C0..U+00DE, except × U+00D7) to à-þ
(U+00E0..U+00FE, except ÷ U+00F7) and back. ß (U+00DF) and ÿ
(U+00FF) have no one-code-point Latin-1 partner — their full
mappings are `SS` and Ÿ (U+0178) — so they are left unchanged,
as is every other code point (Greek, CJK, emoji, ...). The
mapping is one code point to one code point and never changes
the byte length. Before 2.11.0 only ASCII letters changed, so
`str.upper("café")` was `"CAFé"`; it is now `"CAFÉ"`. That is
the one intentional behavior change in 2.11.0, and it only
affects valid UTF-8 Latin-1 letters.

```text
import str

start
  var parts = str.split("sword,shield,potion", ",")
  out str.join(parts, " + ")        // sword + shield + potion
  out str.trim("  hi  ")            // hi
  out str.replace("hello world", "world", "Born")
  out str.upper("born")             // BORN
  var text = "Hello 😀 ñ"
  out len(text)                     // 13 (bytes)
  out str.charLen(text)             // 9 (code points)
  out str.charAt(text, 6)           // 😀
  out str.upper("café ñandú")       // CAFÉ ÑANDÚ
end
```

String literals in source are UTF-8 bytes as written, and
interpolation, `fs`, `net`, and `json` pass UTF-8 through
unchanged; JSON `\u` escapes decode to UTF-8, surrogate pairs
combine into one code point, and a lone surrogate becomes the
replacement character U+FFFD (section 10.4).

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
| `os.name()`     | `str`       | `"windows"`, `"linux"`, `"android"`, or `"wasm"`, the target the program was built for. |
| `os.cwd()`      | `str`       | Current working directory. Failure raises in `try`, else `""`. |
| `os.run(cmd)`   | `int`       | Run a program directly, no shell: `cmd` is a `list str`, program first (searched on `PATH`), then arguments. Inherits stdout/stderr; returns the exit code (128 + signal when killed on Linux). Cannot-start is a catchable failure. |
| `os.capture(cmd)` | `str`     | Like `os.run`, but stdout is captured and returned; stderr is inherited. A nonzero exit or cannot-start is a catchable failure. |
| `os.writeStdout(text)` | —    | Write exactly `text` to standard output, no newline added, straight to the OS (since 2.9.0). For protocols that frame messages themselves. |
| `os.readStdin(maxBytes)` | `str` | Read at most `maxBytes` raw bytes from standard input, capped at 1 MiB per call (since 2.9.0). Returns `""` at end of input and may return fewer bytes than asked; loop for an exact count. `maxBytes` must be positive. |

`os.readStdin` shares its buffer with `ask`, so mixing the two
never loses buffered bytes: `ask` reads a line, `os.readStdin`
reads the raw bytes after it, and the other way round. Together
with `os.writeStdout` this is the byte-exact standard-stream
surface a protocol program needs; the language server
(section 13.3) is built on it. On the wasm target both use the
host stdin/stdout.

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
| `gc.pin(value)`     | `int`   | Pin a heap value (`str`, `list`, `map`, or record) against collection and return its data address for `ffi`. Since 3.3.0; UNSAFE, see below. |
| `gc.unpin(addr)`    | `bool`  | Release one pin. `false` for a bad address or double unpin (an answer, not a failure). Since 3.3.0. |

`gc.pin` keeps the value and everything it references alive
across `gc.collect()` until the matching `gc.unpin`. Pinning the
same object again returns the same address and increments a
reference count; the object is released at the last unpin. The
collector is non-moving, so a pinned address does not move. The
returned address is the value's data address: for a `str`, the
NUL-terminated bytes (byte length at `addr - 8`); for a `list`,
the element array (8-byte slots; growing the list may move the
array, so do not push while pinned); for a `map` or record, the
object address (record fields are 8-byte slots in declaration
order; maps are opaque). A scalar argument is a compile error.
**Pinning is unsafe in the same way `ffi` is:** C must not use
the address after the last unpin or write out of bounds.
Pinning keeps memory alive; it does not make raw access safe.
On WebAssembly `gc.pin`/`gc.unpin` work as roots in linear
memory even though `ffi` itself is unsupported there.

### 10.10 `gui` — desktop window and widgets (since 2.5.0; layout, images, menus, timers, canvas since 2.13.0)

One dark-themed window with custom-drawn widgets, the same API and
look on Windows (native Win32: `user32`/`gdi32`, no toolkit),
Linux (X11 via `libX11.so.6`), and Android (software rendering on
`ANativeWindow` inside the Java host shell, section 13.5; touch
acts as the mouse, and the shell forwards hardware keys and the
soft keyboard). Born has no closures, so events use a
poll model: `gui.poll()` waits for the next event, then your code
checks what happened (`gui.clicked`, `gui.changed`,
`gui.menuClicked`, `gui.timerFired`, `gui.key`). Widgets are
positioned in pixels (`x`, `y`, `w`, `h` from the window's
top-left), or auto-placed by `gui.row` / `gui.col` layout
containers. After a resize `gui.poll()` returns `true` and
`gui.width()` / `gui.height()` give the new size; root containers
re-layout in place, and `gui.setPos` can move them.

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
| `gui.poll()` | `bool` | Wait for the next event; `true` when something happened (click, change, resize, menu, timer, key, mouse drag), `false` when the window closed. |
| `gui.clicked(id)` | `bool` | Whether the last `poll()` clicked this button, image, or canvas. |
| `gui.changed(id)` | `bool` | Whether the last `poll()` changed this input (typing/Enter), checkbox, or list selection. |
| `gui.close()` | — | Close the window; the next `poll()` returns `false`. |
| `gui.width()` / `gui.height()` | `int` | Current window client size. |
| `gui.redraw()` | — | Redraw the whole window now (after canvas drawing). |
| `gui.x(id)` / `gui.y(id)` / `gui.w(id)` / `gui.h(id)` | `int` | A widget's current position and size. |
| `gui.setPos(id, x, y)` | — | Move a widget; a container's children follow. |
| `gui.row(x, y, padding, gap)` | `int` | Row layout container: children placed left to right, auto-sized. |
| `gui.col(x, y, padding, gap)` | `int` | Column layout container: children placed top to bottom, auto-sized. |
| `gui.add(container, widget)` | — | Place a widget in a container; its `x`/`y` are overwritten, `w`/`h` kept. Containers nest. A widget belongs to at most one container; menus, menu items, and timers cannot be placed. |
| `gui.loadImage(path)` | `int` | Decode a BMP or PNG file; returns an image id (separate from widget ids). Works before `gui.window`. At most 64 loaded images. |
| `gui.image(img, x, y, w, h)` | `int` | Show a loaded image scaled (nearest-neighbor) to `w`×`h`. |
| `gui.imageWidth(img)` / `gui.imageHeight(img)` | `int` | A loaded image's pixel size. |
| `gui.imagePixelAt(img, x, y)` | `int` | Pixel as `A<<24\|R<<16\|G<<8\|B`, or -1 outside. |
| `gui.setImage(id, img)` | — | Swap the image shown by an image widget. |
| `gui.menu(title)` | `int` | Add a menu to the menu bar across the top 28 px of the window; returns the menu id. Leave that strip free when menus are used. |
| `gui.menuItem(menu, title)` | `int` | Add an item to a menu; returns the item id. |
| `gui.menuSeparator(menu)` | `int` | Add a separator line to a menu. |
| `gui.menuClicked(item)` | `bool` | Whether the last `poll()` chose this menu item. |
| `gui.timer(ms)` | `int` | Repeating timer (1 to 3600000 ms) that wakes `poll()`; returns the timer id. Missed firings coalesce into one. |
| `gui.stopTimer(id)` | — | Stop a timer. |
| `gui.timerFired(id)` | `bool` | Whether this timer fired in the last `poll()`. |
| `gui.canvas(x, y, w, h)` | `int` | Pixel canvas widget for 2D drawing. |
| `gui.canvasClear(id, color)` | — | Fill with a `0xRRGGBB` color; drops stored text. |
| `gui.canvasRect(id, x, y, w, h, color)` | — | Filled rectangle, clipped to the canvas. |
| `gui.canvasCircle(id, cx, cy, r, color)` | — | Filled circle, clipped. |
| `gui.canvasLine(id, x1, y1, x2, y2, color)` | — | 1 px line (Bresenham), clipped. |
| `gui.canvasPixel(id, x, y, color)` | — | One pixel. |
| `gui.canvasPixelAt(id, x, y)` | `int` | Pixel color `0xRRGGBB`, or -1 outside. |
| `gui.canvasText(id, x, y, text, color)` | — | Text drawn over the canvas; stored (max 256) and replayed on every redraw until `canvasClear`. |
| `gui.mouseX()` / `gui.mouseY()` | `int` | Last known mouse position in the window. |
| `gui.mouseDown()` | `bool` | Whether the left mouse button is held. Mouse motion while held makes `poll()` return `true` (dragging). |
| `gui.key()` | `int` | Key code of the last `poll()`'s key event, or 0. |
| `gui.keyPressed()` | `bool` | Whether that key event was a press (not a release). |
| `gui.keyHeld(code)` | `bool` | Whether a key is currently held down (for games). |

Layout: a row places children left to right and a column top to
bottom, with `padding` inside the container edge and `gap` between
children; the container auto-sizes to fit, so containers nest and a
parent sees the child's final size. Absolute placement still works
for widgets never added to a container.

Images are decoded in Born (no platform image library). Supported,
stated plainly: BMP with a BITMAPINFOHEADER or BITMAPCOREHEADER,
uncompressed (BI_RGB; 32bpp BI_BITFIELDS with the standard BGRA
masks), 8bpp palette / 24bpp / 32bpp, bottom-up or top-down; PNG
color types 0 (gray), 2 (RGB), 3 (palette), 4 (gray + alpha), 6
(RGBA) at every bit depth PNG allows for them (1/2/4/8/16; 16-bit
samples keep the high byte), `tRNS`, interlaced (Adam7) and
non-interlaced. Chunk CRCs and the zlib Adler-32 are verified, so a
corrupt or unsupported file is a catchable library failure, never
garbage pixels. Limits: 8192×8192 and 16,777,216 pixels per image,
64 MiB per file. Image alpha is blended against the window
background when scaled. A 32bpp BMP whose alpha bytes are all zero
is treated as opaque.

Menus are custom-drawn (same look on both platforms): click a title
to open, click an item to choose it, click elsewhere or press
Escape to close; Up/Down + Enter and Left/Right work while a menu
is open. Opening or closing a menu also makes `poll()` return
`true`.

Keyboard: Tab cycles focus between widgets; Space activates a
focused button or checkbox; Enter activates a focused button and
reports `changed` for a focused input. Every key press and release
also makes `poll()` return `true` with `gui.key()` /
`gui.keyPressed()` set, whether or not a widget used the key, so
games can read arrows/WASD directly; on Windows a typed character
arrives as its own following `poll()` (WM_CHAR), on Linux the
character is handled in the same event. Key codes: letters and
digits use their ASCII codes (letters always uppercase, so W is
87), space 32, enter 13, escape 27, tab 9, backspace 8, delete
127, punctuation its ASCII code, arrows 1001 (left) / 1002 (right)
/ 1003 (up) / 1004 (down), home 1005, end 1006, shift 1007, ctrl
1008, alt 1009, F1–F12 are 1010–1021. Key auto-repeat reports as
repeated presses. At most 256 widgets (containers, menus, items,
and timers count). Widget ids are small integers; using an id that
does not exist, calling widget functions before `gui.window`,
`gui.listAdd` on a non-list, `gui.add` cycles, or a bad image file
is a library failure (catchable in `try`, sentinel outside).
Widget text, list items, canvas text, and loaded images are
GC-rooted by the runtime, so collections between events cannot
free them.

Platform notes: a Windows program that imports `gui` is built as a
GUI-subsystem executable (no console window; `out` output has
nowhere to go — use `os.err` only while debugging under a console).
A Linux program that imports `gui` links `libX11.so.6`; programs
that do not import it stay fully static, and runtime chunks for
unused gui features (for example the PNG decoder) are not linked
into programs that never call them. Text is drawn with one
built-in font size; strings are bytes (section 12), and text input
accepts printable ASCII — multi-byte UTF-8 typing is not yet
supported, though UTF-8 text passed to labels/buttons renders as
the platform font allows. No dialogs, multiple windows, or
scrolling containers yet. The full sample is
`examples/apps/gui-paint/` (layout, image, menus, timer, canvas);
`examples/apps/gui-counter/` covers the basic widgets.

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

### 10.12 `server` — HTTP and HTTPS server (since 2.6.0; HTTPS and IPv6 since 2.10.0)

A small HTTP/1.1 server, plain HTTP or HTTPS. Since 2.10.0 the
listeners bind dual-stack IPv6+IPv4 on all interfaces (`[::]`
with IPv4-mapped clients accepted, falling back to `0.0.0.0` when
IPv6 is unavailable); `listen6`/`listenTls6` bind IPv6 only.
The intended shape is one thread per client; see
`examples/apps/api-server/` for a complete concurrent JSON API
and `examples/apps/https-server/` for the same API over TLS.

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
| `server.listen(port)` | `int` | Listen for plain HTTP on dual-stack IPv6+IPv4 `port` (1..65535); returns the server id. A port already in use is a library failure. At most 64 servers at once. |
| `server.listen6(port)` | `int` | Like `listen`, but IPv6 only (`[::]:port`); no IPv4 fallback. Since 2.10.0. |
| `server.listenTls(port, certFile, keyFile)` | `int` | Listen for HTTPS on dual-stack IPv6+IPv4 `port`, serving the PEM certificate chain in `certFile` (leaf first, then intermediates) with the unencrypted PEM private key in `keyFile`. Cert/key load problems are library failures naming the file (see below). Since 2.10.0. |
| `server.listenTls6(port, certFile, keyFile)` | `int` | Like `listenTls`, but IPv6 only. Since 2.10.0. |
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
  Receive and send timeouts are 10 seconds, and one complete
  request (headers + body) must arrive within 30 seconds, so a
  slow-loris client dripping bytes cannot hold a handler past
  that deadline; a timeout or client close makes `next` return
  `false` with no response.
- HTTPS (`listenTls`/`listenTls6`) uses the operating system TLS
  stack: OpenSSL (`libssl.so.3`) on Linux, SChannel on Windows.
  On Android `listenTls`/`listenTls6` fail cleanly with a clear
  error (no app-accessible `libssl`; section 13.5); plain HTTP
  listeners work.
  TLS 1.2 or newer with strong ciphers by default; ALPN offers
  only `http/1.1` (no HTTP/2). The TLS handshake runs lazily on
  the first `server.next(client)` in the handler thread, with a
  10-second deadline, so garbage bytes, plain HTTP sent to a TLS
  port, and slow-loris handshakes fail there — `next` returns
  `false`, no HTTP response is sent, and the acceptor is never
  blocked by a hostile client. After the handshake, keep-alive,
  chunked bodies, `HEAD` suppression, and every size limit behave
  exactly as on plain HTTP, through the same
  `method`/`path`/`body`/`header`/`respond` API.
- Certificate and key files are PEM paths. Load failures are
  catchable library failures with clear messages: cannot read
  certificate/key file (naming the path), invalid certificate
  file (expected a PEM certificate, leaf first), invalid key file
  (expected an unencrypted PEM private key), certificate and key
  do not match, or credentials rejected by the operating system
  (expired certificate, weak key, or unsupported key type).
  Encrypted private keys are not supported and never prompt.
  RSA keys must be at least 2048 bits; EC keys P-256, P-384, or
  P-521. There is one certificate per listener: no SNI-based
  multi-certificate hosting and no client certificates (mTLS).
  Restart the server to reload a renewed certificate. On Linux,
  only programs that call `listenTls`/`listenTls6` link
  `libssl.so.3`; plain HTTP server programs do not. On Windows,
  an RSA key is imported into a uniquely named, Windows-protected
  key container in the user profile for the server's lifetime and
  deleted when the listener's credentials are released; TLS
  renegotiation requests close the connection.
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

### 10.13 `crypto` — hashes, random bytes, hex, base64 (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `crypto.sha256(text)` | `str` | SHA-256 of the text bytes, lowercase hex. |
| `crypto.sha256Bytes(bytes)` | `list int` | SHA-256 of a byte list, as 32 bytes. |
| `crypto.hmac(key, msg)` | `str` | HMAC-SHA256 of `msg` under `key`, lowercase hex. |
| `crypto.randomBytes(n)` | `list int` | `n` bytes (0..16777216) from the OS random source. |
| `crypto.hexEncode(bytes)` | `str` | Bytes as lowercase hex. |
| `crypto.hexDecode(text)` | `list int` | Hex (either case) as bytes. |
| `crypto.base64Encode(text)` | `str` | Text bytes as canonical base64 with padding. |
| `crypto.base64Decode(text)` | `str` | Base64 as text bytes. |
| `crypto.base64EncodeBytes(bytes)` | `str` | Bytes as base64. |
| `crypto.base64DecodeBytes(text)` | `list int` | Base64 as bytes. |

This is hashing and encoding, not encryption: there is no cipher
in 3.2.0, and a hash is not a password store by itself (use a
slow password hash in your design; Born does not ship one yet).
Byte-list inputs are validated (each value 0..255). Hex decoding
rejects odd length and non-hex digits. Base64 decoding ignores
ASCII whitespace, allows omitted padding, and rejects bad
padding, bad length, invalid characters, and nonzero trailing
bits. `randomBytes` uses the OS CSPRNG (`getrandom` on
Linux/Android, `BCryptGenRandom` on Windows); on WebAssembly
there is no host random source, so it fails clearly with
`crypto.randomBytes: no OS random source on this target` instead
of returning weak bytes.

### 10.14 `db` — embedded persistent store (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `db.open(path)` | `int` | Open (or create) a database file; returns a handle. |
| `db.put(db, table, key, value)` | `bool` | Store `value` under `table`/`key` and persist it. |
| `db.get(db, table, key)` | `str` | The stored value. A missing key is an error. |
| `db.has(db, table, key)` | `bool` | Whether `table`/`key` exists. |
| `db.delete(db, table, key)` | `bool` | Delete and persist; `false` when it did not exist. |
| `db.keys(db, table)` | `list str` | Sorted keys in a table. |
| `db.count(db, table)` | `int` | Number of keys in a table. |
| `db.tables(db)` | `list str` | Sorted tables that hold at least one key. |
| `db.close(db)` | — | Close the handle; later use is an error. |

One file holds named tables of string keys to string values.
Keys, values, and table names are binary-safe (any bytes, NUL
included). The format is Born's own (`BORNDB1` magic plus
CRC32-checked records); a truncated file, bad CRC, bad magic, or
trailing garbage makes `db.open` fail with
`db.open: corrupt database file '<path>'` instead of guessing.
The whole database lives in memory while open and every mutation
rewrites the file through a temporary file plus rename, so a
crash leaves either the old or the new complete file. That makes
`db` right for app data and settings, not huge datasets: `put`
costs O(file size). At most 64 handles may be open; an invalid or
closed handle is an error, never a crash. A handle is not
thread-safe, and opening the same file twice gives two
independent in-memory copies where the last writer wins — do not
do that. On WebAssembly the store works on the virtual file
system, but the rename step is copy+remove there, so it is not
atomic.

### 10.15 `regex` — regular expressions (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `regex.match(pattern, text)` | `bool` | Whether the pattern matches anywhere in `text`. |
| `regex.find(pattern, text)` | `str` | First match, or `""` when there is none. |
| `regex.findAll(pattern, text)` | `list str` | All non-overlapping matches. |
| `regex.replace(pattern, text, repl)` | `str` | `text` with every match replaced by the literal `repl`. |
| `regex.split(pattern, text)` | `list str` | `text` split at every match. |

Supported syntax: literals, `.` (any byte except newline),
`*`, `+`, `?`, `{m}`, `{m,}`, `{m,n}` and their lazy forms
(`*?`, `+?`, `??`, `{m,n}?`), character classes with ranges and
negation (`[a-z]`, `[^0-9]`), anchors `^` and `$` (`$` also
matches before a final newline), groups `(...)`, non-capturing
groups `(?:...)`, alternation `|`, and escapes `\d \w \s \D \W
\S \n \r \t` plus escaped punctuation. Matching is search, not
full match: anchor with `^...$` for a full match. Groups do not
capture — `find`/`findAll`/`replace` use whole matches and the
replacement is literal (no `$1`). Matching is byte-based, so
UTF-8 text matches byte-wise and `.`/classes operate on bytes.
Invalid patterns are catchable errors with specific messages
(missing `)`, backwards class range, unknown escape, a
quantifier with nothing to repeat, and so on); patterns are at
most 10000 bytes. Backtracking is bounded by a step budget, so a
catastrophic pattern fails with
`regex: match step limit exceeded (pattern too expensive for this text)`
instead of hanging. One Born gotcha: `{` starts string
interpolation, so a repeat in a string literal must escape it —
write `"a\{2,3}"` and `"^\\d\{3}-\\d\{4}$"`.

### 10.16 `zip` — zip archives (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `zip.write(path, names, contents)` | `bool` | Write an archive with deflate compression. |
| `zip.list(path)` | `list str` | Entry names, in archive order. |
| `zip.read(path, name)` | `str` | One entry's contents, CRC-verified, binary-safe. |
| `zip.has(path, name)` | `bool` | Whether the archive holds an entry. |

`zip.write` always deflates (fixed-Huffman LZ77), with a fixed
1980-01-01 timestamp, so the same input produces the same bytes.
Reading supports stored and deflated entries, including archives
written by other tools, and verifies CRC32. Zip64, multi-disk,
encrypted, and unknown-method archives are rejected with clear
errors. Entry names are validated on write and on read: empty
names, absolute paths, drive letters, backslashes, empty
components, and `.`/`..` components are rejected, so a hostile
archive cannot name a path outside your folder. Directory names
ending in `/` are allowed when otherwise safe. Duplicate names
on write, and `names`/`contents` length mismatch, are errors.
At most 65535 entries. Contents are binary-safe.

### 10.17 `csv` — CSV text (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `csv.parse(text)` | `list list str` | Parse CSV text into rows of fields. |
| `csv.write(rows)` | `str` | Rows as CSV text, CRLF row ends. |
| `csv.parseLine(line)` | `list str` | Parse one CSV row. |
| `csv.writeLine(row)` | `str` | One row as CSV text, no trailing newline. |

RFC 4180 style: quoted fields may contain commas, doubled
quotes, and embedded newlines; rows end with CRLF, LF, or a lone
CR. Writing quotes a field only when it contains a comma, quote,
CR, or LF. Empty input parses to zero rows, a trailing row
terminator does not add an empty row, and a blank middle line is
a row with one empty field. An unterminated quote and junk after
a closing quote are catchable errors. `csv.parseLine("")` returns
one empty field; a line with more than one row is an error
telling you to use `csv.parse`.

### 10.18 `audio` — tones and WAV playback (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `audio.beep(freq, ms)` | `bool` | Play a tone: frequency 20..20000 Hz, duration 1..60000 ms. |
| `audio.playWav(path)` | `bool` | Play a WAV file to completion. |

Honest per platform, never fake success: Windows uses `Beep` /
`PlaySoundA`; Linux renders/plays through `aplay` or `paplay`
when installed and returns `false` when neither is available;
an Android APK queues the request to the Java shell, which plays
it asynchronously (`true` means queued, not heard), while
android-console has no shell and returns `false`. A missing WAV
file is a clear error. On WebAssembly `import audio` is a
compile error. Where there is no audio output the call signals
`audio.beep: no audio output available on this platform` (or the
`playWav` form): catchable in `try`, `false` plus `lastError()`
outside.

### 10.19 `notify` — notifications (since 3.2.0)

`notify.show(title, body)` returns `bool`. Title and body must
not contain NUL bytes and must not both be empty. Linux uses
`notify-send` when installed. An Android APK queues the request
to the Java shell, which posts a real notification
asynchronously (`true` means queued; Android 13+ also needs the
user to grant the notification permission the APK requests).
Windows and android-console have no honest one-call notification
here and return `false` with
`notify.show: notifications are not available on this platform`
instead of faking it with a dialog. On WebAssembly
`import notify` is a compile error.

### 10.20 `game` — game math helpers (since 3.2.0)

| Function | Returns | Meaning |
|----------|---------|---------|
| `game.clamp(x, lo, hi)` | `float` | `x` limited to the range; bounds may be in either order. |
| `game.lerp(a, b, t)` | `float` | Linear interpolation; `t` is not clamped. |
| `game.distance(x1, y1, x2, y2)` | `float` | Distance between two points. |
| `game.rectHit(x1, y1, w1, h1, x2, y2, w2, h2)` | `bool` | Rectangles (corner + size) overlap with positive area; touching edges do not count. |
| `game.circleHit(x1, y1, r1, x2, y2, r2)` | `bool` | Circles (center + radius) touch or overlap; negative radii count as 0. |

Pure helpers, all platforms including WebAssembly. Integer
arguments promote to `float` as usual.

### 10.21 `ffi` — foreign functions, UNSAFE (since 3.2.0)

`import ffi` loads a native shared library (`.dll` on Windows,
`.so` on Linux/Android) and calls C functions in it:

| Function | Returns | Meaning |
|----------|---------|---------|
| `ffi.load(path)` | `int` | Load a library; returns a handle. Failure is an error with the loader's message. |
| `ffi.close(lib)` | `bool` | Unload the library. Pointers from it must not be used afterwards. |
| `ffi.has(lib, name)` | `bool` | Whether the library exports `name`. |
| `ffi.callInt(lib, name, args)` | `int` | Call with integer/pointer arguments (`list int`, max 8); integer/pointer return. |
| `ffi.callVoid(lib, name, args)` | `bool` | Call a `void` C function with integer/pointer arguments. |
| `ffi.callStr(lib, name, args)` | `str` | Call a function returning `char*`; the string is copied. NULL is an error. |
| `ffi.callFloat(lib, name, args)` | `float` | Call with `double` arguments (`list float`, max 8) returning `double`. |
| `ffi.cstr(text)` | `int` | Pointer to a NUL-terminated copy of `text`, for passing strings to C. |
| `ffi.freeCstr(ptr)` | `bool` | Free a pointer from `ffi.cstr`. |
| `ffi.readCstr(ptr)` | `str` | Copy a NUL-terminated C string at `ptr` into a Born string. |

```text
import ffi

start
  var lib = ffi.load("libc.so.6")   // "msvcrt.dll" on Windows
  var text = ffi.cstr("hello Born")
  out ffi.callInt(lib, "strlen", [text])   // 10
  ffi.freeCstr(text)
  ffi.close(lib)
end
```

**This module is unsafe by design.** The library runs with the
program's full privileges. Born cannot check that the signature
you call matches the real C function: a wrong argument count or
type, a bad pointer, use after `ffi.close`, or a crashing C
function can crash the process or corrupt memory, outside every
Born safety guarantee. Only load libraries you trust, with
signatures you know. Born has no variadic or `any` type, so there
is no literal `ffi.call(lib, name, args...)`: arguments travel as
a list, and the typed variants above say how they are passed.
Limits in 3.2.0: at most 8 arguments; no variadic C functions,
no struct-by-value arguments or returns, no callbacks, and no
mixed integer+`double` argument lists (`callFloat` is
all-`double`, the others are all integer/pointer). At most 64
libraries and 1024 live `ffi.cstr` strings; an invalid or closed
handle is a clear error, never a crash, but raw pointers from C
are only as safe as the C code. `ffi.readCstr` refuses a null
pointer and a string with no NUL within 16 MiB. Loading uses
`dlopen`/`dlsym` on Linux/Android and
`LoadLibraryA`/`GetProcAddress` on Windows (ANSI paths/names,
like the rest of the Windows runtime). In an Android APK the
linker namespace and W^X rules decide what may load: system
libraries and libraries packaged with the app work, an arbitrary
`.so` in app storage usually does not. On WebAssembly
`import ffi` is a compile error. See `examples/ffi.born`.


### 10.22 `socket` — raw TCP and UDP (since 3.3.0)

`import socket` is the low-level network layer under `net` and
`server`: plain TCP and UDP sockets with no protocol on top.
Data is a binary-safe `str` (NUL bytes included), the same
representation `net`/`server` bodies use. Sockets are integer
ids; at most 256 are open at once, and ids are reused after
close. One socket id is not thread-safe: use it from one thread
at a time (accepting in one thread while handling accepted
sockets in others is the intended pattern).

| Function | Returns | Meaning |
|----------|---------|---------|
| `socket.connect(host, port)` | `int` | TCP-connect to `host`:`port` (hostname, IPv4, or IPv6 literal); returns a socket id. |
| `socket.listen(port)` | `int` | TCP listener on all interfaces (dual-stack IPv6+IPv4 where available). Port `0` picks a free port. |
| `socket.accept(listener)` | `int` | Wait for one connection; returns its socket id. The listener timeout is inherited. |
| `socket.send(id, data)` | `int` | Send all of `data`; returns the byte count. |
| `socket.recv(id, maxBytes)` | `str` | Receive up to `maxBytes` (1..16777216). `""` means the peer closed cleanly. |
| `socket.udpBind(port)` | `int` | UDP socket bound on all interfaces (dual-stack where available). Port `0` picks a free port. |
| `socket.sendTo(id, host, port, data)` | `int` | Send one datagram (max 65507 bytes); returns the byte count. The host is resolved on every call; IP literals avoid repeated DNS cost. |
| `socket.recvFrom(id, maxBytes)` | `str` | Receive one datagram (1..65536; longer datagrams truncate, as UDP does). |
| `socket.fromHost(id)` | `str` | Sender host of the last `recvFrom` on this socket (`""` before the first). IPv4-mapped senders print as IPv4. |
| `socket.fromPort(id)` | `int` | Sender port of the last `recvFrom` (`0` before the first). |
| `socket.localPort(id)` | `int` | The local port this socket is bound to (the chosen port after binding `0`). |
| `socket.setTimeout(id, ms)` | `bool` | Timeout for `recv`/`send`/`accept`/`recvFrom`. Default 30000 ms; `0` waits forever. |
| `socket.close(id)` | `bool` | Close the socket. `false` for a bad or already-closed id (an answer, not a failure). |

Failures are catchable errors (section 11.2): connect refused,
DNS failure, a timeout (`socket.recv: timed out` — so `""` from
`recv` unambiguously means clean close), a reset peer, or using
the wrong kind of socket (`socket.send` on a listener or UDP
socket, `socket.accept` on a non-listener, `socket.sendTo` on a
TCP connection). There is no TLS in this module; use `net` and
`server` for HTTPS. Windows, Linux, and Android are supported;
on WebAssembly `import socket` is a compile error, like `net`.
See `examples/socket.born`.

### 10.23 `stream` — buffered file streams (since 3.3.0)

`import stream` reads and writes files through 64 KiB buffers,
so a large file can be processed a line at a time in flat
memory instead of loading it whole with `fs.read`. Streams are
integer ids; at most 64 are open at once, and ids are reused
after close. One stream id is not thread-safe.

| Function | Returns | Meaning |
|----------|---------|---------|
| `stream.openRead(path)` | `int` | Open a buffered reader. |
| `stream.openWrite(path)` | `int` | Open a buffered writer, truncating the file. |
| `stream.openAppend(path)` | `int` | Open a buffered writer appending to the file. |
| `stream.readLine(id)` | `str` | Next line without its newline (a trailing CR is stripped, so CRLF works). At end of file returns `""` and `stream.eof` becomes true. |
| `stream.readBytes(id, n)` | `list int` | Up to `n` bytes; fewer at end of file, empty at end of file. |
| `stream.write(id, text)` | `bool` | Buffer `text` (binary-safe); flushes when the buffer fills. |
| `stream.writeBytes(id, bytes)` | `bool` | Buffer bytes (each 0..255, validated). |
| `stream.writeLine(id, text)` | `bool` | Buffer `text` plus `"\n"`. |
| `stream.flush(id)` | `bool` | Write buffered output to the file now. |
| `stream.eof(id)` | `bool` | Whether the reader has reached end of file with nothing buffered. This separates an empty line from the end of file. |
| `stream.close(id)` | `bool` | Flush (writers) and close. `false` for a bad or already-closed id. A final-flush failure is an error/`false`, and the handle is still closed. |

A final line without a newline is returned as-is; `eof` becomes
true on the following read. Failures (missing file, wrong kind,
bad id) are catchable errors with the usual sentinels outside
`try`. Works on every target, including the WebAssembly
virtual file system. See `examples/stream.born`.

### 10.24 `big` — arbitrary-precision integers (since 3.3.0)

`import big` does exact integer arithmetic on decimal strings,
past the `int` range. A value is an optional sign plus digits;
leading zeros and a leading `+` are accepted and normalized
away. Results print exactly and round-trip through files and
JSON. Invalid input and division by zero are catchable errors.

| Function | Returns | Meaning |
|----------|---------|---------|
| `big.fromInt(v)` | `str` | The big value for an `int`. |
| `big.add(a, b)` / `big.sub(a, b)` / `big.mul(a, b)` | `str` | Exact sum, difference, product. |
| `big.div(a, b)` | `str` | Quotient, truncated toward zero like `int` division. |
| `big.mod(a, b)` | `str` | Remainder, taking the dividend's sign. |
| `big.cmp(a, b)` | `int` | `-1`, `0`, or `1`. |
| `big.pow(a, exp)` | `str` | `a` to a non-negative `int` power. A result over 1000000 digits is an error. |

The arithmetic is schoolbook digit work: exact for thousands of
digits, not tuned for cryptography.

### 10.25 `dec` — exact decimals (since 3.3.0)

`import dec` does exact decimal arithmetic on strings, for
money and other values binary floats cannot represent:
`dec.add("0.1", "0.2")` is `"0.3"`. Accepted forms are `12`,
`12.34`, `.5`, and `5.`, with an optional sign. Invalid input
and division by zero are catchable errors.

| Function | Returns | Meaning |
|----------|---------|---------|
| `dec.add(a, b)` / `dec.sub(a, b)` | `str` | Exact sum/difference; result scale is the larger input scale (`dec.sub("5", "5.00")` is `"0.00"`). |
| `dec.mul(a, b)` | `str` | Exact product; result scale is the sum of input scales (`dec.mul("1.20", "3.0")` is `"3.600"`). |
| `dec.div(a, b, scale)` | `str` | Quotient at `scale` digits after the point (0..10000), rounding half away from zero. |
| `dec.round(a, scale)` | `str` | `a` rounded to `scale` digits, half away from zero. |
| `dec.cmp(a, b)` | `int` | `-1`, `0`, or `1`. |

See `examples/big-dec.born` for `big`, `dec`, statistics,
formatting, padding, and grapheme clusters together.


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
  key, a shift count outside 0..63, a byte/char code outside
  0..255, a code point outside 0..1114111 (or a surrogate) given
  to `str.fromCodePoint`, or invalid UTF-8 given to a `str.char*`
  tool (section 10.6),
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
region is 1 GiB since 3.3.0 (128 MiB on Android); a program whose live data
plus fragmentation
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
WebAssembly target the same collector and 1 GiB heap live inside
the module's linear memory (section 13.2); on Android the heap
region is 128 MiB (section 13.5).

## 13. Compiler CLI

The compiler is one binary with these commands:

```text
born build main.born                 compile main.born
born build main.born -o app          name the output executable "app"
born build main.born --target windows
born build main.born --target linux
born build main.born --target wasm      WebAssembly module + host .html
born build main.born --target android   signed Android APK (ARM64)
born build main.born --target android-console
                                     ARM64 ELF for an Android shell
born build main.born --debug            debug build + main.bdbg debug info
born debug main.born                    interactive debugger (section 13.4)
born check main.born                 check the program, produce no executable
born fmt main.born                   rewrite main.born in the canonical style
born fmt --check main.born           report whether main.born is formatted
born check --json main.born          machine-readable diagnostics
born init [name]                     create born.toml and main.born
born add <name>[@version]            add a registry package and install it
born add <git-url>[@ref]             add a git dependency and install it
born add --path <dir>                add a local path dependency
born search [text]                   list registry packages matching text
born install [--offline]             resolve dependencies, write born.lock
born build                           build the manifest package
born lsp                             language server on stdio (LSP, section 13.3)
born --version                       print the compiler version
born emit-runtime runtime-born/main-linux.born --target linux
born emit-runtime runtime-born/main-wasm.born --target wasm
                                     compile the Born runtime to chunks (maintainers)
```

- `born build <file.born>` compiles the program (the main file plus
  everything it imports) to a native executable. The default target
  is the operating system the compiler itself is running on. On
  Windows the output is a `.exe`; on Linux it is an ELF executable.
- `--target windows|linux|wasm|android|android-console` selects
  the target explicitly. Windows, Linux, and Android have the
  same language semantics (Android gaps: section 13.5); `wasm`
  (section 13.2) writes a WebAssembly module (`<name>.wasm`) plus a
  small host page (`<name>.html`) beside it. With `-o <output>`,
  the module is `<output>` if it already ends in `.wasm`, else
  `<output>.wasm`, and the host page takes the same base name.
  `android` writes `<name>.apk` by default; `android-console`
  writes an ARM64 ELF with no extension added.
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
- Package commands (`init`, `add`, `search`, `install`, and
  manifest-aware `build`/`check`) are specified in sections
  3.3-3.4. `born install` prints `ok: N package(s) installed`
  on success; `born add` prints `added <name>` (or
  `added <name>@<version> from registry`) and the same ok line.
- `born lsp` runs the language server on stdio (section 13.3).
  It takes no options; anything after `lsp` is a usage error.
- `born debug [file.born] [--break <spec>] [-- <args>]` runs the
  program under the interactive debugger, and
  `born build <file.born> --debug` writes a debug executable
  plus a `.bdbg` debug-info file (section 13.4).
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
emit-runtime <file> --target windows|linux|wasm|android [-o out.json]`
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
(`runtime-born/main-wasm.born`: core + `fs`/`os` + `json` + the
3.2.0 library pack + the 3.3.0 `stream`/`big`/`dec` code + `platform-wasm.born`). JavaScript is host glue only; there is no
JavaScript implementation of Born. The same backend compiles the
Born compiler itself to the playground's `born.wasm`
(4,513,128 bytes in 2.7.0), which compiles a hello program in the
browser/Node in about 272 ms. A hello-world module is 55,885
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
- Linear memory: initial 2048 pages (128 MiB), maximum 17664
  pages (1104 MiB), grown on demand. Layout: host scratch/null
  guard, runtime data, user data, a 16 MiB shadow stack (locals,
  temps, and GC roots live there, so the collector scans it
  exactly as it scans native stacks), an arena region, then the
  1 GiB GC heap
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
  `import thread`, `import server`, `import audio`,
  `import notify`, `import ffi`, and `import socket` (since
  3.3.0) are compile errors on this
  target, with the exact message
  `module 'net' is not supported on the wasm target` (module name
  substituted). Both compilers produce the same error. Everything
  else — core language, `fs`, `os`, `json`, `math`, `time`, `str`,
  `bit`, `gc`, the 3.2.0 library pack modules `crypto`, `db`,
  `regex`, `zip`, `csv`, `game`, and the 3.3.0 modules `stream`,
  `big`, and `dec` — works with native semantics,
  with two stated exceptions: `crypto.randomBytes` fails clearly
  (no host random source), and `db`/`zip` run on the virtual file
  system where the `db` rename step is copy+remove, not atomic.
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
  `runtime error: stack overflow`, exit code 1. Concretely, in
  3.3.0 one deep-recursion test case needs `--stack-size=4096`;
  all 139 applicable program cases pass with the larger stack,
  and 34 cases importing
  `net`/`gui`/`thread`/`server`/`audio`/`notify`/`ffi`/`socket`
  or using `os.run`/`os.capture` are skipped.
- **No preemption.** A program that loops forever runs forever:
  in the playground it freezes the tab (no Web Worker isolation
  yet). The same is true of a native program, but there the OS
  can kill the process; in a tab, only the browser can.




### 13.3 `born lsp` — language server (since 2.9.0)

`born lsp` is a Language Server Protocol server on stdio,
implemented in Born (`src-born/lsp.born`) as part of the
Born-built compiler. Messages use the standard
`Content-Length` framing. Methods:

- `initialize` / `initialized` / `shutdown` / `exit`, with the
  spec's state rules: requests before `initialize` get error
  `-32002`, requests after `shutdown` get `-32600`, an unknown
  request method gets `-32601`, malformed JSON gets `-32700`
  (id `null`), and a handler failure gets `-32603` without
  killing the server. `exit` ends the process with code 0 after
  `shutdown`, else 1; EOF on stdin does the same.
- `textDocument/didOpen` / `didChange` (full sync) / `didSave` /
  `didClose`, each followed by `publishDiagnostics` from the
  same loader + checker as `born check`, run over the unsaved
  editor buffer: imports resolve relative to the real file, and
  an error in an imported file is published on that file. The
  checker stops at the first error, so one diagnostic is
  published per check. A file with no top-level `start` block is
  checked as a module (no missing-start error). Package imports
  resolve offline from `born.toml` / `born.lock`; the server
  never fetches from the network.
- `textDocument/completion`: keywords, builtins, built-in types,
  standard library modules and members (`fs.`), namespace and
  package `pub` names (`mathx.`), record fields (`player.`), and
  locals/params/globals/functions/types in scope, including
  plain-imported names. Standard library signatures come from
  the checker's own table.
- `textDocument/hover`: signature and documentation for standard
  library members, functions, variables, record types and
  fields, and keywords.
- `textDocument/definition`: locals, functions, types, fields,
  and names from plain, namespace, and package imports; a cursor
  in an import path jumps to that file.
- `textDocument/documentSymbol`: top-level declarations (record
  fields nested, or flat `SymbolInformation` when the client
  does not support hierarchy).
- `textDocument/formatting`: the canonical `born fmt` style as
  one full-document edit; a file that does not parse returns no
  edits instead of an error.

Completion, hover, definition, and symbols are lexical scans, so
they keep working while the code does not parse yet; an inferred
local type comes from the declaration text, not full type
inference. There is no rename, references, signature help, or
semantic tokens yet.

Positions: Born columns are byte columns. The server negotiates
`positionEncoding` per the spec — UTF-16 by default, UTF-8 only
when the client offers UTF-8 without UTF-16 — and converts
through the line text decoding UTF-8, so positions after
multi-byte characters are exact in both encodings. Robustness
caps: 64 KiB header blocks, 64 MiB message bodies, JSON nesting
128, JSON nodes 2,000,000; a header block without a valid
`Content-Length` gets a parse error and the server tries the
next block, giving up after 100 bad blocks in a row.

The C++ bootstrap compiler does not contain the server. Its
`born lsp` delegates to a Born-built compiler — `$BORN_LSP_COMPILER`
first, then `born-born2` / `born-born` beside the bootstrap
executable — and otherwise exits with code 2 and a message
saying how to build one. The shipped `born.exe` is Born-built
and runs the server directly. A VS Code extension (highlighting,
snippets, and a zero-dependency client for this server) is in
`editors/vscode/`; any LSP client can use the same server.

### 13.4 `born debug` and `build --debug` — debugger (since 2.12.0)

`born debug main.born` builds the program with debug
instrumentation into a temporary executable and runs it. The
debugger prompt runs **inside** the program process (the same
model as Python's `pdb`): before every statement, generated
code calls a debug hook with a snapshot of the variables in
scope, and the hook stops at the prompt when a breakpoint or a
stepping command says so. Breakpoints therefore hit **before**
the line executes, and `print` shows values as they are at
that point. The temporary executable is deleted when the
session ends, and `born debug` exits with the program's exit
code. Program arguments go after `--`:
`born debug main.born -- arg1 arg2`. With no file, the
manifest package is debugged, like `born build`.

The session stops at the first statement ("entry") so
breakpoints can be set before running; `run` and `continue`
then run to the next breakpoint (`run` does not restart the
program). Commands at the `(born-debug)` prompt:

```text
break <line> | break <file>:<line> | break <function> [if <expr>]
breakpoints            list breakpoints (also: info breakpoints)
delete <id>            remove a breakpoint
clear <line> | clear <file>:<line>
run, continue (c)      run until the next breakpoint
step (s)               step into the next statement
next (n)               step over calls to the next statement
finish (fin)           run until this function returns
print <expr> (p)       print a variable or expression
locals                 show parameters and local variables
globals                show global variables
backtrace (bt, where)  show the call stack
list [line | file:line]  show source around a line
frame                  show the current location
help (h)               command list
quit (q)               exit the program now
```

- `break` accepts a line in the current file, `file:line`
  (exact path, unique file name, or unique path suffix), or a
  function name (stops at its first statement). A breakpoint
  on a loop header hits on entry and at each iteration
  boundary. `break 9 if i == 3` is a conditional breakpoint:
  the condition is evaluated at each hit in the stopped
  frame's scope, and the program stops only when it is true
  (a condition that errors or is not a `bool` stops with a
  message). The same specs can be preset with
  `born debug --break <spec>` (repeatable) or, when running a
  `--debug` executable directly, with the `BORN_DEBUG_BREAKS`
  environment variable (comma-separated specs; invalid
  entries warn and are ignored).
- `print` evaluates literals, variables (locals, parameters,
  globals), arithmetic with `int`/`float` promotion, string
  `+`, comparisons, `and`/`or`/`not` with short-circuiting,
  record fields, list/map indexing, list literals, and
  `len`/`str`/`int`/`float`/`has`/`keys`. It does not call
  program functions. Values print as Born values: strings
  quoted, lists `[3, 1, 4]`, maps `{"gold": 7}`, records
  `Player { name: "Xay", hp: 50 }`. Snapshots cap long
  strings at 4096 bytes, lists/maps at 64 entries, and nesting
  at depth 8, with a note when a value was cut. Variables
  cannot be assigned from the prompt (snapshots are by value).
- An uncaught `fail` or checked runtime error on the main
  thread (division by zero, index out of bounds, and the
  like) stops in the debugger with the failing frame's
  variables inspectable; `continue` then prints the error and
  exits with code 1, as the program would have. Errors caught
  by `try` and library failures reported through the
  empty-value-plus-`lastError()` convention do not stop, and
  instrumentation preserves `lastError()` exactly. Stack
  overflow and out-of-memory do not stop (the process is not
  in a state where a prompt can run).
- The prompt reads stdin and writes stdout, the same streams
  as the program: a program using `ask` shares input with the
  prompt, and prompt output interleaves with program output.
  End of input at the prompt detaches: the program runs to
  completion with no further stops. An empty line repeats the
  last `step`/`next`/`finish`/`continue`.
- Threads: breakpoints and stepping work in worker threads
  too, but there is one prompt. While one thread is stopped,
  other threads pause at their next statement; the backtrace
  shows the stopped thread. Stepping mode is global, so
  stepping with several active threads can stop in a
  different thread than the one that was stepped from. A
  runtime error in a worker thread does not stop in the
  debugger; it is rethrown by `thread.join` as usual.
- `born build main.born --debug` writes the instrumented
  executable plus `<output>.bdbg`, a JSON debug-info file:
  format `born-debug-info` version 1, with the Born version,
  target, program name, source files with line counts,
  functions with parameters, and the site table — every
  statement site with `id`, `file`, `line`, `function`, `kind`
  (`stmt`, `entry`, or `loop-end`), and its variables with
  `name`, `type`, `scope`, and `location` (`frame snapshot N`
  for parameters/locals, `global N` for globals). The same
  site table and the source text are embedded in the
  executable, so a debug executable is self-contained. The
  `.bdbg` format is Born's own; it is not DWARF or PDB, and
  `gdb`/`lldb` do not read it.
- Debug builds skip the optimizer entirely (no inlining or
  recursive expansion, constant folding, common-subexpression
  elimination, copy propagation, dead-store elimination, or
  accumulator/induction transforms) and return through a
  temporary so tail calls cannot hide frames, so stepping
  matches the source statement by statement. Codegen register
  allocation and peepholes still run; they do not move
  statements. A debug executable is larger and slower than a
  release build (a snapshot is built before every statement).
  `--debug` is native-only: `--target wasm` with `--debug` is
  an error. A default release build is unchanged by the
  debugger's existence: same size and speed as before.
- Very large programs can exceed the compiler's 1 GiB heap
  in a debug build (the instrumented AST is much bigger); the
  Born compiler itself is past that limit today, while a
  generated 2,000-function program debug-builds in about two
  seconds. Release builds are unaffected.

The debugger is implemented in Born as part of the Born-built
compiler (`src-born/debug.born` plus the in-program prompt in
`src-born/debug-runtime.born`). The C++ bootstrap delegates
`born debug` and `born build --debug` to a Born-built compiler
exactly like `born lsp` (`$BORN_COMPILER` first, then the
legacy `$BORN_LSP_COMPILER`, then `born-born2` / `born-born`
beside the bootstrap executable), so the debug executable and
`.bdbg` produced through either entry point are byte-identical.
Without a Born-built compiler to delegate to, the bootstrap
exits with code 2 and a message saying how to build one. The
shipped `born.exe` is Born-built and debugs directly.

### 13.5 Android target (since 3.1.0)

`born build main.born --target android` compiles the program to
ARM64 machine code and packages it as a signed APK:
`lib/arm64-v8a/libborn.so` stored 16 KiB-aligned, a binary
manifest (minSdk 24, targetSdk 34, `INTERNET` and
`POST_NOTIFICATIONS` permissions),
JAR/v1 and APK Signing Block v2 signatures (RSA-2048/SHA-256),
all produced by the compiler itself. No Android SDK, Gradle,
or Kotlin is needed at build time. The signing key is
generated once at `~/.born/android.key.pem` (or
`$BORN_ANDROID_KEY`) and reused so rebuilds update in place;
it is a self-signed development key.
`--target android-console` instead writes a plain ARM64 ELF
(interpreter `/system/bin/linker64`) for an Android shell.

The APK's host is a minimal Java Activity shell:
`com.born.BornActivity`, a fullscreen `SurfaceView` plus a
hidden `EditText` and a KB toggle button, shipped as a
prebuilt `classes.dex` (13,624 bytes, embedded in the
compiler's APK builder) that hosts `libborn.so` over JNI
(`nativeStart`, `nativeSurface`, `nativeTouch`, `nativeKey`,
`nativeClose`). The Java is host glue only, the same role
JavaScript plays for a WebAssembly build (section 13.2): the
app code, the runtime, and the GUI rendering are Born, as are
the compiler and the APK builder/signing. Maintainers can
regenerate the dex from `android-shell/` with `javac` + `d8`
(`android-shell/regen.sh`); building an APK needs no Java
toolchain. An earlier pure-native `NativeActivity` packaging
(no Java at all) crashed on the maintainer's OPPO A18 even as
a minimal diagnostic build, with the root cause not isolated;
it remains in the builder as an option
(`apkBuildEx(..., javaShell=false)`) and is not the default.

Semantics match native with these stated gaps: the process
starts in the app's internal storage, so `fs` paths land there;
console output in an APK mirrors to logcat (tag `Born`) and
`ask` reads EOF; `os.name()` returns `"android"`; the heap
region is 128 MiB; HTTPS client and TLS server fail cleanly
with a clear error (there is no app-accessible `libssl` and
Born bundles no TLS stack yet), while plain HTTP, sockets, and
threads work. The `gui` module software-renders on
`ANativeWindow` with an embedded ASCII bitmap font; touch acts
as the mouse, and the Java shell forwards hardware keys and
the soft keyboard (the KB button toggles the IME; characters
and backspace reach GUI text inputs). Since 3.2.0 the shell
also polls request files in app internal storage for
`notify.show` and `audio.beep`/`audio.playWav`: the runtime
queues the request, the shell posts the notification (requesting
the Android 13+ notification permission) or plays the tone/WAV,
so `true` means queued asynchronously, not delivered or heard;
this queue is not yet device-verified. `ffi` loads through
bionic `dlopen`, subject to the APK linker namespace and W^X
rules (section 10.21). The soft keyboard is
device-tested on an OPPO A18 (Born Notes: UI and keyboard
working, no crash); other Android devices are not yet tested. The
C++ bootstrap compiler does not build this target and says so;
the Born-written compiler does. `born emit-runtime
runtime-born/main-android.born --target android` is the
maintainer runtime-chunk path, like the other targets.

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
