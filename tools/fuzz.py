#!/usr/bin/env python3
"""Bounded fuzz harness for the Born compiler.

Usage:
    python3 tools/fuzz.py [--born PATH] [--cases N] [--seed S]

Feeds malformed inputs to `born check`, `born build`, `born fmt`, and
`born check --json`: random bytes, random tokens, mutations of the
examples/tests, deep nesting, huge literals, unterminated strings,
bad UTF-8, NUL bytes, and long lines. The compiler must always exit
cleanly (0 or a normal error code): never killed by a signal, never
hanging past the per-case timeout, and `--json` output must always
be parseable JSON. `fmt` must never corrupt a file it rejects.

This is a regression harness, not a coverage-guided fuzzer. It runs
a fixed number of cases and exits nonzero on the first failure class
found, printing the failing input path (kept in a temp directory).
Deterministic for a given --seed.
"""

import argparse
import json
import os
import random
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TIMEOUT = 5

TOKENS = [
    "start", "end", "fun", "ret", "var", "fix", "if", "else", "for",
    "while", "break", "continue", "import", "type", "out", "ask",
    "try", "fail", "and", "or", "not", "true", "false", "int",
    "float", "bool", "str", "list", "in", "fs", "net", "json",
    "(", ")", "[", "]", "{", "}", ",", ".", "..", "..=", "+", "-",
    "*", "/", "%", "==", "!=", "<", ">", "<=", ">=", "=", "+=",
    "0", "1", "9223372036854775807", "1e308", '"hi"', '"{x}"', "x",
    "main", "len", "push", "// comment\n", "\n", " ", '"unterminated',
]


def seed_sources():
    sources = []
    for pattern in ("examples/*.born", "examples/modules/*.born",
                    "tests/cases/*.born", "tests/errors/*.born"):
        for path in sorted(ROOT.glob(pattern)):
            sources.append(path.read_bytes())
    return sources


def mutate(rng, data):
    data = bytearray(data)
    for _ in range(rng.randint(1, 8)):
        if not data:
            break
        op = rng.randrange(5)
        pos = rng.randrange(len(data))
        if op == 0:  # truncate
            data = data[:pos]
        elif op == 1:  # byte flip
            data[pos] = rng.randrange(256)
        elif op == 2:  # insert token
            tok = rng.choice(TOKENS).encode()
            data[pos:pos] = tok
        elif op == 3:  # delete chunk
            end = min(len(data), pos + rng.randint(1, 40))
            del data[pos:end]
        else:  # duplicate chunk
            end = min(len(data), pos + rng.randint(1, 40))
            data[pos:pos] = data[pos:end]
    return bytes(data)


def gen_case(rng, sources):
    kind = rng.randrange(10)
    if kind == 0:
        return bytes(rng.randrange(256) for _ in range(rng.randint(0, 2000)))
    if kind == 1:
        return " ".join(rng.choice(TOKENS)
                        for _ in range(rng.randint(1, 200))).encode()
    if kind in (2, 3, 4, 5):
        return mutate(rng, rng.choice(sources))
    if kind == 6:  # deep nesting / chains
        depth = rng.choice([100, 500, 2000, 6000, 30000])
        shape = rng.randrange(5)
        if shape == 0:
            return ("start\n out " + "(" * depth + "1" + ")" * depth
                    + "\nend\n").encode()
        if shape == 1:
            return ("start\n var a = 1\n out " + "a + " * depth
                    + "a\nend\n").encode()
        if shape == 2:
            return ("start\n" + " if true\n" * depth + " out 1\n"
                    + " end\n" * depth + "end\n").encode()
        if shape == 3:
            return ("start\n out " + "[" * depth + "1" + "]" * depth
                    + "\nend\n").encode()
        return ("start\n out " + "-" * depth + "1\nend\n").encode()
    if kind == 7:  # literals / strings
        return rng.choice([
            b"start\n out " + b"9" * 100000 + b"\nend\n",
            b"start\n out 1e" + b"9" * 1000 + b"\nend\n",
            b'start\n out "unterminated\nend\n',
            b'start\n out "interp {x"\nend\n',
            b'start\n out "bad \\q escape"\nend\n',
            b"start\n out 1\nend\n\x00garbage{{{",
            b"start\n var \xff\xfe = 1\nend\n",
            b"\xef\xbb\xbfstart\n out 1\nend\n",
        ])
    if kind == 8:  # long line / many symbols
        if rng.random() < 0.5:
            return b"start\n out " + b"1 + " * 50000 + b"1\nend\n"
        return b"".join(b"fun f%d() int\n ret %d\nend\n" % (i, i)
                        for i in range(2000)) + b"start\n out f0()\nend\n"
    # kind == 9: import tricks (self-contained: missing/cycle-ish names)
    return rng.choice([
        b'import "nope.born"\nstart\n out 1\nend\n',
        b'import "../outside.born"\nstart\n out 1\nend\n',
        b'import "/etc/passwd"\nstart\n out 1\nend\n',
        b'import "x.txt"\nstart\n out 1\nend\n',
    ])


def run_one(born, args, **kw):
    return subprocess.run([str(born)] + args, capture_output=True,
                          timeout=TIMEOUT, **kw)


def main():
    parser = argparse.ArgumentParser(description="Fuzz the Born compiler.")
    parser.add_argument("--born", default=str(ROOT / ("born.exe" if os.name == "nt" else "born")))
    parser.add_argument("--cases", type=int, default=600)
    parser.add_argument("--seed", type=int, default=20270101)
    args = parser.parse_args()
    born = Path(args.born).resolve()
    if not born.exists():
        print(f"error: compiler not found at {born}")
        return 2
    rng = random.Random(args.seed)
    sources = seed_sources()
    failures = []
    with tempfile.TemporaryDirectory(prefix="born-fuzz-") as tmp:
        tmp = Path(tmp)
        src = tmp / "case.born"
        out = tmp / "case.out"
        for i in range(args.cases):
            data = gen_case(rng, sources)
            src.write_bytes(data)
            mode = i % 4
            try:
                if mode == 0:
                    r = run_one(born, ["check", str(src)])
                elif mode == 1:
                    target = "windows" if i % 8 == 1 else "linux"
                    r = run_one(born, ["build", str(src), "-o", str(out),
                                       "--target", target])
                elif mode == 2:
                    before = src.read_bytes()
                    r = run_one(born, ["fmt", str(src)])
                    if r.returncode != 0 and src.read_bytes() != before:
                        failures.append((i, "fmt corrupted a rejected file"))
                        (tmp / f"fail-{i}.born").write_bytes(data)
                        continue
                    if r.returncode == 0:
                        r2 = run_one(born, ["fmt", "--check", str(src)])
                        if r2.returncode != 0:
                            failures.append((i, "fmt output not canonical"))
                            continue
                else:
                    r = run_one(born, ["check", "--json", str(src)])
                    try:
                        json.loads(r.stdout.decode("utf-8"))
                    except Exception:
                        failures.append((i, "--json output not valid JSON"))
                        (tmp / f"fail-{i}.born").write_bytes(data)
                        continue
            except subprocess.TimeoutExpired:
                failures.append((i, f"timeout after {TIMEOUT}s"))
                (tmp / f"fail-{i}.born").write_bytes(data)
                continue
            if r.returncode < 0:
                failures.append((i, f"killed by signal {-r.returncode}"))
                (tmp / f"fail-{i}.born").write_bytes(data)
        if failures:
            print(f"FAIL: {len(failures)}/{args.cases} fuzz cases failed")
            for i, why in failures[:20]:
                print(f"  case {i}: {why} (input kept in {tmp})")
            # Keep the temp dir for inspection by copying failures out.
            keep = Path(tempfile.mkdtemp(prefix="born-fuzz-failures-"))
            for p in tmp.glob("fail-*.born"):
                (keep / p.name).write_bytes(p.read_bytes())
            print(f"failing inputs copied to {keep}")
            return 1
    print(f"OK: {args.cases} fuzz cases, no crashes, hangs, "
          f"corruption, or invalid JSON (seed {args.seed})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
