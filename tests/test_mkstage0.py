#!/usr/bin/env python3
"""tools/mkstage0.py and mkmigrate.py: what they embed and what they refuse, and the real known-old stage 0 builds in
tools/stage0_old/ (every one a layout V2 stage 0: tagged 2, linked at the stage 0 address, named by its SHA-256)."""
import hashlib
import struct
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_fake_stage0 as F  # noqa: E402
import mkmigrate  # noqa: E402
import mkstage0  # noqa: E402
import oslayout as L  # noqa: E402


class Embed(unittest.TestCase):
    def test_text(self):
        text = mkstage0.build(F.new_stage0(), {"a.bin": F.old_stage0(7, 0x19)})
        self.assertIn(f"0x{zlib.crc32(mkstage0.page(F.new_stage0())):08X}U, {L.STAGE0_VERSION}, olds, 1", text)
        self.assertIn("page_old0", text)

    def test_refusals(self):
        old = F.old_stage0(7, 0x19)
        for new in (b"\x00" * 100, old):  # no vectors; tagged 2
            with self.assertRaises(ValueError):
                mkstage0.build(new, {"a.bin": old})
        with self.assertRaises(ValueError):
            mkstage0.build(F.new_stage0(), {})  # nothing to restore
        untagged = old[:L.STAGE0_TAG_OFF]
        with self.assertRaises(ValueError):
            mkstage0.build(F.new_stage0(), {"v1.bin": untagged})  # a V1 stage 0 is not one M3 replaces
        with self.assertRaises(ValueError):
            mkstage0.build(F.new_stage0(), {"same.bin": F.new_stage0()})
        late = bytearray(F.new_stage0())
        struct.pack_into("<I", late, 4, L.STAGE0_BASE + L.STAGE0_TAG_OFF + 1)
        with self.assertRaises(ValueError):
            mkstage0.build(bytes(late), {"a.bin": old})

    def test_the_real_old_builds(self):
        olds = sorted((ROOT / "tools" / "stage0_old").glob("*.bin"))
        self.assertTrue(olds)
        for p in olds:
            img = p.read_bytes()
            mkstage0.check_old(p.name, img)
            self.assertEqual(L.stage0_tag(img), L.V2_STAGE0_VERSION)
            self.assertTrue(p.name.startswith(hashlib.sha256(img).hexdigest()[:12]), p.name)
        mkstage0.build(F.new_stage0(), {p.name: p.read_bytes() for p in olds})


class Migrate(unittest.TestCase):
    def image(self, loader: bytes, stage0: bytes, size: int = 250000, base: int = L.APP_BASE,
              marker: bytes = mkmigrate.MARKER) -> bytes:
        img = bytearray(size)
        struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, base + 0x101)
        img[1000:1000 + len(loader)] = loader
        page = mkstage0.page(stage0)
        img[5000:5000 + len(page)] = page
        img[9000:9000 + len(marker)] = marker
        return bytes(img)

    def test_checks(self):
        loader = bytes(range(256)) * 4
        s0 = F.new_stage0()
        self.assertEqual(mkmigrate.check(self.image(loader, s0), s0, loader), [])
        self.assertTrue(mkmigrate.check(self.image(loader, s0, base=L.V2_SLOT_A_BASE), s0, loader))  # not linked at APP_BASE
        self.assertTrue(mkmigrate.check(self.image(loader, s0, size=L.V2_APP_MAX + 2), s0, loader))  # too big for V2
        self.assertTrue(mkmigrate.check(self.image(loader, s0, marker=b"FreeHDS"), s0, loader))  # no marker
        self.assertTrue(mkmigrate.check(self.image(loader, s0), s0, loader[::-1]))  # another loader
        self.assertTrue(mkmigrate.check(self.image(loader, s0), F.old_stage0(7, 0x19), loader))  # another stage 0

    def test_marker_matches_the_firmware(self):
        text = (ROOT / "src" / "migrate" / "migrate.h").read_text()
        self.assertIn(f'#define MIGRATE_MARKER "{mkmigrate.MARKER.decode()}"', text)


if __name__ == "__main__":
    unittest.main()
