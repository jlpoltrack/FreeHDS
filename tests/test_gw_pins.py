"""tools/gw_build.py's check of a pin file: it must refuse every way a ball could be driven against the board."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gw_build  # noqa: E402


class Pins(unittest.TestCase):
    def setUp(self):
        self.good = gw_build.pin_file()

    def bad(self, text, why):
        self.assertIn(why, " ".join(gw_build.check_pins(text)))

    def test_traced_file(self):
        self.assertEqual(gw_build.check_pins(self.good), [])
        self.assertGreater(len(gw_build.ports()), 70)

    def test_refusals(self):
        line = next(x for x in self.good.splitlines(True) if "{ fe_att[0] }" in x)
        self.bad(self.good.replace(line, ""), "fe_att[0]: no ball")
        self.bad(self.good + line, "port fe_att[0] twice")
        self.bad(self.good.replace("LOCATION = K3;", "LOCATION = H1;"), "ball H1 twice")
        self.bad(self.good.replace("LOCATION = K3;", "LOCATION = J4;"), "on J4, where stock has out adc_off[0]")
        self.bad(self.good.replace("LOCATION = K3;", "LOCATION = R3;"), "on R3, where stock has nothing")
        self.bad(self.good + "set_pin_assignment { more } { LOCATION = J4; }\n", "more: no such port")
        self.bad(self.good + "set_pin_assignment broken\n", "isn't understood")

    def test_bus_top(self):
        """Stage 2's top takes its own ports' lines of the full file, and drives only the bus's data."""
        full = self.good
        gw_build.TOP = "fh_bus_top"
        try:
            own = gw_build.own_lines(full)
            self.assertEqual(gw_build.check_pins(own), [])
            self.assertEqual(own.count("set_pin_assignment"), len(gw_build.ports()))
            self.assertEqual({w for p, w in gw_build.ports().items() if not p.startswith("bus_d")}, {"in"})
            # every ball stock uses has a port here, so none is left to TD's pull-up; stock's outputs are inputs.
            # fh_top has the same ports, so the full file's lines are all taken
            self.assertEqual(own, full)
            self.assertEqual(own.count("{ meter["), 2)
            self.bad(full.replace(next(x for x in full.splitlines(True) if "{ meter[0] }" in x), ""),
                     "meter[0]: no ball")
            self.bad(full + "set_pin_assignment { more } { LOCATION = R3; }\n", "more: no such port")
            swapped = own.replace("= K3;", "= @;").replace("= C3;", "= K3;").replace("= @;", "= C3;")
            self.bad(swapped, "fe_att[0] (in) on C3, where stock has out fe_att[1]")
            gw_build.TOPS["fh_bus_top"]["drive"] = ()
            self.bad(own, "bus_d[0]: fh_bus_top drives only")
        finally:
            gw_build.TOPS["fh_bus_top"]["drive"] = ("bus_d",)
            gw_build.TOP = "fh_top"


# Balls stock's gateware uses that fh_top may leave without a port, each with its reason. Empty on purpose: a ball
# without one takes TD's pull-up, not stock's level or signal (T13 and T14, the meter's, were missing until 2026-12-18)
NO_PORT = {}
LEVELS = Path(__file__).resolve().parents[1] / "out/fabric/stock-levels.csv"


class StockBalls(unittest.TestCase):
    """fh_top has a port, in stock's direction, on every ball stock's gateware uses (balls.csv, from the trace)."""

    def test_every_ball_has_a_port(self):
        ports = gw_build.ports()
        missing = [f"{r['ball']} ({r['direction']} {r['signal']}): " +
                   (f"fh_top's port is {ports[r['signal']]}" if r["signal"] in ports else "no port in fh_top")
                   for r in gw_build.traced() if r["ball"] not in NO_PORT and ports.get(r["signal"]) != r["direction"]]
        self.assertEqual(missing, [], "stock uses these balls; give fh_top a port or NO_PORT a reason")

    def test_exceptions_hold(self):
        """Each exception is a ball of balls.csv that still has no port, and says why."""
        ports, rows = gw_build.ports(), {r["ball"]: r for r in gw_build.traced()}
        for ball, why in NO_PORT.items():
            self.assertIn(ball, rows)
            self.assertNotIn(rows[ball]["signal"], ports, f"{ball} has a port now: drop its exception")
            self.assertGreater(len(why), 20)

    def test_trace_has_no_other_ball(self):
        """With the trace's levels file (out/, not in git): balls.csv holds every ball stock uses but configuration."""
        if not LEVELS.exists():
            self.skipTest(f"{LEVELS} not made (tools/re/fabric/stocklevels.py)")
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "gateware/pinmap"))
        import balls
        rows = {r["ball"]: r for r in gw_build.traced()}
        used = gw_build.read_levels(LEVELS)
        self.assertEqual(sorted(b for b in used if b not in rows and b not in balls.CONFIG), [])
        self.assertEqual([b for b, r in used.items() if b in rows and r["stock"] != rows[b]["direction"]], [])


def level(ball, stock, level, pull="NONE", how="steady"):
    return {"ball": ball, "signal": "", "stock": stock, "pull": pull, "level": level, "how": how, "high": "",
            "note": ""}


def line(port, ball, pull="PULLUP"):
    return f"set_pin_assignment {{ {port} }} {{ LOCATION = {ball}; IOSTANDARD = LVCMOS33; PULLTYPE = {pull}; }}\n"


class Pulls(unittest.TestCase):
    """Stage 2's image gives each ball it only listens to the pull of the level stock's gateware gives it."""

    def setUp(self):
        self.levels = {r["ball"]: r for r in (
            level("A1", "out", "1"), level("A2", "out", "0"), level("A3", "out", "float", "NONE", "tri-stated"),
            level("A4", "in", "-", "PULLUP", "input"), level("A5", "out", "0", how="clock"),
            level("A6", "inout", "-", "PULLUP", "input"), level("A7", "out", "0", how="write"),
            level("B1", "in", "-", "PULLUP", "input"))}
        self.text = (line("high", "A1") + line("low", "A2") + line("floating", "A3", "PULLDOWN") +
                     line("adc_a[0]", "A4", "NONE") + line("clock", "A5") + line("bus_d[0]", "A6", "PULLUP") +
                     line("bus_ne", "A2", "PULLUP").replace("A2", "A7") + "# a comment\n")

    def pulls(self, text=None, levels=None):
        out, bad = gw_build.with_pulls(self.text if text is None else text, levels or self.levels)
        return gw_build.pin_pulls(out), bad

    def test_selection(self):
        got, bad = self.pulls()
        self.assertEqual(bad, [])
        self.assertEqual(got, {"high": "PULLUP", "low": "PULLDOWN", "floating": "NONE", "adc_a[0]": "PULLUP",
                               "clock": "PULLDOWN", "bus_d[0]": "PULLUP", "bus_ne": "PULLUP"})

    def test_bus_top(self):
        """The whole traced file: each ball of a levels table of balls.csv's gets its pull, the bus keeps its own."""
        levels = {r["ball"]: level(r["ball"], r["direction"], "0" if r["direction"] == "out" else "-", "PULLUP")
                  for r in gw_build.traced()}
        gw_build.TOP = "fh_bus_top"
        try:
            got, bad = self.pulls(gw_build.own_lines(gw_build.pin_file()), levels)
            self.assertEqual(bad, [])
            self.assertEqual(set(got), set(gw_build.ports()))
            self.assertEqual({p for p, w in got.items() if w == "PULLUP"},
                             {p for p in got if p.split("[")[0] in gw_build.OWN_PULL + ("adc_a", "adc_b")})
        finally:
            gw_build.TOP = "fh_top"

    def test_refusals(self):
        _, bad = self.pulls(self.text + line("odd", "C9"))
        self.assertIn("odd on C9: stock's levels file doesn't have this ball", bad)
        levels = dict(self.levels, A1=level("A1", "out", "?"))
        self.assertIn("high on A1: no pull for stock's level '?' (steady)", self.pulls(levels=levels)[1])
        _, bad = self.pulls(self.text.replace(line("low", "A2"), ""))
        self.assertEqual(len(bad), 1)
        self.assertIn("A2 (not in balls.csv): stock gives it 0 (out), but no port", bad[0])
        self.assertEqual(gw_build.bus_pulls(self.text), [])
        self.assertEqual(gw_build.bus_pulls(line("bus_ne", "A7", "PULLDOWN") + line("clk_10m", "A8", "NONE")),
                         ["bus_ne: the bus is pulled up, not PULLDOWN"])   # the clock keeps its own
        # a ball stock pulls up may stay unused: TD's default pull-up is the same
        self.assertEqual(self.pulls(self.text.replace(line("adc_a[0]", "A4", "NONE"), ""))[1], [])

    def test_levels_file(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "levels.csv"
            with self.assertRaises(SystemExit) as e:
                gw_build.read_levels(path)
            self.assertIn("stocklevels.py", str(e.exception))
            body = "ball,signal,stock,pull,level,how,high,note\nA1,x,out,NONE,1,steady,,\n"
            path.write_text(f"# fpga-V6.1.0.bin sha256 {gw_build.REF_SHA}: by hand\n" + body)
            self.assertEqual(gw_build.read_levels(path)["A1"]["level"], "1")
            for head in ("# fpga-V8.bin sha256 " + "0" * 64 + "\n", ""):   # another image's levels, or no header
                path.write_text(head + body)
                with self.assertRaises(SystemExit) as e:
                    gw_build.read_levels(path)
                self.assertIn("not made from V6.1.0's image", str(e.exception))
            path.write_text("ball,level\nA1,1\n")
            with self.assertRaises(SystemExit):
                gw_build.read_levels(path)

    def test_route_report(self):
        """TD's pad report against the pin file: a pad with another pull, or none at all, fails the build."""
        area = ("     Name        Direction    Location    IOStandard    IOType    DriveStrength    PullType"
                "     PackReg     DiffResistor  \n"
                "   adc_a[0]        INPUT         A4        LVCMOS33      PAD           N/A          PULLUP       DDRX1"
                "          NONE      \n"
                "     high          INPUT         A1        LVCMOS33      PAD           N/A          PULLUP       NONE"
                "           NONE      \n"
                "     low           INPUT         A2        LVCMOS33      PAD           N/A          PULLUP       NONE"
                "           NONE      \n"
                "   bus_d[0]        INOUT         A6        LVCMOS33      PAD            8           PULLUP"
                "       IREG;OREG      NONE      \n")
        got = gw_build.pad_pulls(area)
        self.assertEqual(got, {"adc_a[0]": "PULLUP", "high": "PULLUP", "low": "PULLUP", "bus_d[0]": "PULLUP"})
        want = {"adc_a[0]": "PULLUP", "high": "PULLUP", "low": "PULLDOWN", "bus_d[0]": "PULLUP", "clock": "PULLDOWN"}
        self.assertEqual(gw_build.check_pulls(want, got), ["clock: pull missing: no pad in route.area, not PULLDOWN",
                                                           "low: pull PULLUP in route.area, not PULLDOWN"])
        self.assertEqual(gw_build.check_pulls({}, got), ["the pin file asks for no pull at all"])


class PinmapPulls(unittest.TestCase):
    """The pin mapping gateware (gateware/pinmap/balls.py): every ball it doesn't drive pulled as stock holds it."""

    def setUp(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "gateware/pinmap"))
        import balls
        self.b = balls
        names = balls.balls()
        self.bus, self.high, self.low, self.free = names[0], names[40], names[41], names[42]
        self.levels = {r["ball"]: r for r in (
            level(self.bus, "inout", "-", "PULLUP", "input"), level(self.high, "out", "1"),
            level(self.low, "out", "0", how="clock"), level(self.free, "out", "float", "NONE", "tri-stated"),
            level("M14", "out", "0"))}
        for r in gw_build.traced():   # every traced ball needs a row: the rest as inputs stock pulls up
            self.levels.setdefault(r["ball"], level(r["ball"], "in", "-", "PULLUP", "input"))

    def test_selection(self):
        pull, bad = self.b.pulls(self.levels)
        self.assertEqual(bad, [])
        at = dict(zip(self.b.balls(), pull))
        self.assertEqual([at[x] for x in (self.bus, self.high, self.low, self.free)],
                         ["PULLUP", "PULLUP", "PULLDOWN", "NONE"])
        self.assertEqual({p for x, p in at.items() if x not in self.levels}, {"PULLUP"}, "unused by stock: pulled up")
        self.assertEqual(self.b.rests(pull)[40:43], "UDF")
        pins = self.b.pin_file(pull, self.levels)
        self.assertIn("{ held } { LOCATION = M14; IOSTANDARD = LVCMOS33; PULLTYPE = PULLDOWN; }", pins)
        self.assertEqual(pins.count("set_pin_assignment"), len(self.b.balls()) + 1)
        self.assertIn(f"LOCATION = {self.low}; IOSTANDARD = LVCMOS33; PULLTYPE = PULLDOWN;", pins)

    def test_refusals(self):
        short = {b: x for b, x in self.levels.items() if b != "T14"}
        self.assertIn("T14: a traced ball (constraints/balls.csv) with no levels row", self.b.pulls(short)[1])
        bad = self.b.pulls(dict(self.levels, **{self.bus: level(self.bus, "out", "0")}))[1]
        self.assertIn(f"{self.bus}: a likely bus ball, but stock gives it PULLDOWN rather than a pull-up", bad)
        bad = self.b.pulls(dict(self.levels, T3=level("T3", "out", "0")))[1]
        self.assertIn("T3: stock gives it 0, but it is a configuration or JTAG ball", bad)
        self.assertIn("2 balls stock holds that the map leaves out (M14 T3), not 1", " ".join(bad))
        levels = dict(self.levels)
        del levels["M14"]
        self.assertIn("0 balls stock holds that the map leaves out", " ".join(self.b.pulls(levels)[1]))
        bad = self.b.pulls(dict(self.levels, **{self.high: level(self.high, "out", "?")}))[1]
        self.assertIn(f"{self.high}: no pull for stock's level '?' (steady)", bad)


class Judge(unittest.TestCase):
    """stocklevels.py's reading of a ball's levels over the run."""

    def test_judge(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/re/fabric"))
        import stocklevels
        j = stocklevels.judge
        self.assertEqual(j([1] * 8)[:2], (1, "steady"))
        self.assertEqual(j([0, 0, 1, 1, 1, 1, 1, 1])[:2], (1, "settles"))
        self.assertEqual(j(([1] * 7 + [0]) * 4)[:2], (1, "mostly"))
        self.assertEqual(j([0, 1] * 8)[:2], (0, "clock"))
        self.assertEqual(j([0.5] * 8)[:2], (0, "clock"))     # a DDR pad giving both levels each clock


if __name__ == "__main__":
    unittest.main()
