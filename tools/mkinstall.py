#!/usr/bin/env python3
"""Builds build/install.bin for the first install (and any loader-layout change) over SWD, from stage0.bin,
loader_a.bin, loader_b.bin and app.bin: stage 0 padded with FF to slot A, both loader slots with their headers
(same version, so A boots), the main image, FF up to the commit page (the settings pages too: a first install
starts from defaults), and the commit record, so the loader starts the image at once (src/layout.h). Written
with Tools-Bench `mcuflash.py write-app build/install.bin`.

    tools/mkinstall.py stage0.bin loader_a.bin loader_b.bin app.bin install.bin      (run by the build)
"""
import sys
from pathlib import Path

import oslayout as L


def build(stage0: bytes, loader_a: bytes, loader_b: bytes, app: bytes) -> bytes:
    if not 8 <= len(stage0) <= L.STAGE0_SIZE or not L.vectors_ok(stage0, L.STAGE0_BASE):
        raise ValueError(f"stage 0: {len(stage0)} bytes, not linked at {L.STAGE0_BASE:#x} or too big")
    if not 8 <= len(app) <= L.APP_MAX or not L.vectors_ok(app, L.APP_BASE):
        raise ValueError(f"main image: {len(app)} bytes (of {L.APP_MAX}), or not linked at {L.APP_BASE:#x}")
    a, b = L.slot_page(loader_a, 0), L.slot_page(loader_b, 1)
    if L.loader_tag(loader_a) != L.loader_tag(loader_b):
        raise ValueError("the two loader links have different versions")
    out = stage0 + b"\xff" * (L.STAGE0_SIZE - len(stage0)) + a + b + app
    out += b"\xff" * (L.COMMIT_PAGE - L.APP_BASE - len(app)) + L.commit_record(app)
    assert len(out) == L.COMMIT_PAGE - L.STAGE0_BASE + 16
    return out


def main() -> int:
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    stage0, a, b, app = (Path(p).read_bytes() for p in sys.argv[1:5])
    try:
        out = build(stage0, a, b, app)
    except ValueError as e:
        sys.exit(f"mkinstall: {e}")
    Path(sys.argv[5]).write_bytes(out)
    print(f"install.bin: stage 0 {len(stage0)} of {L.STAGE0_SIZE}, loaders {len(a)} and {len(b)} of "
          f"{L.SLOT_IMAGE_MAX} (version {L.loader_tag(a)}), app {len(app)} of {L.APP_MAX} bytes, committed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
