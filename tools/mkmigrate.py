#!/usr/bin/env python3
"""Checks the migration image build/migrate.bin before it is offered to an old loader (docs/install-recovery.md
section 7): linked at the V1 main image address, small enough for the V1 loader and to end below the V2 loader slot A,
carrying the V2 loader (loader_a.bin) and the new stage 0 page. Prints what it found; exit 1 when something is wrong.

    tools/mkmigrate.py migrate.bin stage0.bin loader_a.bin      (run by the build)
"""
import sys
import zlib
from pathlib import Path

import oslayout as L


def check(m: bytes, stage0: bytes, loader_a: bytes) -> list[str]:
    bad = []
    if not 8 <= len(m) <= L.V1_APP_MAX or not L.vectors_ok(m, L.V1_APP_BASE):
        bad.append(f"not an image an old loader takes: {len(m)} bytes of {L.V1_APP_MAX}, linked at {L.V1_APP_BASE:#x}")
    if L.V1_APP_BASE + len(m) > L.SLOT_A_BASE:
        bad.append(f"ends at {L.V1_APP_BASE + len(m):#x}, past loader slot A' at {L.SLOT_A_BASE:#x}")
    if loader_a not in m:
        bad.append("does not carry loader_a.bin (the V2 loader blob)")
    if stage0 + b"\xff" * (L.STAGE0_SIZE - len(stage0)) not in m:
        bad.append("does not carry the new stage 0 page")
    return bad


def main() -> int:
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    m, s0, la = (Path(p).read_bytes() for p in sys.argv[1:4])
    bad = check(m, s0, la)
    if bad:
        sys.exit("mkmigrate: " + "; ".join(bad))
    print(f"migrate.bin: {len(m)} bytes at {L.V1_APP_BASE:#x}, ends {L.V1_APP_BASE + len(m):#x} "
          f"({L.SLOT_A_BASE - L.V1_APP_BASE - len(m)} below A'), CRC-32 {zlib.crc32(m):08X}; loader V{L.loader_tag(la)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
