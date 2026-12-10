#!/usr/bin/env python3
"""Writes a stage0_blobs.c for the host tests through the real tools/mkstage0.py: a fake new stage 0 (tagged
STAGE0_VERSION at its page offset, code below it with a few runs of FF) and two fake V2 ones (tagged 2), as the build
embeds the real ones.

    make_fake_stage0.py OUT.c
"""
import struct
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent / "tools"
sys.path.insert(0, str(TOOLS))
import mkstage0  # noqa: E402
import oslayout as L  # noqa: E402


def code(seed: int, n: int = 0x500) -> bytearray:
    return bytearray((i * seed + (i >> 3)) & 0xFF for i in range(n))


def tagged(img: bytearray, version: int) -> bytes:
    img += b"\xff" * (L.STAGE0_TAG_OFF - len(img))
    img += struct.pack("<II", L.STAGE0_TAG_MAGIC, version)
    return bytes(img)


def new_stage0() -> bytes:
    img = code(13)
    img[0x100:0x140] = b"\xff" * 0x40  # runs of FF inside the code: not programmed
    img[0x300:0x302] = b"\xff\xff"
    struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, L.STAGE0_BASE + 0x41)
    return tagged(img, L.STAGE0_VERSION)


def old_stage0(seed: int, entry: int) -> bytes:
    img = code(seed)
    struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, L.STAGE0_BASE + entry)
    return tagged(img, L.V2_STAGE0_VERSION)


if __name__ == "__main__":
    Path(sys.argv[1]).write_text(
        mkstage0.build(new_stage0(), {"fake_a.bin": old_stage0(7, 0x19), "fake_b.bin": old_stage0(11, 0x21)}))
