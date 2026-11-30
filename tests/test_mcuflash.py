"""Offline tests: mcuflash's check of what write-app may flash, on synthetic images in OpenScopemeter's layout
(stage 0, loader slots A and B with headers, main image, commit record). Nothing touches a probe."""
import struct
import sys
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools" / "re"))
import mcuflash as M  # noqa: E402

RAM_TOP = 0x2000FFF0


def vec(size: int, base: int, entry: int, fill: int = 7) -> bytearray:
    img = bytearray((i * fill) & 0xFF for i in range(size))
    struct.pack_into("<II", img, 0, RAM_TOP, base + entry)
    return img


def loader(slot: int, version: int = 4, size: int = 3000) -> bytes:
    base = (M.SLOT_A_BASE, M.SLOT_B_BASE)[slot]
    img = vec(size, base, 0x41)
    struct.pack_into("<II", img, M.LOADER_TAG_OFF, M.LOADER_TAG_MAGIC, version)
    return bytes(img)


def slot(img: bytes, version: int = 4) -> bytes:
    crc, n = zlib.crc32(img), len(img)
    hdr = struct.pack("<5I", M.SLOT_MAGIC, version, n, crc, ~(M.SLOT_MAGIC ^ version ^ n ^ crc) & 0xFFFFFFFF)
    out = img + b"\xff" * (M.SLOT_HEADER_OFF - n) + hdr
    return out + b"\xff" * (M.SLOT_SIZE - len(out))


def install(slot_a: bytes | None = None, slot_b: bytes | None = None, app_len: int = 9000) -> bytearray:
    stage0 = bytes(vec(1200, M.STAGE0_BASE, 0x19))
    app = bytes(vec(app_len, M.APP_BASE, 0x101, 3))
    a = slot_a if slot_a is not None else slot(loader(0))
    b = slot_b if slot_b is not None else slot(loader(1))
    commit = struct.pack("<4I", M.COMMIT_MAGIC, len(app), zlib.crc32(app),
                         ~(M.COMMIT_MAGIC ^ len(app) ^ zlib.crc32(app)) & 0xFFFFFFFF)
    out = stage0 + b"\xff" * (M.STAGE0_SIZE - len(stage0)) + a + b + app
    return bytearray(out + b"\xff" * (M.COMMIT_PAGE - M.APP_BASE - len(app)) + commit)


class CheckInstall(unittest.TestCase):
    def test_complete_image(self):
        self.assertEqual(M.check_install(bytes(install())), [])

    def test_a_bad_slot_is_reported_and_two_are_fatal(self):
        bad = bytearray(slot(loader(1)))
        bad[100] ^= 1
        self.assertEqual(len(M.check_install(bytes(install(slot_b=bytes(bad))))), 1)  # reported: write-app refuses any problem
        both = M.check_install(bytes(install(slot_a=bytes(bad), slot_b=bytes(bad))))
        self.assertTrue(any("no valid loader slot" in w for w in both))

    def test_bare_images_and_old_layout(self):
        self.assertTrue(M.check_install(bytes(loader(0))))                        # a bare loader
        self.assertTrue(M.check_install(bytes(vec(140000, M.APP_BASE, 0x101))))   # a bare main image
        self.assertTrue(M.check_install(bytes(vec(160000, 0x0800C800, 0x19))))    # old layout: loader first
        self.assertTrue(M.check_install(bytes(install())[:-16]))                  # no commit record
        self.assertTrue(M.check_install(b""))

    def test_damage(self):
        for off, what in ((0, "stage 0 vectors"), (M.APP_BASE - M.STAGE0_BASE + 500, "main image"),
                          (M.COMMIT_PAGE - M.STAGE0_BASE + 8, "commit crc"),
                          (M.SLOT_A_BASE - M.STAGE0_BASE + 100, "slot A image")):
            img = install()
            img[off] ^= 0x01
            self.assertTrue(M.check_install(bytes(img)), what)

    def test_slot_vectors_must_match_the_slot(self):
        b_linked_for_a = slot(loader(0))  # slot A's link offered as slot B
        self.assertTrue(any("slot B" in w for w in M.check_install(bytes(install(slot_b=b_linked_for_a)))))

    def test_layout(self):
        self.assertEqual(M.SLOT_B_BASE + M.SLOT_SIZE, M.APP_BASE)
        self.assertEqual(M.APP_START, M.STAGE0_BASE)
        self.assertEqual(M.FLASH_END, 0x0807D000)  # Owon's per-unit pages start here: never written
        self.assertEqual(M.APP_MAX, 0x56800)


if __name__ == "__main__":
    unittest.main()
