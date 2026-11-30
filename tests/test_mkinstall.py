#!/usr/bin/env python3
"""tools/mkinstall.py and mkslots.py on synthetic images: the install image's layout, and what they refuse.

    python3 test_mkinstall.py                 unit tests
    python3 test_mkinstall.py --write OUT     also write a fake install.bin for test_install_image.c
"""
import struct
import sys
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import mkinstall  # noqa: E402
import oslayout as L  # noqa: E402


def loader(slot: int, version: int = 4, size: int = 3000) -> bytes:
    img = bytearray((i * 7 + slot) & 0xFF for i in range(size))
    struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, L.SLOT_BASES[slot] + 0x201)
    struct.pack_into("<II", img, L.LOADER_TAG_OFF, L.LOADER_TAG_MAGIC, version)
    return bytes(img)


def stage0(size: int = 1200) -> bytes:
    img = bytearray(size)
    struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, L.STAGE0_BASE + 0x19)
    return bytes(img)


def app(size: int = 9000) -> bytes:
    img = bytearray((i * 3) & 0xFF for i in range(size))
    struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, L.APP_BASE + 0x101)
    return bytes(img)


def fake() -> bytes:
    return mkinstall.build(stage0(), loader(0), loader(1), app())


class Layout(unittest.TestCase):
    def test_layout(self):
        out = fake()
        self.assertEqual(len(out), L.COMMIT_PAGE - L.STAGE0_BASE + 16)
        at = lambda addr, n: out[addr - L.STAGE0_BASE:addr - L.STAGE0_BASE + n]  # noqa: E731
        self.assertEqual(at(L.STAGE0_BASE, 1200), stage0())
        self.assertEqual(at(L.STAGE0_BASE + 1200, 8), b"\xff" * 8)
        for slot in (0, 1):
            base = L.SLOT_BASES[slot]
            self.assertEqual(at(base, 3000), loader(slot))
            self.assertEqual(at(base + 3000, 8), b"\xff" * 8)
            self.assertEqual(at(base + L.SLOT_HEADER_OFF, 20), L.slot_header(4, loader(slot)))
            self.assertEqual(at(base + L.SLOT_HEADER_OFF + 20, L.FLASH_PAGE - 20), b"\xff" * (L.FLASH_PAGE - 20))
        self.assertEqual(at(L.APP_BASE, 9000), app())
        self.assertEqual(at(L.COMMIT_PAGE, 16), L.commit_record(app()))
        self.assertEqual(at(L.SETTINGS_BASE, 2 * L.FLASH_PAGE), b"\xff" * (2 * L.FLASH_PAGE))  # settings: defaults

    def test_header_format(self):
        h = struct.unpack("<5I", L.slot_header(7, b"abc"))
        self.assertEqual(h[0], 0x4F534C53)
        self.assertEqual(h[1:4], (7, 3, zlib.crc32(b"abc")))
        self.assertEqual(h[4], ~(h[0] ^ h[1] ^ h[2] ^ h[3]) & 0xFFFFFFFF)

    def test_geometry(self):
        self.assertEqual(L.STAGE0_BASE, 0x0800C800)  # where Owon's bootloader jumps
        self.assertEqual(L.SLOT_BASES[0], L.STAGE0_BASE + L.STAGE0_SIZE)
        self.assertEqual(L.SLOT_BASES[1], L.SLOT_BASES[0] + L.SLOT_SIZE)
        self.assertEqual(L.APP_BASE, L.SLOT_BASES[1] + L.SLOT_SIZE)
        self.assertEqual(L.SLOT_HEADER_OFF + L.FLASH_PAGE, L.SLOT_SIZE)
        self.assertEqual(L.FLASH_END, 0x0807D000)  # the per-unit pages follow
        for a in (L.STAGE0_BASE, *L.SLOT_BASES, L.APP_BASE, L.SETTINGS_BASE, L.COMMIT_PAGE):
            self.assertEqual(a % L.FLASH_PAGE, 0)

    def test_refusals(self):
        bad = [
            (stage0(), loader(1), loader(0), app()),               # links swapped
            (stage0(), loader(0), loader(1, version=5), app()),    # versions differ
            (stage0(), loader(0, size=L.SLOT_IMAGE_MAX + 2), loader(1), app()),
            (b"\x00" * 100, loader(0), loader(1), app()),          # stage 0 without vectors
            (stage0(L.STAGE0_SIZE + 2), loader(0), loader(1), app()),
            (stage0(), loader(0), loader(1), app()[:7]),
            (stage0(), loader(0), loader(1), app(L.APP_MAX + 2)),
        ]
        for args in bad:
            with self.assertRaises(ValueError):
                mkinstall.build(*args)
        no_tag = bytearray(loader(0))
        no_tag[L.LOADER_TAG_OFF] ^= 1
        with self.assertRaises(ValueError):
            mkinstall.build(stage0(), bytes(no_tag), loader(1), app())
        main_as_loader = bytearray(app())
        with self.assertRaises(ValueError):
            mkinstall.build(stage0(), bytes(main_as_loader), loader(1), app())

    def test_sizes_at_the_limits(self):
        mkinstall.build(stage0(L.STAGE0_SIZE), loader(0, size=L.SLOT_IMAGE_MAX), loader(1, size=L.SLOT_IMAGE_MAX),
                        app(L.APP_MAX))


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write":
        Path(sys.argv[2]).write_bytes(fake())
        sys.exit(0)
    unittest.main()
