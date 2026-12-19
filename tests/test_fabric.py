"""tools/re/fabric's reading rules on made-up nets (no image of Owon's, no chip map): a register clocked by a read hides
no write strobe, a pad wire the map lacks is never proof of a level, and a write's register is named through plain
ones."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/re/fabric"))
import drivers  # noqa: E402
import stocklevels  # noqa: E402
import trace  # noqa: E402

ADDRESS = dict.fromkeys("E11 D11 D12 G14 F14 F13 E13 H13".split(), 0)
WRITE, READ = {"D14": 0, "D16": 0}, {"D14": 0, "E15": 0}


class Strobes(unittest.TestCase):
    def test_read_clocked_register(self):
        found = {"w1": ADDRESS | WRITE, "w2": ADDRESS | WRITE | {"E11": 1}, "flag": ADDRESS | READ}
        writes, reads = trace.split_reads(found)
        self.assertEqual((sorted(writes), list(reads)), (["w1", "w2"], ["flag"]))

    def test_other_odd_decoders_stay(self):
        """Only NE and NOE low is a read: a write without NWE, or one while NOE is high, still counts and shows."""
        for odd in ({"D14": 0}, {"D14": 0, "E15": 1}, {"D14": 1, "E15": 0}):
            writes, reads = trace.split_reads({"w": ADDRESS | WRITE, "odd": ADDRESS | odd})
            self.assertEqual((len(writes), reads), (2, {}), odd)


class Drivers(unittest.TestCase):
    """The proof that stage 2's image drives only in reads (drivers.py), on tables; gw_build runs it on the image."""

    def test_enable(self):
        self.assertIsNone(drivers.enable_fault(["D14", "E15"], [1, 0, 0, 0]))
        self.assertIsNone(drivers.enable_fault(["E15", "D14"], [1, 0, 0, 0]))
        for names, table, why in ((["D14", "E15"], [0, 1, 1, 1], "not 1 only"),
                                  (["D14", "E15"], [1, 0, 1, 0], "not 1 only"),
                                  (["D14"], [1, 0], "alone"), (["D14", "E15", "D16"], [1] + [0] * 7, "alone"),
                                  ([], [1], "nothing"), (["D14", "E15", None], [1] + [0] * 7, "register")):
            self.assertIn(why, drivers.enable_fault(names, table))

    def test_wires(self):
        self.assertEqual([drivers.enable_wire(*p) for p in ((0, 20, 0), (0, 8, 2), (0, 8, 3), (12, 0, 1), (4, 0, 3))],
                         [(0, 20, "c0"), (0, 7, "c1"), (0, 7, "c0"), (12, 0, "c1"), (5, 0, "c0")])


class FakeNet:
    def __init__(self, regs):
        self.regs = regs

    def inputs(self, g):
        none = ("none", "")
        return "reg", {"d": none, "ce": none, "sr": none, "clk": none} | self.regs[g]


class FakeTrace:
    def ball(self, g):
        return g[1] if g[0] == "pad" else None

    def name(self, g, deep=True):
        return "AA.D0"

    def pad_clock(self, ball):
        return None


def cell(n):
    return ("cell", n, 0, 0, "q", 0)


def levels(regs, written, pad):
    k = type("K", (), {"n": FakeNet(regs), "t": FakeTrace(), "reg": {(0xAA, "D0"): written} if written else {}})()
    lv = stocklevels.Levels(k)
    lv.pads = lambda ball: pad
    return lv


OUT = {"registers": []}
NONE = ("none", "a0")


class Output(unittest.TestCase):
    def test_unread_wire(self):
        lv = levels({}, None, {"d0": NONE, "d1": NONE, "rst": NONE})
        row = lv.output("L13", OUT, {"d0": [1] * 8, "d1": [1] * 8, "rst": [None] * 8})
        self.assertEqual(row[1], "unread")
        wave = [0, 1] * 4                                # T13 in V6.1.0: an unread wire under a reset that toggles
        row = lv.output("T13", OUT, {"d0": [1] * 8, "d1": [1] * 8, "rst": wave})
        self.assertEqual(row[:2], (0, "unread"))

    def test_write_register_through_plain_ones(self):
        regs = {cell(1): {"d": cell(2)}, cell(2): {"d": ("pad", "C15")}}
        pad = {"d0": cell(1), "d1": NONE, "rst": NONE}
        got = {"d0": [0] * 8, "d1": [1] * 8, "rst": None}
        self.assertEqual(levels(regs, cell(2), pad).output("L4", OUT, got)[:2], (0, "write"))
        regs[cell(1)]["sr"] = cell(3)                    # reset by something else: no longer the write alone
        self.assertEqual(levels(regs, cell(2), pad).output("T13", OUT, got)[:2], (0, "steady"))


if __name__ == "__main__":
    unittest.main()
