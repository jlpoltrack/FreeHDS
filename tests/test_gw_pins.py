"""tools/gw_build.py's check of a pin file: it must refuse every way a ball could be driven against the board."""
import sys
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
            self.bad(full, "fe_att[0]: no such port")
            gw_build.TOPS["fh_bus_top"]["drive"] = ()
            self.bad(own, "bus_d[0]: fh_bus_top drives only")
        finally:
            gw_build.TOPS["fh_bus_top"]["drive"] = ("bus_d",)
            gw_build.TOP = "fh_top"


if __name__ == "__main__":
    unittest.main()
