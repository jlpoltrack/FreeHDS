#!/usr/bin/env python3
"""Checks the migration image build/migrate.bin (M3) before it is offered to a layout V2 loader (docs/install-recovery.md
section 8): a main image linked at APP_BASE, small enough for the V2 loader (V2_APP_MAX), carrying the M3 marker, the V3
loader (loader_a.bin) and the new stage 0 page. Prints what it found; exit 1 when something is wrong.

    tools/mkmigrate.py migrate.bin stage0.bin loader_a.bin      (run by the build)
"""
import sys
import zlib
from pathlib import Path

import oslayout as L

MARKER = b"FreeHDS M3: layout V2 to V3"  # src/migrate/migrate.h MIGRATE_MARKER; tools/oscupdate.py looks for it


def check(m: bytes, stage0: bytes, loader_a: bytes) -> list[str]:
    bad = []
    if not 8 <= len(m) <= L.V2_APP_MAX or not L.vectors_ok(m, L.APP_BASE):
        bad.append(f"not an image a V2 loader takes: {len(m)} bytes of {L.V2_APP_MAX}, linked at {L.APP_BASE:#x}")
    if MARKER not in m:
        bad.append("does not carry the M3 marker")
    if loader_a not in m:
        bad.append("does not carry loader_a.bin (the V3 loader blob)")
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
    print(f"migrate.bin: {len(m)} of {L.V2_APP_MAX} bytes (V2's main image room), ends {L.APP_BASE + len(m):#x}, "
          f"CRC-32 {zlib.crc32(m):08X}; loader V{L.loader_tag(la)}, stage 0 V{L.stage0_tag(s0)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
