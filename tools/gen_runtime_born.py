#!/usr/bin/env python3
"""Generate src-born/runtime-data.born from src/runtime_blobs.h.

The C++ compiler embeds the runtime as RtBlob tables (code/data byte
arrays plus chunk, symbol and relocation tables; see tools/gen_runtime.py
for how runtime-born/ becomes those tables). The Born-in-Born compiler needs
the same tables as Born data, so this script re-emits them as Born
globals. Byte and int tables are hex-encoded strings (decoded by
rtbLoad for the selected target only), not list literals: as list
literals they cost the Born compiler an AST node per byte/value and
an 8-byte data slot per byte in the compiler binary itself, which
pushed self-hosting past the 512 MiB heap when the runtime grew in
2.6.0. Name tables stay list str.

    python3 tools/gen_runtime_born.py

Deterministic: tables are emitted in header order (symbols are already
sorted by gen_runtime.py), numbers are decimal, line wrapping is fixed,
and no timestamps or paths are written. Running it twice on the same
runtime_blobs.h produces a byte-identical runtime-data.born.

Layout emitted per target (Linux / Windows), all prefixed `rtb`:
  rtb<Target>CodeHex / rtb<Target>DataHex    list str, hex bytes
  rtb<Target>ChunkNames                      list str, one name per chunk
                                             (first rt_* symbol in the
                                             chunk, else "chunk<index>")
  rtb<Target>ChunkSec/Off/Size/Align         hex int tables (below)
  rtb<Target>SymNames                        list str
  rtb<Target>SymSec/Off/Chunk                hex int tables, parallel
  rtb<Target>RelPatchSec/PatchOff/Kind/TargetSec/TargetOff/Addend/
             PatchChunk/TargetChunk          hex int tables, parallel
Hex int tables are list str of 8-hex-digit 32-bit two's-complement
values; rtbDecodeInts sign-extends them back to list int.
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
    for target in ("Linux", "Windows", "Wasm", "Android"):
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
        m = re.search(r"kRt%sSigs\[\] = \{(.*?)\};" % target, text, re.S)
        blob["sigs"] = [
            (name, params, ret)
            for name, params, ret in re.findall(
                r'\{"([^"]*)",\s*"([^"]*)",\s*"([^"]*)"\}', m.group(1))
            if name
        ] if m else []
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


def emit_hex_list(f, name, hexstr):
    """Emit a list str of 2000-char hex chunks."""
    f.write("var %s list str = [" % name)
    if not hexstr:
        f.write("]\n")
        return
    f.write("\n")
    chunks = [hexstr[i:i + 2000] for i in range(0, len(hexstr), 2000)]
    for i, chunk in enumerate(chunks):
        comma = "," if i + 1 < len(chunks) else ""
        f.write('  "%s"%s\n' % (chunk, comma))
    f.write("]\n")


def emit_bytes_hex(f, name, values):
    emit_hex_list(f, name + "Hex", bytes(values).hex())


def emit_ints_hex(f, name, values):
    for v in values:
        if not -2**31 <= v < 2**31:
            raise SystemExit("int table value out of 32-bit range: %d" % v)
    emit_hex_list(f, name + "Hex",
                  "".join("%08x" % (v & 0xFFFFFFFF) for v in values))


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
    ("SigNames", "list str"), ("SigParams", "list str"),
    ("SigRet", "list str"),
]


def emit_target(f, target, blob):
    p = "rtb" + target
    emit_bytes_hex(f, p + "Code", blob["code"])
    emit_bytes_hex(f, p + "Data", blob["data"])
    emit_str_list(f, p + "ChunkNames", chunk_names(blob))
    for idx, suffix in ((0, "ChunkSec"), (1, "ChunkOff"),
                        (2, "ChunkSize"), (3, "ChunkAlign")):
        emit_ints_hex(f, p + suffix, [c[idx] for c in blob["chunks"]])
    emit_str_list(f, p + "SymNames", [s[0] for s in blob["symbols"]])
    for idx, suffix in ((1, "SymSec"), (2, "SymOff"), (3, "SymChunk")):
        emit_ints_hex(f, p + suffix, [s[idx] for s in blob["symbols"]])
    rel_fields = [(0, "RelPatchSec"), (1, "RelPatchOff"), (2, "RelKind"),
                  (3, "RelTargetSec"), (4, "RelTargetOff"),
                  (6, "RelAddend"), (7, "RelPatchChunk"),
                  (8, "RelTargetChunk")]
    for idx, suffix in rel_fields:
        emit_ints_hex(f, p + suffix, [r[idx] for r in blob["relocs"]])
    emit_str_list(f, p + "RelImport", [r[5] for r in blob["relocs"]])
    emit_str_list(f, p + "SigNames", [s[0] for s in blob["sigs"]])
    emit_str_list(f, p + "SigParams", [s[1] for s in blob["sigs"]])
    emit_str_list(f, p + "SigRet", [s[2] for s in blob["sigs"]])


DECODER = """
// Hex decoding with the nibble conversion inlined: this runs on
// every compiler invocation that builds a program, over about
// 150 KB of code bytes plus the int tables, so per-nibble
// function calls were measurable (hundreds of ms).
fun rtbDecodeBytes(parts list str) list int
  var result list int = []
  for part in parts
    var n = len(part)
    var i = 0
    while i < n
      var hi = str.byte(part, i)
      var lo = str.byte(part, i + 1)
      if hi > 57
        hi -= 39
      end
      if lo > 57
        lo -= 39
      end
      push(result, (hi - 48) * 16 + lo - 48)
      i += 2
    end
  end
  ret result
end

fun rtbDecodeInts(parts list str) list int
  var result list int = []
  for part in parts
    var n = len(part)
    var i = 0
    while i < n
      var v = 0
      var k = 0
      while k < 8
        var c = str.byte(part, i + k)
        if c > 57
          c -= 39
        end
        v = v * 16 + c - 48
        k += 1
      end
      if v >= 2147483648
        v -= 4294967296
      end
      push(result, v)
      i += 8
    end
  end
  ret result
end
"""


def main():
    # wasm + android tables live in runtime_blobs2.h (split so
    # each header stays small enough to push through the GitHub
    # API); parse both files as one text.
    text = ""
    for name in ("runtime_blobs.h", "runtime_blobs2.h"):
        with open(os.path.join(ROOT, "src", name), "r") as fh:
            text += fh.read()
    targets = parse_header(text)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", newline="\n") as f:
        f.write("// Generated by tools/gen_runtime_born.py from\n")
        f.write("// src/runtime_blobs.h. Do not edit by hand.\n")
        f.write("// Regenerate: python3 tools/gen_runtime_born.py\n")
        f.write("//\n")
        f.write("// Runtime machine-code chunks plus chunk/symbol/reloc\n")
        f.write("// tables, one set per target. codegen.born calls\n")
        f.write("// rtbLoad(target) and then reads only the unified\n")
        f.write("// rtb* globals below. Byte/int tables are hex-encoded\n")
        f.write("// (see tools/gen_runtime_born.py for why) and decoded\n")
        f.write("// by rtbLoad for the selected target only. Reloc kinds:\n")
        f.write("// 0 REL32, 1 ADDR64, 2 ADDR32. Sections: 0 code,\n")
        f.write("// 1 data, 2 import.\n\n")
        f.write("import str\n\n")
        for target in ("Linux", "Windows", "Wasm", "Android"):
            emit_target(f, target, targets[target])
            f.write("\n")
        f.write("// Unified view of the selected target (rtbLoad sets these).\n")
        for suffix, typ in UNIFIED:
            f.write("var rtb%s %s = []\n" % (suffix, typ))
        f.write(DECODER)
        f.write("\nfun rtbLoad(target str)\n")
        for branch, target in (("if", "Windows"), ("else if", "Wasm"),
                               ("else if", "Android"), ("else", "Linux")):
            if branch == "else":
                f.write("  else\n")
            else:
                f.write("  %s target == \"%s\"\n"
                        % (branch, target.lower()))
            for suffix, typ in UNIFIED:
                if typ == "list str":
                    f.write("    rtb%s = rtb%s%s\n" % (suffix, target, suffix))
                elif suffix in ("Code", "Data"):
                    f.write("    rtb%s = rtbDecodeBytes(rtb%s%sHex)\n"
                            % (suffix, target, suffix))
                else:
                    f.write("    rtb%s = rtbDecodeInts(rtb%s%sHex)\n"
                            % (suffix, target, suffix))
        f.write("  end\n")
        f.write("end\n")
    for target in ("Linux", "Windows", "Wasm", "Android"):
        b = targets[target]
        print("%s: code=%d data=%d chunks=%d symbols=%d relocs=%d" %
              (target.lower(), len(b["code"]), len(b["data"]),
               len(b["chunks"]), len(b["symbols"]), len(b["relocs"])))
    print("wrote %s (%d bytes)" % (OUT, os.path.getsize(OUT)))


if __name__ == "__main__":
    sys.exit(main())
