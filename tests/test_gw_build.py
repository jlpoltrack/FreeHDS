"""tools/gw_build.py's place seed sweep, with TD faked: seeds in turn until timing is met, the seed in BUILD and in
build.tcl's place, a failure other than timing ending the sweep, --seed alone. The summary each build writes."""
import contextlib
import io
import json
import os
import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gw_build  # noqa: E402


class Sweep(unittest.TestCase):
    def test_order_and_stop(self):
        def attempts(outcomes):
            return lambda seed: (outcomes[seed], -0.1 if outcomes[seed] == "timing" else 0.2)
        tried = gw_build.sweep((0, 1, 2, 3), attempts({0: "timing", 1: "timing", 2: "met", 3: "met"}))
        self.assertEqual([(s, o) for s, o, _ in tried], [(0, "timing"), (1, "timing"), (2, "met")])
        tried = gw_build.sweep((0, 1, 2, 3), attempts({0: "met"}))
        self.assertEqual([s for s, _, _ in tried], [0])
        tried = gw_build.sweep((0, 1, 2, 3), attempts(dict.fromkeys(range(4), "timing")))
        self.assertEqual([s for s, _, _ in tried], [0, 1, 2, 3])
        tried = gw_build.sweep((0, 1, 2, 3), attempts({0: "timing", 1: "failed"}))   # not a placement's fault
        self.assertEqual([(s, o) for s, o, _ in tried], [(0, "timing"), (1, "failed")])

    def test_seed_in_build(self):
        self.assertEqual(gw_build.with_seed(0xABCDEF11, 3), 0xABCDEF17)    # the dirty bit kept
        self.assertEqual(gw_build.with_seed(0xABCDEF10, 0), 0xABCDEF10)    # seed 0: the commit's BUILD as before
        self.assertEqual(gw_build.with_seed(0xABCDEF1E, 1), 0xABCDEF12)

    def test_build_tcl_places_with_the_seed(self):
        tcl = (gw_build.GW / "build.tcl").read_text()
        self.assertLess(tcl.index("set_param place seed $seed"), re.search(r"^place$", tcl, re.M).start())
        self.assertLess(tcl.index("source sources.tcl"), tcl.index("set_param place seed $seed"))


class Main(unittest.TestCase):
    """main() with TD and Yosys faked: what each attempt staged, and what main returns."""

    def run_main(self, outcomes, *args):
        seen = []

        def fake_td(work, host, folder):
            seed = int(re.search(r"^set seed (\d+)$", (work / "sources.tcl").read_text(), re.M)[1])
            ident = int(re.search(r"32'h([0-9A-F]{8})", (work / "rtl/build_id.vh").read_text())[1], 16)
            seen.append((seed, ident))
            slack = 0.15 if outcomes[seed] == "met" else -0.2
            gw_build.LAST.update(luts=11460, registers=10255, eram9k=61, eram32k=16, multipliers=15,
                                 setup_slack_ns=slack, hold_slack_ns=0.08, fmax_mhz=127.4, io_faults=0)
            return outcomes[seed], slack
        with tempfile.TemporaryDirectory() as tmp, \
                mock.patch.object(gw_build, "BUILD", Path(tmp)), \
                mock.patch.object(gw_build, "td", fake_td), \
                mock.patch.object(gw_build, "yosys", lambda work, files: True), \
                mock.patch.dict(os.environ, {"FREEHDS_TD_HOST": "localhost", "FREEHDS_TD_DIR": "/nowhere"}), \
                mock.patch.object(sys, "argv", ["gw_build.py", "--commit", "abcdef1", *args]), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            code = gw_build.main()
            self.summary = json.loads((gw_build.OUT / gw_build.SUMMARY).read_text())
        self.assertEqual(gw_build.check_summary(self.summary), [])
        return code, seen, out.getvalue()

    def test_first_seed_that_meets(self):
        code, seen, out = self.run_main({0: "timing", 1: "timing", 2: "met", 3: "met"})
        self.assertFalse(code)
        self.assertEqual(seen, [(0, 0xABCDEF10), (1, 0xABCDEF12), (2, 0xABCDEF14)])
        self.assertIn("timing met with place seed 2", out)
        self.assertIn("--commit abcdef1 --seed 2", out)
        s = self.summary
        self.assertEqual((s["build"], s["commit"], s["seed"], s["outcome"], s["luts"], s["dirty"]),
                         ("ABCDEF14", "abcdef1", 2, "met", 11460, False))
        self.assertEqual([(x["seed"], x["outcome"]) for x in s["tried"]], [(0, "timing"), (1, "timing"), (2, "met")])

    def test_all_fail(self):
        code, seen, out = self.run_main(dict.fromkeys(range(4), "timing"))
        self.assertTrue(code)
        self.assertEqual([s for s, _ in seen], [0, 1, 2, 3])
        self.assertIn("no build met timing", out)
        self.assertEqual((self.summary["seed"], self.summary["outcome"]), (3, "timing"))

    def test_other_failure_stops(self):
        code, seen, _ = self.run_main({0: "failed"})
        self.assertTrue(code)
        self.assertEqual(seen, [(0, 0xABCDEF10)])

    def test_forced_seed(self):
        code, seen, out = self.run_main({5: "met"}, "--seed", "5")
        self.assertFalse(code)
        self.assertEqual(seen, [(5, 0xABCDEF1A)])
        code, seen, _ = self.run_main({5: "timing"}, "--seed", "5")
        self.assertTrue(code)
        self.assertEqual(len(seen), 1)

    def test_bus_top_sweeps_too(self):
        with mock.patch.object(gw_build, "TOPS", dict(gw_build.TOPS, fh_bus_top=dict(gw_build.TOPS["fh_bus_top"],
                                                                                    pulls=False))):
            code, seen, _ = self.run_main({0: "timing", 1: "met"}, "--top", "fh_bus_top")
        self.assertFalse(code)
        self.assertEqual([s for s, _ in seen], [0, 1])



class Summary(unittest.TestCase):
    """The record's form: every key, in order, with its type; the build ID made of commit, seed and dirty bit."""

    def setUp(self):
        self.good = gw_build.summary(
            0xABCDEF11, "abcdef1234567890abcdef1234567890abcdef12", [(0, "timing", -0.2), (1, "met", 0.12)],
            {1: dict(luts=11460, registers=10255, eram9k=61, eram32k=16, multipliers=15, setup_slack_ns=0.12,
                     hold_slack_ns=0.08, fmax_mhz=127.4, io_faults=0)}, False)

    def test_good(self):
        self.assertEqual(gw_build.check_summary(self.good), [])
        self.assertEqual(self.good["build"], "ABCDEF13")
        self.assertEqual(gw_build.check_summary(json.loads(json.dumps(self.good))), [])
        failed = gw_build.summary(0xABCDEF10, "abcdef1", [(0, "failed", None)], {0: {}}, False)
        self.assertEqual(gw_build.check_summary(failed), [])      # TD gave nothing: no figures, still the form
        self.assertIsNone(failed["td"])

    def test_refusals(self):
        def bad(why, **change):
            self.assertIn(why, " ".join(gw_build.check_summary(dict(self.good, **change))))
        bad("luts: None", luts=None)                 # a met build has every figure
        bad("luts: '11460'", luts="11460")
        bad("build ABCDEF15: not commit", build="ABCDEF15")
        bad("commit: 'HEAD'", commit="HEAD")
        bad("outcome: 'ok'", outcome="ok")
        bad("tried:", tried=[])
        bad("tried:", seed=0, build="ABCDEF11")      # the kept seed is the last one tried
        rec = dict(self.good)
        del rec["io_faults"]
        bad_keys = gw_build.check_summary(rec)
        self.assertIn("not ['format'", bad_keys[0])


if __name__ == "__main__":
    unittest.main()
