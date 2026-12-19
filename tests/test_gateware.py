"""tools/gateware.py against the firmware's own commands (gateware_server.c: gateware_scpi.c on a fake flash chip).

Usage: test_gateware.py <gateware_server>
"""
import argparse
import random
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / "tools"), str(Path(__file__).resolve().parents[1] / "tools/host")]
import gateware  # noqa: E402
import hds25s  # noqa: E402

SERVER = sys.argv.pop(1) if len(sys.argv) > 1 else None
gateware.time.sleep = lambda s: None  # nothing to wait for: the fake scope's clock moves with each line
NONE, STOCK, FREEHDS = "0", "1", "2"
REAL_CHECK = gateware.balls_refused
MADE = gateware.ROOT / "out"


def image(n, seed):
    r = random.Random(seed)
    return (b"\xff" * 32 + gateware.START + r.randbytes(n))[:n]


class Link:
    """The server as a USB link; every LOSE-th reply is lost and every DAMAGE-th line of the image arrives wrong."""
    binary = True

    def __init__(self, chip, what, cut=-1, lose=0, damage=0):
        self.p = subprocess.Popen([SERVER, str(chip), what, str(cut)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.asked, self.lose, self.n = False, lose, 0
        self.damage, self.lines = damage, 0

    def write(self, data, timeout_ms, response=True):
        self.asked = b"?" in data
        if b"PUT?" in data:
            self.lines += 1
            if self.damage and self.lines % self.damage == 0:
                data = data[:60] + (b"A" if data[60:61] != b"A" else b"B") + data[61:]
        try:
            self.p.stdin.write(data)
            self.p.stdin.flush()
        except BrokenPipeError:
            pass

    def reply(self, timeout_ms):
        head = self.p.stdout.read(4) if self.asked else b""
        self.asked = False
        if len(head) < 4:
            raise TimeoutError
        data = self.p.stdout.read(struct.unpack("<I", head)[0])
        self.n += 1
        if self.lose and self.n % self.lose == 0:
            raise TimeoutError
        return data

    more = reply

    def drain(self):
        pass

    def close(self):
        try:
            self.p.stdin.close()
        except BrokenPipeError:  # the power was cut
            pass
        self.code = self.p.wait(20)
        self.p.stdout.close()


class GatewareTest(unittest.TestCase):
    def setUp(self):
        gateware.balls_refused = lambda img, path: []  # the images here are random bytes; test_balls has the real check
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        d = Path(self.dir.name)
        self.chip, self.backup, self.ours = d / "chip", d / "fpgaflash.bin", d / "ours.bin"
        self.stock = image(0xB5425, 1).ljust(gateware.SLOT, b"\xff")
        self.backup.write_bytes(self.stock.ljust(gateware.SIZE, b"\xff"))
        self.chip.write_bytes(self.backup.read_bytes())
        self.ours.write_bytes(image(50000, 2))
        self.said = []

    def run_tool(self, cmd, file=None, what=STOCK, **kw):
        a = argparse.Namespace(cmd=cmd, file=str(file) if file else None, backup=str(self.backup))
        links = []

        def connect():
            links.append(Link(self.chip, what, **kw))
            return hds25s.HDS25S(link=links[-1], lock=False)
        try:
            return gateware.command(a, connect, self.said.append)
        finally:
            for link in links:
                if not hasattr(link, "code"):
                    link.close()
                self.assertEqual(link.code, 0)  # no write outside the slots, no command while busy

    def slot(self, base, n=gateware.SLOT):
        return self.chip.read_bytes()[base:base + n]

    def refused(self, text, *a, **kw):
        with self.assertRaisesRegex(hds25s.HDS25SError, text):
            self.run_tool(*a, **kw)

    def test_the_first_day(self):
        self.refused("prove first", "write", self.ours)
        self.refused("keep first", "prove")
        self.refused("keep first", "test-golden")
        self.run_tool("keep")
        self.assertEqual(self.slot(gateware.GOLDEN), self.stock)
        self.refused("prove first", "write", self.ours)
        self.refused("test-golden and restore first", "prove")
        self.run_tool("restore")                            # not after a test: it shows nothing
        self.refused("test-golden and restore first", "prove")
        self.run_tool("test-golden")
        self.assertEqual(self.slot(0, 4096), b"\xff" * 4096)
        self.refused("test-golden and restore first", "prove")
        self.run_tool("restore", what=NONE)
        self.assertEqual(self.slot(0), self.stock)
        self.refused("prove first", "write", self.ours)
        self.run_tool("prove")
        self.assertEqual(self.slot(0), self.stock)
        self.run_tool("write", self.ours)
        self.assertIn("off and on", self.said[-1])
        self.assertEqual(self.slot(0, 50000), self.ours.read_bytes())
        self.assertEqual(self.slot(50000, gateware.SLOT - 50000).strip(b"\xff"), b"")
        self.run_tool("status", what=FREEHDS)
        self.assertIn("primary slot: not the stock image", self.said)
        self.assertIn("golden slot: stock image, as in the backup", self.said)
        self.run_tool("write", self.ours, what=FREEHDS, lose=23, damage=17)  # replies lost and lines damaged: again
        self.assertEqual(self.slot(0, 50000), self.ours.read_bytes())
        out = Path(self.dir.name) / "read.bin"
        self.run_tool("read", out)
        self.assertEqual(out.read_bytes(), self.chip.read_bytes())
        self.run_tool("restore", what=FREEHDS)
        self.assertEqual(self.chip.read_bytes()[:gateware.SLOT], self.stock)

    def ready(self):
        for cmd in ("keep", "test-golden", "restore", "prove"):
            self.run_tool(cmd)

    def test_sizes(self):
        self.ready()
        for n in (60, 128, 129, 300, 4096, 4097):
            self.ours.write_bytes(image(n, n))
            self.run_tool("write", self.ours, damage=3)
            self.assertEqual(self.slot(0, n), self.ours.read_bytes())

    def test_balls(self):
        gateware.balls_refused = REAL_CHECK
        self.ready()
        before = self.slot(0)
        self.refused("can't be read", "write", self.ours)  # not an image that can be read
        self.assertEqual(self.slot(0), before)
        self.ours.write_bytes(self.stock[:0xB5425])
        self.run_tool("write", self.ours)                   # stock's own may drive what it drives

    @unittest.skipUnless((MADE / "pinmap/pinmap.bin").exists(), "no pinmap.bin: gateware/pinmap/run.py --bitstream")
    def test_balls_of_real_images(self):
        self.assertEqual(REAL_CHECK((MADE / "pinmap/pinmap.bin").read_bytes(), None), [])
        for other in sorted(MADE.glob("fabric/designs/logic/s*/x.bin"))[::10]:
            self.assertTrue(REAL_CHECK(other.read_bytes(), other), other)
        for other in MADE.glob("fabric/designs-tri/s*/x.bin"):   # only an output and the data balls, enabled by others
            self.assertTrue(REAL_CHECK(other.read_bytes(), other), other)

    def test_another_golden(self):
        self.backup.write_bytes(self.stock.ljust(gateware.GOLDEN, b"\xff") + b"\x00".ljust(gateware.SIZE - gateware.GOLDEN, b"\xff"))
        self.refused("something else", "keep")

    def test_power_cut_then_again(self):
        self.ready()
        for cut in (0, 1, 40, 230):
            with self.assertRaises(hds25s.HDS25SError):
                self.run_tool("write", self.ours, cut=cut)
            self.assertEqual(self.slot(gateware.GOLDEN), self.stock)
            self.assertNotEqual(self.slot(0, 4096), self.ours.read_bytes()[:4096])
        self.run_tool("restore", what=NONE)
        self.assertEqual(self.slot(0), self.stock)

    def test_refusals(self):
        self.refused("refused", "reload")                   # stock's gateware can't
        self.refused("refused", "map")
        self.ours.write_bytes(b"\xff" * 40 + b"not a bitstream")
        self.ready()
        self.refused("not a flash image", "write", self.ours)
        self.ours.write_bytes(image(gateware.SLOT + 1, 3))
        self.refused("bytes", "write", self.ours)
        self.backup.write_bytes(image(gateware.SLOT, 4).ljust(gateware.SIZE, b"\xff"))  # another unit's backup
        self.refused("another CRC", "keep")
        self.refused("another CRC", "restore")
        self.refused("another CRC", "write", self.ours.parent / self.stock_file())
        self.assertEqual(self.slot(0), self.stock)
        self.backup.unlink()
        self.refused("no backup", "keep")
        self.assertEqual(self.run_tool("status"), 0)

    def stock_file(self):
        (self.ours.parent / "other.bin").write_bytes(image(gateware.SLOT, 4))
        return "other.bin"


if __name__ == "__main__":
    unittest.main()
