# Born — Syntax Plan

> **Historical design note.** This was the original syntax plan written before Born 1.0.0 was built. It is kept for history and does not describe current status. For the current language see `SPEC.md` and `TUTORIAL.md`; for current direction see `ROADMAP.md`.

Status: plan muna, hindi pa built. Decisions ni Xay, 2027-01-01.

## Goal

**Madaling isulat ng tao at AI, stupidly fast tumakbo.**

- Parang C++ ang structure, pero mas malinis.
- Hindi Rust copy. Sariling keywords.
- Symbols okay basta madali basahin.
- Direct native machine code. Walang interpreter, walang transpiler.
- Maliit na core, walang bloat. Mabibigat na tools nasa `import`.
- Benchmark ang patunay: Born vs C vs C++ (loop, fib, compile time).

## Platform at release (decision ni Xay, 2027-01-01)

- **Windows PC muna.** Compiler gagawa ng Windows `.exe`.
- **Open source sa GitHub.** Public repo, plano `nardjay/born-language`.
  Note: hindi makagawa ng repo ang Muse GitHub app, si Xay ang gagawa ng
  public repo at magbibigay ng access, tapos doon ipu-push.
- **Full na dapat.** Ang target release ay kumpletong language:
  core + input + list + `type` + totoong import tools kasama sa plano.
  Buuin nang tested bawat parte, at ang release goal ay kumpleto.

## File

- Extension: `.born` — halimbawa `main.born`
- Compile: `born build main.born`
- Run sa Windows: `main.exe`

## Keywords (core, 19 lang)

```text
start end fun ret var fix if else for while
break continue import type out ask and or not
true false
```

Walang semicolon. Walang `{ }` pang-block. Bawat block, `end` ang pang-sara.

## Program structure

Parang C++: imports, constants, types at functions sa labas.
Isang `start ... end` lang bawat program — dito tatakbo, parang `int main()` ng C++.
Walang code na tatakbo sa labas ng `start`.

```text
import fs

fix PI = 3.14

fun add(a int, b int) int
  ret a + b
end

start
  out add(2, 3)
end
```

## Types

| Type | Ibig sabihin | Halimbawa |
|---|---|---|
| `int` | buong number, 64-bit | `42`, `-7` |
| `float` | decimal, 64-bit | `3.14` |
| `bool` | true/false | `true` |
| `str` | text | `"hello"` |

Compiler ang huhula ng type pag kaya. Isulat lang ang type pag kailangan linawin.

## Variables

```text
var name = "Xay"      // nababago
var age int = 20      // may type, optional
fix PI = 3.14         // hindi nababago, const

age = age + 1
age += 1              // shortcut, pareho lang: age = age + 1
                      // meron ding -= *= /=
```

## Output, input at string

```text
out "hello"
out name
out "hello {name}, age {age}"   // { } sa loob ng string = variable
out 2 + 3

var name = ask "ano name mo? "   // input galing keyboard, kasama sa full release
out "hello {name}"
```

## Functions

```text
fun add(a int, b int) int
  ret a + b
end

fun greet(name str)
  out "hello {name}"
end
```

- `fun name(params) returnType` — walang return type = walang ibabalik.
- `ret` = return. `ret` lang, walang value, pang-exit agad.

## If / else

```text
if age >= 18
  out "adult"
else if age >= 13
  out "teen"
else
  out "minor"
end
```

## Loops

```text
for i in 1..10        // 1 hanggang 9
  out i
end

for i in 1..=10       // 1 hanggang 10, kasama dulo
  out i
end

var count = 0
while count < 3
  out count
  count += 1
end
```

- `break` = labas agad sa loop
- `continue` = skip sa next ikot

## Operators

```text
+  -  *  /  %          math (% = remainder)
== != < > <= >=        compare
and or not             logic, words hindi && || !
```

```text
if age >= 18 and alive
  out "ok"
end
```

## Comments

```text
// isang linya lang
```

## Import (standard library)

Core ay maliit. Tools, import lang pag kailangan:

```text
import fs
import net
import json
import math
import time
```

Gamit: `fs.read("notes.txt")`, `fs.write("notes.txt", "hello")`.
Decision ni Xay: full na dapat, kaya totoong import tools kasama sa
target release, hindi syntax lang.

## List at type (kasama sa full release)

```text
type Player
  name str
  hp int
end

start
  var p = Player { name: "Xay", hp: 100 }
  var items = ["sword", "shield", "potion"]

  for item in items
    out item
  end

  out p.name
end
```

List, `type` (struct), file tools, input (`ask`) — kasama sa full release plan.
Hindi ipapakita bilang meron na hangga't hindi pa built at tested.

## Error messages (goal)

Malinaw, may linya at ayos na suggestion:

```text
main.born:5: error: hindi kilala ang 'nme'
  out "hello {nme}"
               ^^^
  baka 'name' ang ibig mo sabihin?
```

## Wala muna (non-goals)

- Package manager, GUI, classes/OOP, garbage collector
- English-sentence syntax
- Maraming paraan para sa iisang bagay — isang malinaw na paraan lang

## Buong halimbawa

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

## Decisions ni Xay (2027-01-01)

1. Logic: words — `and` / `or` / `not`. Oo.
2. `total += i` shortcut: hindi pa alam ni Xay. Paliwanag: pareho lang ng
   `total = total + i`, mas maikli lang. Panatilihin, optional gamitin.
3. Input: oo, kasama. Full na dapat ang language.
4. Open source sa GitHub, Windows PC ang target.
