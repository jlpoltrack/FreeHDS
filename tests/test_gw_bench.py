"""tools/gw_bench.py offline: the mapping and sweep comparisons, the trace parser, and the scope commands on a fake."""
import argparse
import csv
import io
import json
import math
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gw_bench as gb  # noqa: E402


class Fake:
    """A scope on FreeHDS's main image: settings echo, measurements from `level`, FPGA registers in a dict."""

    def __init__(self, gateware="freehds", outp="0", stuck=0):
        self.sent, self.regs, self.stuck, self.closed = [], {0: 0x4648, 4: 0x4453, 0x49: 1}, stuck, False
        self.gateware, self.outp = gateware, outp

    def write(self, cmd):
        self.sent.append(cmd)
        if cmd.startswith(":DEBug:FPGA "):
            r, v = (int(x) for x in cmd.split(" ")[1].split(","))
            self.regs[r] = v | self.stuck if r == 9 else v

    def query(self, cmd):
        self.sent.append(cmd)
        if cmd.startswith(":DEBug:FPGA? "):
            return str(self.regs.get(int(cmd.split(" ")[1]), 0))
        info = f"C84015,{self.gateware},0,851968,786432,160"
        return {"*IDN?": "FreeHDS,HDS25S,SERIAL,0.30.0", ":SYST:GATE:INFO?": info,
                "OUTP?": self.outp, ":SYST:ERR?": "0,\"No error\""}.get(cmd, "1")

    def measure(self, ch, item):
        return {"AVER": 0.01 * ch, "PKPK": 0.004, "FREQ": float("nan"), "MAX": 0.012, "MIN": 0.008,
                "VAMP": 1.0}[item]

    def counts(self, ch):
        return {}, [3, -2, 1]

    def close(self):
        self.closed = True


def args(**kw):
    base = dict(dry_run=False, ble=None, gen=False, probe=1, note="", settle=0, count=100, seed=1, out="")
    return argparse.Namespace(**base | kw)


def quiet(f, *a, **kw):
    with redirect_stdout(io.StringIO()):
        return f(*a, **kw)


class Map(unittest.TestCase):
    def write(self, folder, name, rows):
        p = Path(folder) / name
        with p.open("w", newline="") as f:
            csv.writer(f).writerows([("line", "mcu pin", "ball", "note"), *rows])
        return p

    def test_map(self):
        table = gb.traced()
        good = [(k, "P", b, "") for k, b in gb.bus_lines(table).items()]
        self.assertEqual(len(good), 27)
        with tempfile.TemporaryDirectory() as d:
            ok = self.write(d, "a.csv", good)
            self.assertEqual(quiet(gb.check_map, [ok, ok], table), gb.SAME)
            swapped = [good[1][:2] + (good[0][2], ""), good[0][:2] + (good[1][2], "")] + good[2:]
            self.assertEqual(quiet(gb.check_map, [self.write(d, "b.csv", swapped)], table), gb.STOP)
            self.assertEqual(quiet(gb.check_map, [self.write(d, "c.csv", good[:-1])], table), gb.STOP)
            noted = good[:-1] + [good[-1][:3] + ("more than one ball",)]
            self.assertEqual(quiet(gb.check_map, [self.write(d, "d.csv", noted)], table), gb.ASK)


class Image(unittest.TestCase):
    def test_balls(self):
        table = gb.traced()
        way = {"inout": "in/out"}
        unit = {r["ball"]: [r["ball"], "", "", way.get(r["direction"], r["direction"])] for r in table}
        refused = {"T3": ["cso_b"], "R11": ["cclk"], "M14": ["dout"]}
        self.assertEqual(gb.check_balls(unit, table, refused), [])
        unit["T3"] = ["T3", "", "", "in"]
        self.assertEqual(gb.check_balls(unit, table, refused), [])
        unit["R11"] = ["R11", "", "", "out"]
        self.assertIn("SPI1 ball cclk", " ".join(gb.check_balls(unit, table, refused)))
        unit["R11"], unit["A1"] = ["R11", "", "", "in"], ["A1", "", "", "out"]
        self.assertIn("A1: used", " ".join(gb.check_balls(unit, table, refused)))
        del unit["A1"]
        unit["K3"] = ["K3", "", "", "in"]
        self.assertIn("K3: traced out (fe_att[0])", " ".join(gb.check_balls(unit, table, refused)))

    def test_trace(self):
        head = ("address, bit 0 first: E11 D11 D12 G14 F14 F13 E13 H13; strobes, the same in every write: D14=0 D16=0\n"
                "data balls drive at D14=0 E15=0, for 63 indexes; not documented as only read: none\n"
                "data as in V6.1.0, bit 0 first: C15 C16 E16 F15 C11 A11 B12 A12 C13 A13 B14 C10 E10 A14 B15 B16; "
                "along carry chains 331 neighbours rise, 0 don't\n")
        table = gb.traced()
        self.assertEqual(gb.check_trace(head, table), [])
        self.assertTrue(gb.check_trace(head.replace("E11 D11", "D11 E11"), table))
        self.assertTrue(gb.check_trace(head.replace("D14=0 E15=0", "D14=0 E15=1"), table))
        self.assertTrue(gb.check_trace(head.replace(", 0 don't", ", 2 don't"), table))
        a = gb.trace_rows("A4   out     OREG       do = reg x22y4_2.1@gclk13; pad clock = gclk13\n"
                          "B3   out                do = 29.D2\n")
        b = gb.trace_rows("A4   out     OREG       do = reg x1y2_0.0@gclk2; pad clock = gclk2\n"
                          "B3   out                do = 29.D1\n")
        self.assertEqual(a["A4"], b["A4"])
        self.assertEqual(a["B3"], "out  do = 29.D2")
        self.assertNotEqual(a["B3"], b["B3"])


class Scope(unittest.TestCase):
    def test_bus(self):
        s = Fake(gateware="stock")
        self.assertEqual(quiet(gb.bus, args(), s), gb.STOP)
        self.assertFalse([c for c in s.sent if c.startswith(":DEBug:FPGA ")], "nothing written under stock")
        s = Fake()
        self.assertEqual(quiet(gb.bus, args(), s), gb.SAME)
        self.assertEqual(s.sent[-2], ":DEBug:FPGA 9,0")
        self.assertTrue(s.closed)
        self.assertEqual(quiet(gb.bus, args(), Fake(stuck=0x0100)), gb.STOP)

    def test_sweep(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "s.json"
            s = Fake(gateware="stock")
            self.assertEqual(quiet(gb.sweep, args(out=str(out)), s), gb.SAME)
            rec = json.loads(out.read_text())
            self.assertEqual(rec["gateware"], "stock")
            self.assertEqual(rec["idn"], "0.30.0")
            self.assertEqual(len(rec["ranges"]), 2 * len(gb.VDIV) * len(gb.COUPLINGS))
            self.assertFalse([c for c in s.sent if c.startswith(("SOUR", "OUTP ", "CONF", ":DEBug"))])
            restore = s.sent[s.sent.index("CHAN1:PROB 1", 20):]
            self.assertEqual(restore[:2], ["CHAN1:PROB 1", "CHAN2:PROB 1"])
            self.assertEqual(quiet(gb.compare, args(base=str(out), new=str(out), tol_div=0.2, tol_pct=3, tol_freq=0.5)),
                             gb.SAME)
            rec["ranges"][0]["aver"] += 0.5 * rec["ranges"][0]["vdiv"]
            rec["ranges"][1]["clipped"] = True
            rec["ranges"][1]["aver"] = 99.0
            moved = Path(d) / "m.json"
            moved.write_text(json.dumps(rec))
            self.assertEqual(quiet(gb.compare, args(base=str(out), new=str(moved), tol_div=0.2, tol_pct=3,
                                                    tol_freq=0.5)), gb.STOP)

            s = Fake()
            self.assertEqual(quiet(gb.sweep, args(out=str(out), gen=True), s), gb.SAME)
            on, off = s.sent.index("OUTP ON"), s.sent.index("OUTP OFF")
            self.assertLess(on, off)
            self.assertEqual(s.sent.count("OUTP ON"), 1)
            self.assertTrue(all(not c.startswith("CHAN") for c in s.sent[off - 1:off]), "OUTP OFF before the rest")
            self.assertEqual(len(json.loads(out.read_text())["gen"]), len(gb.GEN_CASES))

            s = Fake(outp="1")
            self.assertEqual(quiet(gb.sweep, args(out=str(Path(d) / "n.json")), s), gb.STOP)
            self.assertFalse([c for c in s.sent if not c.endswith("?")], "nothing changed while the output is on")

    def test_near(self):
        self.assertTrue(gb.near(math.nan, math.nan, 1))
        self.assertFalse(gb.near(math.nan, 0.0, 1))
        self.assertTrue(gb.near(1.0, 1.1, 0.2))


if __name__ == "__main__":
    unittest.main()
