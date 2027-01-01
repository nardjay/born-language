# Born

Born is a programming language built to be easy for humans and AI to
write, and stupidly fast to run.

It has a C++-like structure with cleaner syntax: 19 keywords, no
semicolons, no braces for blocks — every block closes with `end`. Born
compiles directly to native x86-64 machine code. There is no
interpreter and no transpiler; a Born program becomes a native
executable. The primary target is the Windows PC (`.exe`), and Linux
(ELF) is supported with the same semantics.

The core language is small on purpose. Heavier tools live in importable
standard library modules — `fs`, `net`, `json`, `math`, `time` — so a
program only carries what it imports.

Born is open source under the MIT license.

## A first program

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

## Syntax tour

Variables are declared with `var` (mutable) and `fix` (constant). Types
are inferred when they can be, and written when they clarify:

```text
var name = "Xay"
var age int = 20
fix PI = 3.14
age += 1
```

Output uses `out`, input uses `ask`, and strings interpolate
expressions in braces:

```text
var name = ask "what is your name? "
out "hello {name}"
out "hello " + name
```

Functions declare typed parameters and an optional return type. No
return type means the function returns nothing. `ret` returns a value,
or exits the function when given none:

```text
fun add(a int, b int) int
  ret a + b
end

fun greet(name str)
  out "hello {name}"
end
```

Conditionals and loops close with `end`. Logic uses the words `and`,
`or`, and `not`:

```text
if age >= 18 and alive
  out "adult"
else if age >= 13
  out "teen"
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
```

Lists and records cover structured data. `type` declares a record with
typed fields; lists are written with square brackets and iterated
directly:

```text
type Player
  name str
  hp int
end

start
  var p = Player { name: "Xay", hp: 100 }
  var items = ["sword", "shield", "potion"]
  push(items, "elixir")

  for item in items
    out item
  end

  p.hp -= 10
  out "{p.name} has {p.hp} hp"
end
```

Standard library modules are imported before use:

```text
import fs
import math
import time

start
  fs.write("notes.txt", "hello\n")
  out fs.read("notes.txt")
  out math.sqrt(16.0)
  out time.date()
end
```

The full language — every construct, the complete standard library
reference, error behavior, and the grammar — is documented in
[SPEC.md](SPEC.md).

## Building the compiler

The Born compiler is a single C++17 source file, `src/born.cpp`.

On Linux:

```sh
g++ -O2 -std=c++17 src/born.cpp -o born
```

On Windows, build with MinGW g++:

```bat
g++ -O2 -std=c++17 src\born.cpp -o born.exe
```

or with MSVC:

```bat
cl /O2 /std:c++17 src\born.cpp /Fe:born.exe
```

A `build.bat` is provided for the Windows build.

## Compiling and running a Born program

Write a program in a `.born` file, then compile it:

```sh
born build main.born
```

The default target is the operating system the compiler is running on.
On Windows this produces `main.exe`; run it directly:

```bat
main.exe
```

On Linux it produces a native ELF executable:

```sh
./main
```

Useful options:

```sh
born build main.born -o app            # name the output executable
born build main.born --target windows  # build a Windows .exe
born build main.born --target linux    # build a Linux ELF
born check main.born                   # check only, no executable
born --version                         # print the compiler version
```

Compile errors report the file, line, and column, show the source line
with a caret at the problem, and suggest corrections for mistyped
names. Runtime errors — division by zero, or a list/string index out
of bounds — print a clear message and exit with code 1.

## Tests and benchmarks

```sh
python3 tests/run_tests.py        # 94 tests: programs + compile errors
python3 benchmarks/run_benchmarks.py
```

Born 1.2.0 is the second speed release: tail-call optimization,
multi-statement inlining, bounded recursive expansion, common
subexpression elimination, copy propagation, dead-store elimination,
division/remainder by constant without `idiv`, register allocation by
use count with callee-saved temporaries, for-list length hoisting, and
a split runtime so programs only include the runtime parts they use.
Language semantics are unchanged.

Measured on an AMD EPYC Linux VM (median of 11 runs, 2027-01-01;
method and full tables in [benchmarks/RESULTS.md](benchmarks/RESULTS.md)).
Fair workloads read their size from stdin so no compiler can
pre-compute the answer: recursive fib(32) takes Born 15.99 ms against
7.98 ms for C (`gcc -O2`) and 7.90 ms for C++; the fair 50M loop is
32.04 ms against 32.07/32.02 ms (about 1.0x C); call-heavy is 1.30x C;
string building and record access are faster than C (0.70x and 0.50x).
Compiling the fib program takes Born 4.33 ms against 114 ms for gcc
and 165 ms for g++. Same-session A/B against Born 1.1.0 (interleaved
runs): fib(32) 19.31 -> 11.05 ms, call-heavy 340 -> 198 ms, nested
loops 34.96 -> 18.81 ms. Executables shrank from about 77 KB to about
8.4 KB for small programs (16.8 KB for the stdin-reading benchmark
programs, against about 16 KB for C/C++). The remaining gap is
stated plainly: Born is still about 2x slower than C on recursive
fib, because gcc largely transforms that recursion into iteration
while Born runs it as written.

Windows `.exe` output and the Windows `born.exe` compiler were executed
and verified under Wine; a run on a physical Windows PC is still to do.

## Limitations

Born is deliberately focused, and its limits are stated plainly in
[LIMITATIONS.md](LIMITATIONS.md). In brief: `net` speaks plain HTTP
(HTTPS is not supported), memory is arena-allocated with no garbage
collector, there is no package manager, GUI toolkit, or classes/OOP,
and the compiler targets x86-64.

## Repository status

Born is open source, published at
[github.com/nardjay/born-language](https://github.com/nardjay/born-language).

## License

Born is released under the MIT license. See [LICENSE](LICENSE).
