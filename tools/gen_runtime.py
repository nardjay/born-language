#!/usr/bin/env python3
"""Compile src/runtime.c to machine-code blobs and embed them as a C++ header.

The Born compiler places the runtime machine code into each output
executable and patches the relocations recorded here. Regenerate after
changing runtime.c:

    python3 tools/gen_runtime.py

Requires clang (any recent version) on PATH. The generated header is
checked in, so building the compiler itself does not require clang.
"""
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src", "runtime.c")
OUT = os.path.join(ROOT, "src", "runtime_blobs.h")
TMP = os.path.join(ROOT, "tools", ".rt-tmp")
os.makedirs(TMP, exist_ok=True)

# Relocation kinds understood by the compiler.
REL32, ADDR64, ADDR32 = 0, 1, 2
# Target sections: 0 = code, 1 = data, 2 = import (Windows IAT slot).


def align(n, a):
    return (n + a - 1) // a * a


class Blob:
    def __init__(self):
        self.code = bytearray()
        self.data = bytearray()
        self.symbols = {}   # name -> (section, offset, chunk)
        self.relocs = []    # (patch_section, patch_offset, kind, target_section, target_offset, import_name, addend, patch_chunk, target_chunk)
        self.chunks = []    # (section, offset, size, alignment); one per
                            # function/data section so the compiler can
                            # include only reachable runtime parts

    def place_section(self, name, content, size, alignment):
        """Returns (section_id, base_offset, chunk_index)."""
        is_code = name == ".text" or name.startswith(".text.")
        buf = self.code if is_code else self.data
        base = align(len(buf), max(alignment, 16))
        buf.extend((b"\x90" if is_code else b"\x00") * (base - len(buf)))
        buf.extend(content)
        if len(buf) < base + size:
            buf.extend(b"\x00" * (base + size - len(buf)))
        chunk = len(self.chunks)
        self.chunks.append((0 if is_code else 1, base, size, alignment))
        return (0 if is_code else 1), base, chunk


def parse_elf(path):
    raw = open(path, "rb").read()
    assert raw[:4] == b"\x7fELF" and raw[4] == 2 and raw[5] == 1
    (shoff,) = struct.unpack_from("<Q", raw, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", raw, 0x3A)
    sections = []
    for i in range(shnum):
        off = shoff + i * shentsize
        name, typ, flags, addr, offset, size, link, info, addralign, entsize = \
            struct.unpack_from("<IIQQQQIIQQ", raw, off)
        sections.append(dict(name_off=name, type=typ, flags=flags, offset=offset,
                             size=size, link=link, info=info,
                             align=addralign, entsize=entsize))
    strtab = sections[shstrndx]
    def sec_name(s):
        start = strtab["offset"] + s["name_off"]
        end = raw.index(b"\x00", start)
        return raw[start:end].decode()
    for s in sections:
        s["name"] = sec_name(s)

    blob = Blob()
    placed = {}  # section index -> (section_id, base)
    for i, s in enumerate(sections):
        if s["flags"] & 0x2 and s["type"] in (1, 8):  # SHF_ALLOC, PROGBITS/NOBITS
            content = b"" if s["type"] == 8 else raw[s["offset"]:s["offset"] + s["size"]]
            placed[i] = blob.place_section(s["name"], content, s["size"], s["align"] or 1)

    # Symbols.
    symtab = next(s for s in sections if s["type"] == 2)
    linked_str = sections[symtab["link"]]
    def sym_name(off):
        start = linked_str["offset"] + off
        end = raw.index(b"\x00", start)
        return raw[start:end].decode()
    symbols = []
    count = symtab["size"] // symtab["entsize"]
    for i in range(count):
        off = symtab["offset"] + i * symtab["entsize"]
        name_off, info, other, shndx, value, size = struct.unpack_from("<IBBHQQ", raw, off)
        name = sym_name(name_off) if name_off else ""
        symbols.append((name, shndx, value))
        if name and shndx in placed:
            sec, base, chunk = placed[shndx]
            blob.symbols[name] = (sec, base + value, chunk)

    # Relocations.
    for s in sections:
        if s["type"] != 4:  # RELA
            continue
        target_sec = s["info"]
        if target_sec not in placed:
            continue
        patch_sec, patch_base, patch_chunk = placed[target_sec]
        count = s["size"] // s["entsize"]
        for i in range(count):
            off = s["offset"] + i * s["entsize"]
            r_offset, r_info, r_addend = struct.unpack_from("<QQq", raw, off)
            r_sym = r_info >> 32
            r_type = r_info & 0xFFFFFFFF
            name, shndx, value = symbols[r_sym]
            if shndx == 0 and name:
                # Undefined symbol: a dynamic import (Linux OpenSSL).
                # Only direct calls (PLT32/PC32) are supported; the
                # compiler emits a PLT stub and a GOT slot for it.
                if r_type not in (2, 4):
                    raise SystemExit(
                        f"unsupported import relocation type {r_type} for {name!r}")
                blob.relocs.append((patch_sec, patch_base + r_offset, REL32,
                                    2, 0, name, r_addend, patch_chunk, -1))
                continue
            if shndx not in placed:
                raise SystemExit(f"relocation to unplaced symbol {name!r}")
            tsec, tbase, tchunk = placed[shndx]
            target_off = tbase + value
            if r_type in (2, 4):      # PC32, PLT32: S + A - P
                kind, addend = REL32, r_addend
            elif r_type == 1:         # 64: S + A
                kind, addend = ADDR64, r_addend
            elif r_type in (10, 11):  # 32, 32S: S + A
                kind, addend = ADDR32, r_addend
            else:
                raise SystemExit(f"unsupported ELF relocation type {r_type}")
            blob.relocs.append((patch_sec, patch_base + r_offset, kind,
                                tsec, target_off, "", addend,
                                patch_chunk, tchunk))
    return blob


def parse_coff(path):
    raw = open(path, "rb").read()
    machine, nsections, _, symptr, nsyms, opthdr, _ = struct.unpack_from("<HHIIIHH", raw, 0)
    assert machine == 0x8664
    sec_off = 20 + opthdr
    sections = []
    for i in range(nsections):
        off = sec_off + i * 40
        name = raw[off:off + 8].split(b"\x00")[0].decode()
        vsize, vaddr, rawsize, rawptr, relptr, _, nrel, _, chars = \
            struct.unpack_from("<IIIIIIHHI", raw, off + 8)
        align_bits = (chars >> 20) & 0xF
        alignment = 1 << (align_bits - 1) if align_bits else 1
        sections.append(dict(name=name, size=max(vsize, rawsize), rawsize=rawsize,
                             rawptr=rawptr, relptr=relptr, nrel=nrel,
                             chars=chars, align=alignment))

    # Symbol table (with string table after it).
    strtab_off = symptr + nsyms * 18
    def sym_name(entry):
        if entry[0:4] == b"\x00\x00\x00\x00":
            (off,) = struct.unpack_from("<I", entry, 4)
            start = strtab_off + off
            end = raw.index(b"\x00", start)
            return raw[start:end].decode()
        return entry[0:8].split(b"\x00")[0].decode()
    symbols = []
    i = 0
    while i < nsyms:
        off = symptr + i * 18
        entry = raw[off:off + 18]
        name = sym_name(entry)
        value, secnum, typ, sclass, naux = struct.unpack_from("<IhHBB", entry, 8)
        symbols.append((name, secnum, value))
        for _ in range(naux):
            symbols.append(("", 0, 0))
        i += 1 + naux

    blob = Blob()
    placed = {}
    for idx, s in enumerate(sections):
        if s["name"] in (".debug$S", ".llvm_addrsig") or s["name"].startswith(".debug"):
            continue
        if not (s["chars"] & 0x40000000 or s["chars"] & 0x80000000 or s["chars"] & 0x20):
            continue
        content = raw[s["rawptr"]:s["rawptr"] + s["rawsize"]] if s["rawptr"] else b""
        sec_name = ".text" if s["name"].startswith(".text") else s["name"]
        placed[idx + 1] = blob.place_section(sec_name, content, s["size"], s["align"])

    for name, secnum, value in symbols:
        if name and secnum in placed:
            sec, base, chunk = placed[secnum]
            if name not in blob.symbols:
                blob.symbols[name] = (sec, base + value, chunk)

    for idx, s in enumerate(sections):
        secnum = idx + 1
        if secnum not in placed or s["nrel"] == 0:
            continue
        patch_sec, patch_base, patch_chunk = placed[secnum]
        content = blob.code if patch_sec == 0 else blob.data
        for r in range(s["nrel"]):
            off = s["relptr"] + r * 10
            r_offset, r_sym, r_type = struct.unpack_from("<IIH", raw, off)
            name, ssec, value = symbols[r_sym]
            patch_off = patch_base + r_offset
            if name.startswith("__imp_"):
                # Import address table slot for a Windows API function.
                stored = struct.unpack_from("<i", content, patch_off)[0]
                if r_type != 0x04:
                    raise SystemExit(f"unsupported import relocation type {r_type}")
                blob.relocs.append((patch_sec, patch_off, REL32, 2, 0,
                                    name[6:], stored - 4, patch_chunk, -1))
                continue
            if ssec not in placed:
                raise SystemExit(f"relocation to unplaced symbol {name!r}")
            tsec, tbase, tchunk = placed[ssec]
            target_off = tbase + value
            if r_type == 0x04:        # REL32: S + stored - (P + 4)
                stored = struct.unpack_from("<i", content, patch_off)[0]
                blob.relocs.append((patch_sec, patch_off, REL32, tsec,
                                    target_off, "", stored - 4,
                                    patch_chunk, tchunk))
            elif r_type == 0x01:      # ADDR64: S + stored
                stored = struct.unpack_from("<q", content, patch_off)[0]
                blob.relocs.append((patch_sec, patch_off, ADDR64, tsec,
                                    target_off, "", stored,
                                    patch_chunk, tchunk))
            elif r_type == 0x03:      # ADDR32NB: RVA
                stored = struct.unpack_from("<i", content, patch_off)[0]
                blob.relocs.append((patch_sec, patch_off, ADDR32, tsec,
                                    target_off, "", stored,
                                    patch_chunk, tchunk))
            else:
                raise SystemExit(f"unsupported COFF relocation type {r_type}")
    return blob


def emit_blob(f, name, blob):
    def byte_array(label, data):
        f.write(f"static const unsigned char {label}[] = {{\n")
        for i in range(0, len(data), 20):
            f.write("  " + ",".join(str(b) for b in data[i:i + 20]) + ",\n")
        f.write("};\n")
    byte_array(f"k{name}Code", blob.code)
    byte_array(f"k{name}Data", blob.data)
    f.write(f"static const RtChunk k{name}Chunks[] = {{\n")
    for sec, off, size, alignment in blob.chunks:
        f.write(f"  {{{sec}, {off}, {size}, {alignment}}},\n")
    f.write("};\n")
    f.write(f"static const RtSymbol k{name}Symbols[] = {{\n")
    for sym, (sec, off, chunk) in sorted(blob.symbols.items()):
        if sym.startswith("rt_"):
            f.write(f'  {{"{sym}", {sec}, {off}, {chunk}}},\n')
    f.write("};\n")
    f.write(f"static const RtReloc k{name}Relocs[] = {{\n")
    for patch_sec, patch_off, kind, tsec, toff, imp, addend, pchunk, tchunk in blob.relocs:
        f.write(f'  {{{patch_sec}, {patch_off}, {kind}, {tsec}, {toff}, "{imp}", {addend}, {pchunk}, {tchunk}}},\n')
    f.write("};\n")
    f.write(f"static const RtBlob k{name}Blob = {{k{name}Code, sizeof(k{name}Code), "
            f"k{name}Data, sizeof(k{name}Data), k{name}Symbols, "
            f"sizeof(k{name}Symbols) / sizeof(RtSymbol), k{name}Relocs, "
            f"sizeof(k{name}Relocs) / sizeof(RtReloc), k{name}Chunks, "
            f"sizeof(k{name}Chunks) / sizeof(RtChunk)}};\n\n")


def main():
    linux_obj = os.path.join(TMP, "runtime_linux.o")
    win_obj = os.path.join(TMP, "runtime_win.o")
    subprocess.run(["clang", "-O2", "-ffreestanding", "-nostdlib",
                    "-fno-stack-protector", "-fPIC", "-mcmodel=small",
                    "-ffunction-sections", "-fdata-sections",
                    "-c", SRC, "-o", linux_obj], check=True)
    subprocess.run(["clang", "-O2", "-ffreestanding", "-nostdlib",
                    "-fno-stack-protector", "--target=x86_64-windows-msvc",
                    "-ffunction-sections", "-fdata-sections",
                    "-c", SRC, "-o", win_obj], check=True)
    linux = parse_elf(linux_obj)
    win = parse_coff(win_obj)
    with open(OUT, "w") as f:
        f.write("// Generated by tools/gen_runtime.py from src/runtime.c.\n")
        f.write("// Do not edit by hand. Regenerate: python3 tools/gen_runtime.py\n")
        f.write("#pragma once\n#include <cstddef>\n#include <cstdint>\n\n")
        f.write("struct RtChunk { int section; uint32_t offset; uint32_t size;\n")
        f.write("                 uint32_t alignment; };\n")
        f.write("struct RtSymbol { const char* name; int section; uint32_t offset;\n")
        f.write("                  int chunk; };\n")
        f.write("struct RtReloc { int patchSection; uint32_t patchOffset; int kind;\n")
        f.write("                 int targetSection; uint32_t targetOffset;\n")
        f.write("                 const char* importName; int64_t addend;\n")
        f.write("                 int patchChunk; int targetChunk; };\n")
        f.write("struct RtBlob {\n  const unsigned char* code; size_t codeLen;\n")
        f.write("  const unsigned char* data; size_t dataLen;\n")
        f.write("  const RtSymbol* symbols; size_t symbolCount;\n")
        f.write("  const RtReloc* relocs; size_t relocCount;\n")
        f.write("  const RtChunk* chunks; size_t chunkCount;\n};\n\n")
        emit_blob(f, "RtLinux", linux)
        emit_blob(f, "RtWindows", win)
    print(f"linux: code={len(linux.code)} data={len(linux.data)} "
          f"symbols={len(linux.symbols)} relocs={len(linux.relocs)}")
    print(f"windows: code={len(win.code)} data={len(win.data)} "
          f"symbols={len(win.symbols)} relocs={len(win.relocs)}")
    print(f"wrote {OUT} ({os.path.getsize(OUT)} bytes)")


if __name__ == "__main__":
    main()
