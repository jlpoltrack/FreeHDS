"""gateware.py pack with an HDS2202S's image: only against stock's image for that board, from the scope's own dump. The ball
readings here are made up from the pin file (gateware/constraints/hds2202s.adc): no image of Owon's is in the repo."""
import argparse
import contextlib
import copy
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import gateware  # noqa: E402
import gw_build  # noqa: E402

ERR = gateware.ERR


HALF = {"a": "b", "c": "d"}     # the site beside a pair's P half: its N half


def readings():
    """fpgaio.decode's reading of an image that uses each ball as the pin file says: its pairs' other halves are inputs
    too, the rest unused."""
    with mock.patch.object(gw_build, "TOP", "hds2202s_top"):
        ways, pins = gw_build.ports(), gw_build.board_pins()
    way = {"in": "in", "out": "out", "inout": "in/out", "in/out": "in/out"}
    sites = {b: e["site"] for b, e in gateware.fpgaio.load_db()["balls"].items()}
    got = {b: {"direction": "unused", "diff": "", "standard": [], "drive": [], "slew": [], "pull": "PULLUP"} for b in sites}
    for p, a in pins.items():
        got[a["LOCATION"]] = {"direction": way[ways[p]], "diff": "P" if "LVDS" in a["IOSTANDARD"] else "",
                              "standard": [a["IOSTANDARD"]], "drive": [a["DRIVESTRENGTH"]] if "DRIVESTRENGTH" in a else [],
                              "slew": [a["SLEWRATE"]] if "SLEWRATE" in a else [], "pull": a.get("PULLTYPE", "NONE")}
    ball = {s: b for b, s in sites.items()}
    for p in [b for b, r in got.items() if r["diff"]]:
        got[ball[sites[p][:-1] + HALF[sites[p][-1]]]] = dict(got[p], diff="N")
    return {b: dict(r, site=sites[b]) for b, r in got.items()}


class Pack(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.dir = Path(d.name)
        self.image = b"\xff" * 16 + gateware.START + bytes(5000)
        self.stock = (b"\xff" * 16 + gateware.START + b"stock").ljust(gateware.SLOT, b"\xff")
        (self.dir / "ours.bin").write_bytes(self.image)
        self.ours, self.theirs = readings(), readings()
        self.faults, self.asked = [], []
        (self.dir / "src").mkdir()
        self.header(zlib.crc32(self.stock))
        self.idle = next(b for b, r in self.ours.items() if r["direction"] == "unused")
        for name, what in (("all_balls", lambda img, what="": self.ours if img == self.image else self.theirs),
                           ("ROOT", self.dir), ("map_needed", lambda say=print: None)):
            p = mock.patch.object(gateware, name, what)
            p.start()
            self.addCleanup(p.stop)
        p = mock.patch.object(gateware.drivers, "faults", lambda path, out=(): self.asked.append(out) or self.faults)
        p.start()
        self.addCleanup(p.stop)

    def header(self, crc):
        (self.dir / "src/gwinstall.h").write_text(f"#define GWI_STOCK_CRC_LS 0x{crc:08X}U\n")

    def dump(self, primary, golden):
        path = self.dir / "dump.bin"
        path.write_bytes((primary.ljust(gateware.GOLDEN, b"\xff") + golden).ljust(gateware.SIZE, b"\xff"))
        return str(path)

    def pack(self, backup=None, version=1, not_driven=None):
        self.said = []
        a = argparse.Namespace(file=str(self.dir / "ours.bin"), out=str(self.dir / "ls.fpga"), build="8d942482",
                               map_version=version, backup=backup, not_driven=not_driven)
        self.assertEqual(gateware.pack(a, self.said.append), 0)
        return (self.dir / "ls.fpga").read_bytes()

    def refused(self, why, backup=None, version=1, not_driven=None):
        with self.assertRaisesRegex(ERR, why):
            self.pack(backup, version, not_driven)
        self.assertFalse((self.dir / "ls.fpga").exists())

    def test_proven_from_either_slot(self):
        for slots in ((self.stock, b""), (self.image, self.stock)):
            data = self.pack(self.dump(*slots))
            self.assertEqual(int.from_bytes(data[20:24], "little"), 0x101)
            self.assertEqual(data[64:], self.image)
            self.assertIn("proven against", self.said[-1])
            self.assertEqual(self.asked[-1], {b for b, r in self.theirs.items() if r["direction"] == "out"})

    def test_no_proof_no_file(self):
        self.refused("--backup")
        self.refused("neither slot", self.dump(self.image, self.image))  # ours can't stand in for stock's
        short = self.dir / "short.bin"
        short.write_bytes(self.stock)
        self.refused("bytes, the FPGA's flash", str(short))
        (self.dir / "src/gwinstall.h").write_text("")
        self.refused("GWI_STOCK_CRC_LS", self.dump(self.stock, b""))

    def test_differences(self):
        good, dump = copy.deepcopy(self.theirs), self.dump(self.stock, b"")
        for ball, change, why in ((self.idle, None, rf"{self.idle} \(out, stock's unused"),
                                  ("P5", {"direction": "in"}, r"P5 \(out, stock's in"),
                                  ("P5", {"drive": ["99"]}, "P5 .out, drive"), ("P5", {"pull": "PULLUP"}, "P5 .out, pull"),
                                  ("C15", {"slew": ["?"]}, "C15 .in/out, slew"),
                                  ("C15", {"direction": "out"}, r"C15 \(in/out, stock's out")):
            self.theirs = copy.deepcopy(good)
            was = self.ours[ball]
            if change is None:
                self.ours[ball] = dict(good["P5"])
            else:
                self.theirs[ball].update(change)
            self.refused(why, dump)
            self.ours[ball] = was
        self.theirs = good
        self.ours["P5"] = dict(self.ours["P5"], direction="in/out")     # nothing but the bus's data goes both ways
        self.theirs["P5"] = dict(self.ours["P5"])
        self.refused(r"P5 \(in/out", dump)

    def test_enables(self):
        self.faults = ["C15: its enable drives at 0"]
        self.refused("C15: its enable", self.dump(self.stock, b""))

    def test_inputs(self):
        """An input of stock's: the same standard, pull and half of a pair, and its pull where ours doesn't use the ball."""
        good, dump = copy.deepcopy(self.theirs), self.dump(self.stock, b"")
        for ball, change, why in (("D14", {"pull": "NONE"}, "D14 .in, pull PULLUP, stock's in, NONE"),
                                  ("D14", {"standard": ["PCI33"]}, "D14 .in, standard"),
                                  ("K3", {"diff": "", "standard": ["LVCMOS33"]}, "K3 .in, diff P, stock's in, single"),
                                  ("K2", {"pull": "PULLUP"}, "K2 .in, pull"), ("K1", {"pull": "PULLUP"}, "K1 .in, pull"),
                                  (self.idle, {"direction": "in", "pull": "NONE"}, f"{self.idle} .unused, pull PULLUP, stock's in")):
            self.theirs = copy.deepcopy(good)
            self.theirs[ball].update(change)
            self.refused(why, dump, not_driven=ball)
        self.theirs = copy.deepcopy(good)
        self.theirs[self.idle].update(pull="NONE")          # used in neither, so nothing says what holds it but the pull
        self.refused(f"{self.idle} .unused, pull PULLUP, stock's unused, NONE", dump)
        self.theirs = copy.deepcopy(good)
        self.ours["H4"].update(direction="unused", diff="", pull="PULLUP")      # as test1's image had them (PR #7)
        self.ours["H3"].update(direction="unused", diff="", pull="PULLUP")
        self.refused(r"H3 \(unused, pull PULLUP, stock's in, NONE\), H4 \(unused, pull PULLUP, stock's in, NONE\)", dump)
        self.ours = readings()
        self.theirs[self.idle].update(direction="in")       # unused here with the pull it has in stock's
        self.theirs["D14"].update(direction="unused")       # read here alone
        self.pack(dump)
        self.assertIn("reads D14, which stock's doesn't use", " ".join(self.said))

    def test_left_alone(self):
        """A ball that stock drives and ours doesn't: refused, all of them told, until each is named, and no other."""
        dump = self.dump(self.stock, b"")
        self.theirs[self.idle] = dict(self.theirs["P5"])
        self.theirs["K1"] = dict(self.theirs["P5"])
        both = sorted((self.idle, "K1"))
        for named in (None, "K1", self.idle, "P5"):
            self.refused(f"--not-driven {','.join(both)}(.|\n)*send us this whole message", dump, not_driven=named)
        self.refused("P5, which stock doesn't drive or this image does", dump, not_driven=",".join(both + ["P5"]))
        self.pack(dump, not_driven=", ".join(both))
        self.assertIn(f"stock drives {', '.join(both)} and this image doesn't", " ".join(self.said))
        (self.dir / "ls.fpga").unlink()
        self.theirs["P5"]["drive"] = ["99"]     # naming them lets nothing else pass
        self.refused("P5 .out, drive", dump, not_driven=",".join(both))
        self.theirs = readings()
        self.refused("K1, which stock doesn't drive", dump, not_driven="K1")

    def test_the_other_boards(self):
        """An image without the converter's pair on K3 goes the old way, whatever --backup says, and gets no HDS2202S number."""
        self.ours["K3"] = dict(self.ours["P5"])
        with mock.patch.object(gateware, "balls_refused", lambda img, path: ["K3 (out)"]):
            self.refused("nothing of ours may drive", self.dump(self.stock, b""))
        with mock.patch.object(gateware, "balls_refused", lambda img, path: []):
            self.refused("is an HDS2202S's", version=257)
            self.assertEqual(int.from_bytes(self.pack()[20:24], "little"), 1)

    def test_constants(self):
        """The board's bit as the firmware has it, once src/ knows the board."""
        m = re.search(r"GWI_BOARD_LS 0x(\w+)U", (ROOT / "src/gwinstall.h").read_text())
        if not m:
            self.skipTest("src/gwinstall.h has no HDS2202S yet")
        self.assertEqual(int(m[1], 16), gateware.LS_BOARD)


class PinFile(unittest.TestCase):
    def setUp(self):
        p = mock.patch.object(gw_build, "TOP", "hds2202s_top")
        p.start()
        self.addCleanup(p.stop)

    def test_every_port_has_a_ball(self):
        self.assertEqual(set(gw_build.ports()), set(gw_build.board_pins()))
        balls = [a["LOCATION"] for a in gw_build.board_pins().values()]
        self.assertEqual(len(balls), len(set(balls)))

    def test_no_ball_left_to_the_pull_up(self):
        """A ball stock uses has a port or the build stops, before TD runs: H4 and H3 had none in test1's image (PR #7)."""
        text = (gw_build.GW / "constraints/hds2202s.adc").read_text()
        self.assertEqual(gw_build.check_pins(text), [])
        self.assertEqual(gw_build.pin_attrs(text)["pair_h4"], {"LOCATION": "H4", "IOSTANDARD": "LVDS33", "PULLTYPE": "NONE"})
        self.assertEqual({b for b, r in readings().items() if r["direction"] == "unused"}, set(gw_build.LS_IDLE))
        for port, lost in (("pair_h4", {"H3", "H4"}), ("buzzer", {"R12"}), ("bus_a[0]", {"E11"})):
            attrs = gw_build.pin_attrs(text)
            del attrs[port]
            said = gw_build.idle_faults(attrs)
            self.assertEqual({s.split(":")[0] for s in said}, lost)
            self.assertIn("TD's pull-up would hold it", said[0])
            self.assertIn(said[0], gw_build.check_pins("".join(x for x in text.splitlines(True) if f"{{ {port} }}" not in x)))
        moved = gw_build.pin_attrs(text)
        moved["buzzer"]["LOCATION"] = "T12"
        self.assertEqual([s.split(":")[0] for s in gw_build.idle_faults(moved)], ["R12", "buzzer on T12"])

    def test_held(self):
        """TD may say that nothing reads the held pair, and of no other port."""
        say = 'SYN-5014 WARNING: Port "%s" in model hds2202s_top is either unconnected or has no load'
        self.assertTrue(gw_build.held_port(say % "pair_h4"))
        self.assertFalse(gw_build.held_port(say % "adc_la[0]"))

    def test_read_back(self):
        """bit_checks_balls on a reading made from the pin file, and with a ball turned."""
        drive = gw_build.TOPS["hds2202s_top"]["drive"]
        text = (gw_build.GW / "constraints/hds2202s.adc").read_text()
        got = readings()
        self.assertEqual(gw_build.bit_checks_balls(got, text, drive), [])
        idle = next(b for b, r in got.items() if r["direction"] == "unused")
        pair = {"direction": "in", "diff": "N", "pull": "PULLUP"}
        for ball, change in (("D14", {"direction": "out"}), ("P5", {"pull": "PULLUP"}), ("K1", {"pull": "PULLUP"}),
                             ("K1", {"diff": ""}), ("H4", {"pull": "PULLUP"}), ("H3", {"pull": "PULLUP"}), (idle, pair)):
            bad = gw_build.bit_checks_balls(got | {ball: got[ball] | change}, text, drive)
            self.assertEqual(len(bad), 1, bad)
        self.assertTrue(gw_build.bit_checks_balls(got | {"H1": got["P5"] | {"site": got["H1"]["site"]}}, text, drive))
        # another board's pin file names no pair, so none is let through
        one = "set_pin_assignment { adc_sclk } { LOCATION = P5; IOSTANDARD = LVCMOS33; PULLTYPE = NONE; }"
        only = {"P5": got["P5"], idle: got[idle] | pair}
        self.assertEqual(gw_build.bit_checks_balls(only, one, None), [f"{idle}: in, though the pin file doesn't name it"])


class Hds2102(unittest.TestCase):
    """The HDS2102's top (docs/hds2102.md): the HDS2202S's files and balls but for what stock's image for it has otherwise, and never
    a bitstream."""

    def setUp(self):
        p = mock.patch.object(gw_build, "TOP", "hds2102_top")
        p.start()
        self.addCleanup(p.stop)
        self.text = (gw_build.GW / "constraints/hds2102.adc").read_text()

    def test_balls(self):
        self.assertEqual(gw_build.check_pins(self.text), [])
        ours, theirs = gw_build.pin_attrs(self.text), gw_build.pin_attrs((gw_build.GW / "constraints/hds2202s.adc").read_text())
        self.assertEqual({p: a["LOCATION"] for p, a in ours.items() if p not in theirs}, {"adc_clk[0]": "J6", "adc_clk[1]": "K5"})
        self.assertEqual({p for p, a in theirs.items() if ours[p] != a}, {"adc_ctl[0]"})
        self.assertEqual((ours["adc_ctl[0]"]["LOCATION"], ours["adc_ctl[0]"]["DRIVESTRENGTH"]), ("R5", "8"))
        self.assertEqual(set(gw_build.LS_IDLE) - set(gw_build.TOPS["hds2102_top"]["idle"]), {"H5", "J6", "K5", "K6"})

    def test_never_a_bitstream(self):
        """No stage, so TD is told to write none; and one that is there all the same is gone after the run."""
        top = gw_build.TOPS["hds2102_top"]
        self.assertEqual((top["stage"], top["fit_only"]), (None, True))
        seen = []

        def run(work, host, folder):
            seen.append(re.search(r"^set loadable (\d)$", (work / "sources.tcl").read_text(), re.M)[1])
            seen.append({p.name for p in (work / "rtl").glob("*.v")})
            for name in ("route.area", "route.timing", "check.timing", "hds2102_top.bit", "hds2102_top.bin"):
                (work / name).write_text("x")
            return subprocess.CompletedProcess([], 0, "FREEHDS: build finished\n", "")

        def report(log):
            gw_build.LAST.update(luts=1, slices=1, registers=1, eram9k=1, eram32k=1, multipliers=1, hold_slack_ns=0.1,
                                 setup_slack_ns=0.1, fmax_mhz=126.0, io_faults=0)
            return True, [], 0.1
        with tempfile.TemporaryDirectory() as tmp, mock.patch.multiple(
                gw_build, BUILD=Path(tmp), td_run=run, td_report=report, yosys=lambda work, files: True), \
                mock.patch.dict(os.environ, {"FREEHDS_TD_HOST": "localhost", "FREEHDS_TD_DIR": "/nowhere"}), \
                mock.patch.object(sys, "argv", ["gw_build.py", "--commit", "abcdef1", "--top", "hds2102_top", "--seed", "1"]), \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertFalse(gw_build.main())
            summary = json.loads((gw_build.OUT / gw_build.SUMMARY).read_text())
            left = sorted(p.name for p in gw_build.OUT.rglob("*.bi[nt]"))
        self.assertEqual((seen[0], left, summary["bitstream"]), ("0", [], False))
        self.assertLessEqual({"hds2102_top.v", "ls_double.v", "ls_core.v", "fh_core.v"}, seen[1])

    def test_not_among_the_others(self):
        """The others' images are built without its files."""
        for top in ("hds2202s_top", "fh_top"):
            with tempfile.TemporaryDirectory() as tmp, mock.patch.multiple(gw_build, OUT=Path(tmp), TOP=top):
                _, files = gw_build.stage(0x12345670)
            self.assertFalse({"rtl/hds2102_top.v", "rtl/ls_double.v", "rtl/adc_front4.v", "rtl/pll_ls100.v"} & set(files))


class Map(unittest.TestCase):
    """The chip map: ours is known by its SHA-256, another is taken with a warning."""

    def test_warning(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        path, said = Path(d.name) / "fabric-map.json", []
        with mock.patch.object(gateware.drivers, "MAP", path):
            self.assertRaisesRegex(ERR, "missing", gateware.map_needed, said.append)
            path.write_text("{}")
            gateware.map_needed(said.append)
            self.assertRegex(" ".join(said), "^WARNING: fabric-map.json isn't the chip map")
            with mock.patch.object(gateware.drivers, "MAP_SHA", hashlib.sha256(b"{}").hexdigest()):
                gateware.map_needed(said.append)
        self.assertEqual(len(said), 1)

    def test_one_number(self):
        for name in ("tools/gw_bench.py", "docs/development.md"):
            self.assertIn(gateware.drivers.MAP_SHA, (ROOT / name).read_text())


class Build(unittest.TestCase):
    """gw_build.py --top hds2202s_top over a faked TD: what it is built from, and a bitstream that says it isn't proven."""

    def build(self, met):
        def run(work, host, folder):
            for name in ("route.area", "route.timing", "check.timing", "hds2202s_top.bit", "hds2202s_top.bin"):
                (work / name).write_text("x")
            return subprocess.CompletedProcess([], 0, "FREEHDS: build finished\n", "")

        def report(log):
            gw_build.LAST.update(luts=1, slices=1, registers=1, eram9k=1, eram32k=1, multipliers=1, hold_slack_ns=0.1,
                                 setup_slack_ns=0.1 if met else -0.1, fmax_mhz=126.0, io_faults=0)
            return met, [], 0.1 if met else -0.1
        none = lambda *a: []
        with tempfile.TemporaryDirectory() as tmp, mock.patch.multiple(
                gw_build, BUILD=Path(tmp), TOP="fh_top", td_run=run, td_report=report, bit_checks=none, image_io=none,
                read_image=lambda i: {}, driver_faults=none, yosys=lambda work, files: True), \
                mock.patch.dict(os.environ, {"FREEHDS_TD_HOST": "localhost", "FREEHDS_TD_DIR": "/nowhere"}), \
                mock.patch.object(sys, "argv", ["gw_build.py", "--commit", "abcdef1", "--top", "hds2202s_top",
                                                "--seed", "1"]), \
                contextlib.redirect_stdout(io.StringIO()) as said:
            code = gw_build.main()
            summary = json.loads((gw_build.OUT / gw_build.SUMMARY).read_text())
            rtl = {p.name: p.read_text() for p in (gw_build.OUT / "work/rtl").glob("*.v")}
            left = sorted(p.name for p in gw_build.OUT.rglob("*.bi[nt]"))
        self.assertEqual(gw_build.check_summary(summary), [])
        self.assertIs(summary["proven"], False)
        return code, summary, rtl, left, said.getvalue()

    def test_marked(self):
        code, summary, rtl, left, said = self.build(True)
        self.assertFalse(code)
        self.assertEqual(left, ["hds2202s_top-unproven.bin"])
        self.assertTrue(summary["bitstream"])
        self.assertIn("NOT PROVEN", said)
        own = gw_build.GW / "rtl/hds2202s"
        self.assertEqual(rtl["trace_sinc.v"], (own / "trace_sinc.v").read_text())
        self.assertLessEqual({p.name for p in own.glob("*.v")}, set(rtl))

    def test_dropped(self):
        code, summary, _, left, _ = self.build(False)
        self.assertTrue(code)
        self.assertEqual((left, summary["bitstream"]), ([], False))


if __name__ == "__main__":
    unittest.main()
