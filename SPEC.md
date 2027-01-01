# Born Language Specification

Born is a programming language designed to be easy for humans and AI to
write, and stupidly fast to run. It has a C++-like structure with cleaner
syntax, and it compiles directly to native x86-64 machine code. There is
no interpreter and no transpiler: a Born program becomes a native
executable.

- Target platform: Windows PC (`.exe`), with Linux (ELF) also supported
  with the same semantics.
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
  (`fs`, `net`, `json`, `math`, `time`) and are only present when
  imported.
- **Clear errors.** Compile errors point at the exact position and
  suggest corrections for mistyped names. Runtime errors say what went
  wrong and exit with code 1.

Non-goals: Born has no package manager, no GUI toolkit, no classes or
OOP, no garbage collector, and no English-sentence syntax.

## 2. Lexical structure

### 2.1 Keywords

Born has exactly 19 keywords:

```text
start end fun ret var fix if else for while
break continue import type out ask and or not
true false
```

Keywords cannot be used as variable, function, or type names.

The built-in type names `int`, `float`, `bool`, `str`, and `list` are
used in type annotations (section 4). The built-in functions `int(x)`,
`float(x)`, `str(x)`, `len(x)`, and `push(xs, value)` are described in
section 9.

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

A Born file contains, at the top level:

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
  (section 10).

## 4. Types

| Type       | Meaning                          | Example values        |
|------------|----------------------------------|-----------------------|
| `int`      | 64-bit signed integer            | `42`, `-7`            |
| `float`    | 64-bit floating point            | `3.14`, `0.5`         |
| `bool`     | boolean                          | `true`, `false`       |
| `str`      | text string                      | `"hello"`             |
| `list T`   | list of elements of type `T`     | `[1, 2, 3]`           |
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
order:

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
| `len(x)`          | Length of a `str` (characters) or a list (elements), as `int`. |
| `push(xs, value)` | Append `value` to the end of list `xs`.                        |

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
```

### 10.1 `fs` — files

| Function                  | Returns     | Meaning                                          |
|---------------------------|-------------|--------------------------------------------------|
| `fs.read(path)`           | `str`       | Contents of the file; `""` if it cannot be opened. |
| `fs.write(path, text)`    | `bool`      | Write `text` to the file, replacing its contents. `true` on success. |
| `fs.append(path, text)`   | `bool`      | Append `text` to the end of the file. `true` on success. |
| `fs.exists(path)`         | `bool`      | Whether the path exists.                          |
| `fs.remove(path)`         | `bool`      | Delete the file. `true` on success.               |
| `fs.list(dir)`            | `list str`  | Names of the entries in a directory.              |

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

`json.get` searches the top-level object. A missing key returns `""`
from `json.get`, `0` from `json.getInt`, `0.0` from `json.getFloat`,
and `false` from `json.getBool`. For non-string values, `json.get`
returns the value's JSON text. Literal braces inside a Born string
must be escaped as `\{` and `\}` so they are not read as
interpolation.

### 10.5 `net` — HTTP

| Function              | Returns | Meaning                                       |
|-----------------------|---------|-----------------------------------------------|
| `net.get(url)`        | `str`   | Body of an HTTP GET request; `""` on failure. |
| `net.post(url, body)` | `str`   | Body of the response to an HTTP POST with the given request body; `""` on failure. |

```text
import net

var page = net.get("http://example.com/")
out len(page)
```

Note: `net` speaks plain HTTP. HTTPS URLs are not supported.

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

A program with compile errors produces no executable.

### 11.2 Runtime errors

Two runtime conditions are checked:

- division by zero,
- a list or string index outside the valid range.

Either one prints a clear runtime error message and exits the process
with code 1. A program that finishes normally exits with code 0,
unless `ret` in `start` sets a different code (section 7.7).

## 12. Memory model

Born allocates memory from an arena. There is no garbage collector;
that is a stated non-goal. Memory allocated during a run is reclaimed
when the process exits. Programs are expected to be reasonable about
allocation: a program that allocates without bound in a long-running
loop will use growing memory. In exchange, Born programs carry no
collector pauses and no reference-counting overhead.

## 13. Compiler CLI

```text
born build main.born                 compile main.born
born build main.born -o app          name the output executable "app"
born build main.born --target windows
born build main.born --target linux
born check main.born                 check the program, produce no executable
born --version                       print the compiler version
```

- `born build <file.born>` compiles the source file to a native
  executable. The default target is the operating system the compiler
  itself is running on. On Windows the output is a `.exe`; on Linux it
  is an ELF executable.
- `--target windows|linux` selects the target operating system
  explicitly. Both targets have the same language semantics.
- `-o <output>` sets the output file name.
- `born check <file.born>` parses and type-checks the program and
  reports any errors, without producing an executable.
- `born --version` prints the compiler version.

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
import      = "import" ident
global      = ("var" | "fix") ident [ type ] "=" expr
typeDecl    = "type" ident { ident type } "end"
funDecl     = "fun" ident "(" [ param { "," param } ] ")" [ type ]
              { statement } "end"
param       = ident type
startBlock  = "start" { statement } "end"
type        = "int" | "float" | "bool" | "str"
            | "list" type | ident

statement   = varDecl | assign | compoundAssign | outStmt
            | ifStmt | forStmt | whileStmt
            | "break" | "continue" | retStmt | exprStmt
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
