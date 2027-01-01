# Born roadmap

Direction from Xay (2027-01-01): Born must really be fast, not slow.
Speed first. Self-hosting after everything else is done.

## Done

### Born 1.0.0 — full language
- Own syntax: `start/end`, `fun/var/fix`, `if/for/while`, `out/ask`,
  list, `type`, `import fs/net/json/math/time`
- Compiler direct to native x86-64 machine code, Windows `.exe`
  primary, Linux supported, same semantics
- Spec, examples, tests, benchmarks, MIT license
- Open source: github.com/nardjay/born-language

### Born 1.1.0 — first speed pass
- Constant folding, inlining, lean call frames, register-direct
  arguments, immediate operands, loop rotation, dead-function
  elimination
- 86/86 tests. fib same-session 12.6 ms -> 7.54 ms (about 1.67x)
- Compile 3.92 ms vs C 114 ms / C++ 165 ms (30-42x faster)
- Still about 2.1x slower than C on fib(30). Not done with speed.

### Born 1.2.0 — second speed pass

Detail in `SPEED-PLAN.md`.

- Fair benchmarks (size from stdin): fair loop 1.00x C, list 1.00x,
  call-heavy 1.30x, string 0.70x, record 0.50x, startup 0.97x
- Tail-call optimization, multi-statement inlining, bounded
  recursive expansion, CSE, copy propagation, dead stores,
  div/mod by constant without `idiv`, register allocation by use,
  for-list length hoisting, split runtime
- Same-session A/B vs 1.1.0: fib(32) 19.31 -> 11.05 ms,
  call-heavy 340 -> 198 ms, nested 34.96 -> 18.81 ms
- Executables 77 KB -> about 8.4 KB small / 16.8 KB with stdin
- Compile 4.33 ms vs C 114 ms / C++ 165 ms, still under 10 ms
- 94/94 tests, Windows verified under Wine
- Honest gap: recursive fib still about 2x slower than C; the
  1.0-1.3x fib target was not reached. Fair loop target reached.

## Then: Born 1.3 — completeness gaps

Only after speed is proven. Candidates, Xay picks order:

- Multi-file programs (user modules, not only built-in imports)
- HTTPS in `net`
- Better string tools (split, trim, contains, replace)
- Map/dictionary type if it stays clean
- Error handling design that fits Born (no bloat)
- More examples and a simple tutorial for new users and AI

Non-goals stay non-goals unless Xay changes them: no package
manager bloat, no classes/OOP, no English-sentence syntax.

## Later: Born 2.0 — self-hosting

After everything above:

1. Add only what Born still lacks to write a compiler in Born
2. Rewrite the compiler in Born, piece by piece, tests green
3. C++ compiler builds Born compiler; Born compiler builds itself;
   outputs must match. That is the proof.
4. C++ version stays as bootstrap in repo history

## Not for now (Xay, 2027-01-01)

- No Mac, no Android for now ("wag muna ang mac at android").
  Born stays Windows + Linux, x86-64.
- GUI toolkit and editor tools only if Xay asks later.

## Rules all the way

- Correctness beats speed; a faster wrong program is a bug
- Honest benchmarks, published win or lose
- Easy to write stays: new features must keep Born clean
- Small and no bloat; remove useless parts instead of hiding them
- Every release: tests pass, Windows verified, GitHub pushed
