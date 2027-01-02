#!/usr/bin/env python3
"""Generate docs/STDLIB.md, the standard library reference.

The checker signature table (src-born/checker.born) is the source
of truth for which functions exist; the one-line docs come from
the LSP table (src-born/lsp.born), so editor hover and this page
cannot disagree; examples come from tools/stdlib_examples.py.
Generation fails when any public function lacks a doc or an
example, or when a doc/example names a function that does not
exist, so coverage is checked, not hoped for.

    python3 tools/gen_stdlib_ref.py            # rewrite docs/STDLIB.md
    python3 tools/gen_stdlib_ref.py --check    # verify it is current
    python3 tools/gen_stdlib_ref.py --check-examples --born ./born-born2
        # also compile-check every example (born check, no run)

The runtime-only raw module is excluded: normal programs cannot
import it. Special-checked functions (gc.pin, thread.spawn,
math.abs/min/max) are included with hand-written signatures.
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from stdlib_examples import EXAMPLES  # noqa: E402

SPECIALS = {
    "gc.pin": "value str|list|map|record>int",
    "thread.spawn": "worker fun(int) int,arg int>int",
    "math.abs": "number>number",
    "math.min": "number,number>number",
    "math.max": "number,number>number",
}

MODULE_NOTES = {
    "fs": "Files and directories. Paths are plain strings; a path with an embedded NUL is rejected.",
    "math": "Numbers: roots, powers, trig, statistics, and number formatting. `math.PI` and `math.E` are constants.",
    "time": "Wall clock and sleeping.",
    "json": "Read values out of JSON text by key path, and quote strings for JSON output.",
    "net": "HTTP/HTTPS client. For raw TCP/UDP see `socket`; for serving see `server`. Not on the wasm target.",
    "str": "Strings are byte strings; `char*` and `grapheme*` functions count Unicode code points / grapheme clusters. Invalid UTF-8 in those is an error.",
    "os": "Process, environment, and standard streams.",
    "bit": "64-bit bitwise operations on int.",
    "gc": "The garbage collector: statistics, explicit collection, and pinning heap values for `ffi`.",
    "gui": "One window per program, widgets, menus, timers, canvas, mouse, and keyboard. Not on the wasm target.",
    "thread": "Threads, mutexes, and int channels. Not on the wasm target.",
    "server": "HTTP/HTTPS server. Not on the wasm target.",
    "crypto": "SHA-256, HMAC, OS random bytes, hex, and base64. There is no cipher; a hash is not encryption.",
    "db": "Embedded persistent key-value store: tables of string keys to binary-safe string values, CRC-checked on open. One handle is not thread-safe.",
    "regex": "Regular expressions with bounded backtracking; a too-expensive pattern is an error, never a hang.",
    "zip": "Zip archives: deflate write, CRC-verified read, traversal entry names rejected.",
    "csv": "CSV text with quoted fields, embedded commas/newlines, and CRLF.",
    "audio": "Tones and WAV playback where the platform has audio; honest `false` where it does not.",
    "notify": "Desktop/Android notifications where available; honest `false` where not.",
    "game": "Pure game math helpers.",
    "ffi": "UNSAFE foreign functions: load a native `.dll`/`.so` and call C functions. A wrong signature can crash the program. Not on the wasm target.",
    "socket": "Raw TCP and UDP sockets. Data is binary-safe strings. Default timeout 30 seconds; `socket.setTimeout(id, 0)` waits forever. No TLS here (use `net`/`server`). Not on the wasm target.",
    "stream": "Buffered file streams (64 KiB buffers) for large files: line and byte reads/writes without loading the file whole. Works on the wasm target's virtual file system.",
    "big": "Exact arbitrary-precision integers as decimal strings. Division truncates toward zero; the remainder takes the dividend's sign.",
    "dec": "Exact fixed-point decimals as strings, for money-safe arithmetic. Add/sub keep the larger scale, mul adds scales, div/round round half away from zero.",
}


def load_tables():
    checker = open(os.path.join(ROOT, "src-born", "checker.born"),
                   encoding="utf-8").read()
    sigs = {}
    order = []
    for key, sig in re.findall(
            r'chkModuleSigs\["([a-z]+\.[A-Za-z0-9]+)"\] = "([^"]*)"',
            checker):
        if key.startswith("raw."):
            continue
        sigs[key] = sig
        mod = key.split(".")[0]
        if mod not in order:
            order.append(mod)
    for key, sig in SPECIALS.items():
        sigs[key] = sig
    lsp = open(os.path.join(ROOT, "src-born", "lsp.born"),
               encoding="utf-8").read()
    docs = {}
    for key, doc in re.findall(
            r'lspStdDocs\["([a-z]+\.[A-Za-z0-9]+)"\] = '
            r'"((?:[^"\\]|\\.)*)"', lsp):
        docs[key] = doc.replace('\\"', '"')
    return sigs, order, docs


def check_coverage(sigs, docs):
    problems = []
    for key in sorted(sigs):
        if key not in docs:
            problems.append(f"{key}: no doc in src-born/lsp.born")
        if key not in EXAMPLES:
            problems.append(f"{key}: no example in tools/stdlib_examples.py")
    for key in sorted(EXAMPLES):
        if key not in sigs:
            problems.append(f"{key}: example for a function that does not exist")
    for key in sorted(docs):
        if key not in sigs:
            problems.append(f"{key}: doc for a function that does not exist")
    return problems


def signature_text(key, sig):
    params, _, ret = sig.partition(">")
    param_text = ", ".join(p for p in params.split(",") if p)
    text = f"{key}({param_text})"
    if ret and ret != "void":
        text += f" {ret}"
    return text


def example_program(key, example):
    mod = key.split(".")[0]
    if example.startswith("#toplevel\n"):
        return f"import {mod}\n\n" + example[len("#toplevel\n"):] + "\n"
    body = "\n".join("  " + line if line else line
                     for line in example.split("\n"))
    return f"import {mod}\n\nstart\n{body}\nend\n"


def render(sigs, order, docs):
    lines = []
    lines.append("# Born standard library reference")
    lines.append("")
    lines.append("Every public standard library function, with its "
                 "signature and a copy-paste example. This page is "
                 "generated from the compiler's own signature table "
                 "(`tools/gen_stdlib_ref.py`), so it cannot list a "
                 "function that does not exist or miss one that does. "
                 f"Coverage: {len(sigs)}/{len(sigs)} functions "
                 "documented with an example.")
    lines.append("")
    lines.append("Conventions: a library failure records `lastError()` "
                 "and unwinds inside `try`; outside `try` the call "
                 "returns its sentinel (`false`, `\"\"`, an empty list, "
                 "or `-1`). A plain \"no\" answer returns `false` and "
                 "clears `lastError()`. Strings are binary-safe byte "
                 "strings unless a function says otherwise. The "
                 "runtime-only `raw` module is not listed: normal "
                 "programs cannot import it.")
    lines.append("")
    lines.append("## Modules")
    lines.append("")
    for mod in order:
        count = sum(1 for k in sigs if k.startswith(mod + "."))
        lines.append(f"- [`{mod}`](#{mod}) — {count} functions")
    lines.append("")
    for mod in order:
        lines.append(f"## {mod}")
        lines.append("")
        if mod in MODULE_NOTES:
            lines.append(MODULE_NOTES[mod])
            lines.append("")
        lines.append(f"```born\nimport {mod}\n```")
        lines.append("")
        keys = sorted(k for k in sigs if k.startswith(mod + "."))
        for key in keys:
            lines.append(f"### `{signature_text(key, sigs[key])}`")
            lines.append("")
            lines.append(docs[key])
            lines.append("")
            lines.append("```born")
            lines.append(example_program(key, EXAMPLES[key]).rstrip("\n"))
            lines.append("```")
            lines.append("")
    return "\n".join(lines).rstrip("\n") + "\n"


def check_examples(sigs, born):
    failures = []
    with tempfile.TemporaryDirectory(prefix="born-stdlib-") as td:
        for key in sorted(sigs):
            path = os.path.join(td, "example.born")
            with open(path, "w", encoding="utf-8") as f:
                f.write(example_program(key, EXAMPLES[key]))
            r = subprocess.run([born, "check", path],
                               capture_output=True, text=True, timeout=60)
            if r.returncode != 0:
                failures.append(f"{key}: {r.stdout}{r.stderr}".strip())
    return failures


def main(argv):
    sigs, order, docs = load_tables()
    problems = check_coverage(sigs, docs)
    if problems:
        for p in problems:
            print("stdlib coverage:", p)
        return 1
    out_path = os.path.join(ROOT, "docs", "STDLIB.md")
    text = render(sigs, order, docs)
    if "--check" in argv:
        current = ""
        if os.path.exists(out_path):
            current = open(out_path, encoding="utf-8").read()
        if current != text:
            print("docs/STDLIB.md is stale; run: "
                  "python3 tools/gen_stdlib_ref.py")
            return 1
        print(f"docs/STDLIB.md current; {len(sigs)}/{len(sigs)} "
              "functions documented with examples")
    else:
        with open(out_path, "w", encoding="utf-8") as f:
            f.write(text)
        print(f"wrote docs/STDLIB.md; {len(sigs)}/{len(sigs)} "
              "functions documented with examples")
    if "--check-examples" in argv:
        born = "./born-born2"
        if "--born" in argv:
            born = argv[argv.index("--born") + 1]
        failures = check_examples(sigs, born)
        for failure in failures:
            print("example check failed:", failure)
        if failures:
            return 1
        print(f"all {len(sigs)} examples compile-check with {born}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
