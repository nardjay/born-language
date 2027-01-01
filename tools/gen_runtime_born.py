#!/usr/bin/env python3
"""Generate src-born/runtime-data.born from src/runtime_blobs.h.

The C++ compiler embeds the runtime as RtBlob tables (code/data byte
arrays plus chunk, symbol and relocation tables; see tools/gen_runtime.py
for how runtime-born/ becomes those tables). The Born-in-Born compiler needs
the same tables as Born data, so this script re-emits them as Born
global lists:

    python3 tools/gen_runtime_born.py

Deterministic: tables are emitted in header order (symbols are already
sorted by gen_runtime.py), numbers are decimal, line wrapping is fixed,
and no timestamps or paths are written. Running it twice on the same
runtime_blobs.h produces a byte-identical runtime-data.born.

Layout emitted per target (Linux / Windows), all prefixed `rtb`:
  rtb<Target>Code / rtb<Target>Data          list int, the raw bytes
  rtb<Target>ChunkNames                      list str, one name per chunk
                                             (first rt_* symbol in the
                                             chunk, else "chunk<index>")
  rtb<Target>ChunkSec/Off/Size/Align         list int, parallel to names
  rtb<Target>SymNames                        list str
  rtb<Target>SymSec/Off/Chunk                list int, parallel
  rtb<Target>RelPatchSec/PatchOff/Kind/TargetSec/TargetOff/Addend/
             PatchChunk/TargetChunk          list int, parallel
  rtb<Target>RelImport                       list str, parallel ("" if none)

Relocation kinds: 0 = REL32, 1 = ADDR64, 2 = ADDR32.
Sections: 0 = code, 1 = data, 2 = import (target only).

Plus unified globals (rtbCode, rtbData, rtbChunkSec, ...) and
rtbLoad(target), which points the unified globals at one target's
tables so codegen.born reads a single set of names.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src", "runtime_blobs.h")
OUT = os.path.join(ROOT, "src-born", "runtime-data.born")

PER_LINE = 20  # byte values per source line, matching gen_runtime.py


def parse_header(text):
    """Return {target: dict(code, data, chunks, symbols, relocs)}."""
    targets = {}
    for target in ("Linux", "Windows"):
        blob = {}
        for field, label in (("code", "Code"), ("data", "Data")):
            m = re.search(
                r"kRt%s%s\[\] = \{(.*?)\};" % (target, label), text, re.S)
            if not m:
                raise SystemExit("missing kRt%s%s in %s" % (target, label, SRC))
            blob[field] = [int(x) for x in re.findall(r"\d+", m.group(1))]
            for b in blob[field]:
                if not 0 <= b <= 255:
                    raise SystemExit("byte out of range: %d" % b)
        m = re.search(r"kRt%sChunks\[\] = \{(.*?)\};" % target, text, re.S)
        blob["chunks"] = [
            tuple(int(x) for x in row.split(","))
            for row in re.findall(r"\{([^{}]+)\}", m.group(1))
        ]
        m = re.search(r"kRt%sSymbols\[\] = \{(.*?)\};" % target, text, re.S)
        blob["symbols"] = [
            (name, int(sec), int(off), int(chunk))
            for name, sec, off, chunk in re.findall(
                r'\{"([^"]+)",\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\}', m.group(1))
        ]
        m = re.search(r"kRt%sRelocs\[\] = \{(.*?)\};" % target, text, re.S)
        blob["relocs"] = [
            (int(a), int(b), int(c), int(d), int(e), imp, int(f), int(g), int(h))
            for a, b, c, d, e, imp, f, g, h in re.findall(
                r'\{(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),'
                r'\s*"([^"]*)",\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\}', m.group(1))
        ]
        # Sanity: chunk/symbol/reloc indices must stay inside the tables,
        # so a changed header format fails here instead of in codegen.
        for sec, off, size, _align in blob["chunks"]:
            buf = blob["code"] if sec == 0 else blob["data"]
            if sec not in (0, 1) or off < 0 or off + size > len(buf):
                raise SystemExit("%s: bad chunk {%d, %d, %d}" %
                                 (target, sec, off, size))
        for name, sec, off, chunk in blob["symbols"]:
            if not 0 <= chunk < len(blob["chunks"]):
                raise SystemExit("%s: symbol %s chunk out of range" %
                                 (target, name))
        for rel in blob["relocs"]:
            if not 0 <= rel[7] < len(blob["chunks"]):
                raise SystemExit("%s: reloc patch chunk out of range" % target)
            if rel[3] != 2 and not 0 <= rel[8] < len(blob["chunks"]):
                raise SystemExit("%s: reloc target chunk out of range" % target)
        targets[target] = blob
    return targets


def chunk_names(blob):
    """One deterministic name per chunk: first rt_* symbol defined in it
    (symbols are sorted, so this is stable), else "chunk<index>"."""
    names = [""] * len(blob["chunks"])
    for name, _sec, _off, chunk in blob["symbols"]:
        if names[chunk] == "":
            names[chunk] = name
    for i in range(len(names)):
        if names[i] == "":
            names[i] = "chunk%d" % i
    return names


def emit_int_list(f, name, values, per_line=PER_LINE):
    f.write("var %s list int = [" % name)
    if not values:
        f.write("]\n")
        return
    f.write("\n")
    for i in range(0, len(values), per_line):
        row = values[i:i + per_line]
        comma = "," if i + per_line < len(values) else ""
        f.write("  " + ", ".join(str(v) for v in row) + comma + "\n")
    f.write("]\n")


def emit_str_list(f, name, values, per_line=4):
    for v in values:
        if not re.fullmatch(r"[A-Za-z0-9_.\-!]*", v):
            raise SystemExit("string needs escaping, refusing: %r" % v)
    f.write("var %s list str = [" % name)
    if not values:
        f.write("]\n")
        return
    f.write("\n")
    for i in range(0, len(values), per_line):
        row = values[i:i + per_line]
        comma = "," if i + per_line < len(values) else ""
        f.write("  " + ", ".join('"%s"' % v for v in row) + comma + "\n")
    f.write("]\n")


# Unified global suffixes, in emission order. Each maps to the per-target
# list of the same suffix.
UNIFIED = [
    ("Code", "list int"), ("Data", "list int"),
    ("ChunkNames", "list str"),
    ("ChunkSec", "list int"), ("ChunkOff", "list int"),
    ("ChunkSize", "list int"), ("ChunkAlign", "list int"),
    ("SymNames", "list str"),
    ("SymSec", "list int"), ("SymOff", "list int"), ("SymChunk", "list int"),
    ("RelPatchSec", "list int"), ("RelPatchOff", "list int"),
    ("RelKind", "list int"), ("RelTargetSec", "list int"),
    ("RelTargetOff", "list int"), ("RelImport", "list str"),
    ("RelAddend", "list int"), ("RelPatchChunk", "list int"),
    ("RelTargetChunk", "list int"),
]


def emit_target(f, target, blob):
    p = "rtb" + target
    emit_int_list(f, p + "Code", blob["code"])
    emit_int_list(f, p + "Data", blob["data"])
    emit_str_list(f, p + "ChunkNames", chunk_names(blob))
    for idx, suffix in ((0, "ChunkSec"), (1, "ChunkOff"),
                        (2, "ChunkSize"), (3, "ChunkAlign")):
        emit_int_list(f, p + suffix, [c[idx] for c in blob["chunks"]])
    emit_str_list(f, p + "SymNames", [s[0] for s in blob["symbols"]])
    for idx, suffix in ((1, "SymSec"), (2, "SymOff"), (3, "SymChunk")):
        emit_int_list(f, p + suffix, [s[idx] for s in blob["symbols"]])
    rel_fields = [(0, "RelPatchSec"), (1, "RelPatchOff"), (2, "RelKind"),
                  (3, "RelTargetSec"), (4, "RelTargetOff"),
                  (6, "RelAddend"), (7, "RelPatchChunk"),
                  (8, "RelTargetChunk")]
    for idx, suffix in rel_fields:
        emit_int_list(f, p + suffix, [r[idx] for r in blob["relocs"]])
    emit_str_list(f, p + "RelImport", [r[5] for r in blob["relocs"]])


def main():
    with open(SRC, "r") as fh:
        targets = parse_header(fh.read())
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", newline="\n") as f:
        f.write("// Generated by tools/gen_runtime_born.py from\n")
        f.write("// src/runtime_blobs.h. Do not edit by hand.\n")
        f.write("// Regenerate: python3 tools/gen_runtime_born.py\n")
        f.write("//\n")
        f.write("// Runtime machine-code chunks plus chunk/symbol/reloc\n")
        f.write("// tables, one set per target. codegen.born calls\n")
        f.write("// rtbLoad(target) and then reads only the unified\n")
        f.write("// rtb* globals below. Reloc kinds: 0 REL32, 1 ADDR64,\n")
        f.write("// 2 ADDR32. Sections: 0 code, 1 data, 2 import.\n\n")
        for target in ("Linux", "Windows"):
            emit_target(f, target, targets[target])
            f.write("\n")
        f.write("// Unified view of the selected target (rtbLoad sets these).\n")
        for suffix, typ in UNIFIED:
            f.write("var rtb%s %s = []\n" % (suffix, typ))
        f.write("\nfun rtbLoad(target str)\n")
        f.write("  if target == \"windows\"\n")
        for suffix, _typ in UNIFIED:
            f.write("    rtb%s = rtbWindows%s\n" % (suffix, suffix))
        f.write("  else\n")
        for suffix, _typ in UNIFIED:
            f.write("    rtb%s = rtbLinux%s\n" % (suffix, suffix))
        f.write("  end\n")
        f.write("end\n")
    for target in ("Linux", "Windows"):
        b = targets[target]
        print("%s: code=%d data=%d chunks=%d symbols=%d relocs=%d" %
              (target.lower(), len(b["code"]), len(b["data"]),
               len(b["chunks"]), len(b["symbols"]), len(b["relocs"])))
    print("wrote %s (%d bytes)" % (OUT, os.path.getsize(OUT)))


if __name__ == "__main__":
    sys.exit(main())
