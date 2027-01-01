#!/usr/bin/env python3
"""Verify src/runtime_blobs.h is current with runtime-born/.

Regenerates the runtime blobs (tools/gen_runtime.py, needs a Born
compiler with emit-runtime; --born is passed through if given)
and compares with the checked-in header. Exits 0 when identical,
1 when the header is stale (the original file is restored either
way, so this check never leaves the tree modified).

Usage: python3 tools/check_runtime.py
"""
import hashlib
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "src" / "runtime_blobs.h"


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> int:
    before = HEADER.read_bytes()
    result = subprocess.run(
        [sys.executable, str(ROOT / "tools" / "gen_runtime.py")]
        + sys.argv[1:],
        capture_output=True, text=True)
    if result.returncode != 0:
        HEADER.write_bytes(before)
        print("gen_runtime.py failed:")
        print(result.stdout)
        print(result.stderr)
        return 1
    after = HEADER.read_bytes()
    if digest(before) == digest(after):
        print("runtime_blobs.h is current with runtime-born/")
        return 0
    HEADER.write_bytes(before)
    print("runtime_blobs.h is STALE: runtime-born/ changed without "
          "regenerating. Run: python3 tools/gen_runtime.py")
    return 1


if __name__ == "__main__":
    sys.exit(main())
