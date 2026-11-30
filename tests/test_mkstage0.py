#!/usr/bin/env python3
"""tools/mkstage0.py and mkmigrate.py: what they embed and what they refuse, and the real known-old stage 0 builds in
tools/stage0_old/ (every one must be a V1 stage 0: untagged, linked at the stage 0 address)."""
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
        self.assertIn(f"0x{zlib.crc32(mkstage0.page(F.new_stage0())):08X}U, 2, olds, 1", text)
        self.assertIn("page_old0", text)

    def test_refusals(self):
        for new in (b"\x00" * 100, F.old_stage0(7, 0x19)):  # no vectors; no tag
            with self.assertRaises(ValueError):
                mkstage0.build(new, {"a.bin": F.old_stage0(7, 0x19)})
        with self.assertRaises(ValueError):
            mkstage0.build(F.new_stage0(), {})  # nothing to restore
        tagged = bytearray(F.old_stage0(7, 0x19))
        tagged += b"\xff" * (L.STAGE0_TAG_OFF - len(tagged)) + struct.pack("<II", L.STAGE0_TAG_MAGIC, 2)
        with self.assertRaises(ValueError):
            mkstage0.build(F.new_stage0(), {"t.bin": bytes(tagged)})  # an "old" page that carries the tag
        with self.assertRaises(ValueError):
            mkstage0.build(F.new_stage0(), {"same.bin": F.new_stage0()})
        late = bytearray(F.new_stage0())
        struct.pack_into("<I", late, 4, L.STAGE0_BASE + L.STAGE0_TAG_OFF + 1)
        with self.assertRaises(ValueError):
            mkstage0.build(bytes(late), {"a.bin": F.old_stage0(7, 0x19)})

    def test_the_real_old_builds(self):
        olds = sorted((ROOT / "tools" / "stage0_old").glob("*.bin"))
        self.assertTrue(olds)
        for p in olds:
            img = p.read_bytes()
            mkstage0.check_old(p.name, img)
            self.assertEqual(L.stage0_tag(img), 1)
            self.assertTrue(p.name.startswith(__import__("hashlib").sha256(img).hexdigest()[:12]), p.name)
        mkstage0.build(F.new_stage0(), {p.name: p.read_bytes() for p in olds})


class Migrate(unittest.TestCase):
    def image(self, loader: bytes, stage0: bytes, size: int = 190000, base: int = L.V1_APP_BASE) -> bytes:
        img = bytearray(size)
        struct.pack_into("<II", img, 0, L.MAILBOX_ADDR, base + 0x101)
        img[1000:1000 + len(loader)] = loader
        page = mkstage0.page(stage0)
        img[5000:5000 + len(page)] = page
        return bytes(img)

    def test_checks(self):
        loader = bytes(range(256)) * 4
        s0 = F.new_stage0()
        self.assertEqual(mkmigrate.check(self.image(loader, s0), s0, loader), [])
        self.assertTrue(mkmigrate.check(self.image(loader, s0, base=L.APP_BASE), s0, loader))  # not linked for V1
        self.assertTrue(mkmigrate.check(self.image(loader, s0, size=L.SLOT_A_BASE - L.V1_APP_BASE + 4), s0, loader))
        self.assertTrue(mkmigrate.check(self.image(loader, s0), s0, loader[::-1]))  # another loader
        self.assertTrue(mkmigrate.check(self.image(loader, s0), F.old_stage0(7, 0x19), loader))  # another stage 0


if __name__ == "__main__":
    unittest.main()
