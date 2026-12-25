"""tools/host/adcsweep.py on a modelled HDS2202S: the map measured on one (docs/hds2202s.md), refusals, a pair without a
clock, one pair repeated, and every way out: the scope's own delays, samples and settings are back."""
import contextlib
import io
import json
import os
import signal
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "host"))
import adcsweep  # noqa: E402
import hds25s  # noqa: E402

CH1 = ["...33...", "....33..", ".....33.", "......33", "3......3", "33......", ".33.....", "..33...."]
CH2 = ["...233..", "....242.", ".....242", "2.....23", "32.....2", "143.....", ".132....", "..143..."]
SETTINGS = {"ACQ:MODE": "SEGM", "ACQ:TYPE": "PEAK", "CHAN1:DISP": "0", "CHAN2:DISP": "1", "TIM:SCAL": "0.0002", "TIM:OFFS": "0.001",
            "TRIG:SWE": "NORM"}
NEEDED = {"ACQ:MODE": "RTIM", "ACQ:TYPE": "NORM", "CHAN1:DISP": "ON", "CHAN2:DISP": "ON", "TIM:SCAL": "1e-6", "TIM:OFFS": "0"}


class Scope:
    """Its commands as src/fpga_bench_scpi.c and adc_ls.c have them; time passes only in sleep(), the converter's in replies."""
    binary = True

    def __init__(self, idn="FreeHDS,HDS2202S,1234567,0.26.0", regs=None):
        self.idn, self.regs = idn, {0: 0x4648, 15: 0x1D7F, 7: 0x1234, 6: 0xABCD} | (regs or {})
        self.set, self.mode, self.sweep_run = dict(SETTINGS), "DMM", True
        self.delays, self.pattern, self.starting, self.failed = (27, 27), False, 0, False
        self.seq, self.fresh, self.forces, self.taken = 5, False, 0, None
        self.errors, self.out, self.sent, self.now = [], [], [], 0.0
        self.no_clock, self.hook = set(), None

    # time and link
    def sleep(self, t):
        self.now += t

    def write(self, data, timeout_ms, response=True):
        for line in data.decode().splitlines():
            self.sent.append(line)
            if self.hook:
                self.hook(line)
            reply = self.command(line)
            if reply is not None:
                self.out.append(reply.encode() + b"\n")

    def reply(self, timeout_ms):
        if not self.out:
            raise TimeoutError
        return self.out.pop(0)

    more = reply

    def drain(self):
        self.out.clear()

    def close(self):
        pass

    # the scope
    def start(self):
        self.starting, self.failed = 5, False

    def adc(self):
        if self.starting:
            self.starting -= 1
            self.failed = self.starting == 0 and self.delays[0] in self.no_clock
        return 1 if self.starting else 3 if self.failed else 2

    def fail(self, code):
        self.errors.append(code)

    def lanes(self, ch):
        if not self.pattern or self.sweep_run or self.taken is None or self.adc() != 2:
            self.fail(-200)
            return "error"
        delays, pattern, needed = self.taken
        assert pattern and delays == self.delays and needed, "a record of before, or at the wrong settings"
        c = (CH1, CH2)[ch - 1][self.delays[ch - 1] >> 3][self.delays[ch - 1] & 7]
        return f"16352,0,{0 if c == '.' else 2 * 10 ** int(c)},0,0,0,0,0,0"

    def command(self, line):
        cmd, _, arg = line.partition(" ")
        if line == "*IDN?":
            return self.idn
        if line == "*CLS":
            self.errors.clear()
        elif line == ":SYSTem:ERRor?":
            return f'{self.errors.pop(0) if self.errors else 0},"x"'
        elif cmd == ":DEBug:FPGA?":
            return str(self.regs.get(int(arg), 0))
        elif cmd == "SYST:MODE?":
            return self.mode
        elif cmd == "SYST:MODE":
            self.mode = arg
        elif cmd == ":DEBug:ADC:STATe?":
            at = self.adc()
            return f"{at},{int(at == 1)},243,{int(at == 3)},0,0"
        elif cmd == ":DEBug:ADC:DELays":
            if self.adc() not in (2, 3):
                self.fail(-200)
            else:
                self.delays = tuple(int(x) for x in arg.split(","))
                self.start()
        elif cmd == ":DEBug:ADC:DELays?":
            return "{},{},D137,D137".format(*self.delays)
        elif cmd == ":DEBug:ADC:PATTern":
            if self.adc() == 2:
                self.pattern = arg == "ON"
            else:
                self.fail(-200)
        elif cmd == ":DEBug:ADC:PATTern?":
            return str(int(self.pattern))
        elif cmd == ":DEBug:ADC:LANes?":
            return self.lanes(int(arg))
        elif cmd == ":DEBug:ADC:END":
            if self.delays != (27, 27):
                self.start()
            self.delays, self.pattern = (27, 27), False
        elif cmd == "TRIG:STAT?":
            return "WAIT" if self.sweep_run else "STOP"
        elif cmd == "SING":
            self.set["TRIG:SWE"], self.sweep_run, self.forces = "SING", True, 0
        elif cmd == "TFOR":
            self.forces += 1
            if not self.sweep_run:
                self.fail(-221)
            elif self.forces == 2 and self.set["TRIG:SWE"] == "SING":  # the first came too early
                self.sweep_run, self.seq = False, self.seq + 1
                self.taken = self.delays, self.pattern, all(self.set[k] == v for k, v in NEEDED.items())
        elif cmd == "WAV:SEQ?":
            return str(self.seq)
        elif cmd in ("RUN", "STOP"):
            self.sweep_run = cmd == "RUN"
        elif cmd.rstrip("?") in self.set:
            if cmd.endswith("?"):
                return self.set[cmd[:-1]]
            self.set[cmd] = arg
        else:
            raise AssertionError(f"unknown: {line}")
        return None


class SweepTest(unittest.TestCase):
    def go(self, scope, *args):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        out, err, path = io.StringIO(), io.StringIO(), Path(self.dir.name) / "new" / "x.json"
        clock = mock.Mock(sleep=scope.sleep, monotonic=lambda: scope.now, strftime=lambda f: "now")
        make = hds25s.HDS25S
        with mock.patch.object(adcsweep, "time", clock), mock.patch.object(hds25s, "time", clock), \
                mock.patch.object(hds25s, "HDS25S", lambda ble: make(link=scope, lock=False)), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = adcsweep.main([*args, "--out", str(path)])
        return code, out.getvalue() + err.getvalue(), json.loads(path.read_text()) if path.exists() else None

    def back(self, scope, mode="DMM"):
        self.assertEqual((scope.delays, scope.pattern, scope.set, scope.mode), ((27, 27), False, SETTINGS, mode))

    def test_whole(self):
        scope = Scope()
        handlers = [signal.getsignal(k) for k in adcsweep.SIGNALS]
        code, text, d = self.go(scope, "--note", "cold")
        self.assertEqual(code, 0, text)
        self.back(scope)
        self.assertEqual([signal.getsignal(k) for k in adcsweep.SIGNALS], handlers)
        for a in range(8):
            self.assertIn(f"{a}   {' '.join(CH1[a])}   {' '.join(CH2[a])}", text)
        for ch in ("CH1", "CH2", "both"):
            self.assertRegex(text, rf"{ch}: \d+ of 64 pairs good, the middle 3,3, ")
        self.assertIn("The firmware's 3,3: good", text)
        self.assertEqual((len(d["pairs"]), d["note"], d["ended"]), (64, "cold", "whole"))
        self.assertEqual(d["scope"], {"model": "HDS2202S", "firmware": "0.26.0", "gateware": "1234ABCD"})
        self.assertNotIn("1234567", json.dumps(d))

    def test_refused(self):
        for scope in (Scope("FreeHDS,HDS25S,1,0.26.0"), Scope("OWON,HDS2202S,1,V2.5.1"), Scope(regs={15: 0x0D7F}), Scope(regs={0: 0})):
            code, text, d = self.go(scope)
            self.assertEqual((code, d), (2, None))
            self.assertIn("refused", text)
            self.assertFalse([x for x in scope.sent if not x.endswith("?") and "?" not in x], scope.sent)

    def test_without_a_clock(self):
        scope = Scope()
        scope.no_clock = {0, 9}
        code, text, d = self.go(scope)
        self.assertEqual((code, d["pairs"][0]["ch1"], d["pairs"][9]["ch2"]), (0, None, None))
        self.assertIn("0   x . . 3", text)
        self.back(scope)

    def test_repeat(self):
        scope = Scope()
        code, text, d = self.go(scope, "--pair", "0,4", "--times", "3", "--pause", "20")
        self.assertEqual((code, len(d["pairs"]), "map" in d), (0, 3, False))
        self.assertGreater(d["pairs"][2]["at_s"], 40)
        self.back(scope)

    def test_every_way_out(self):
        def at(scope, where, what):
            seen = []

            def hook(line):
                seen.append(line)
                if sum(x.startswith(where) for x in seen) == 11 and line.startswith(where):
                    scope.out.append(b"late\n")
                    what()
            scope.hook = hook

        def kill(number):
            return lambda: os.kill(os.getpid(), number)

        def broken():
            raise adcsweep.ERR("no reply")

        for where in (":DEBug:ADC:LANes?", ":DEBug:ADC:DELays ", "SING"):
            for what in (kill(signal.SIGINT), kill(signal.SIGTERM), broken):
                scope = Scope()
                at(scope, where, what)
                code, text, d = self.go(scope)
                self.assertEqual((code, len(d["pairs"]) > 3), (1, True), text)
                self.assertIn("ended early", text)
                self.back(scope)
        scope = Scope()  # a second Ctrl-C during the clean-up, of a run that ended by itself
        scope.hook = lambda line: line == ":DEBug:ADC:END" and len(scope.sent) > 50 and kill(signal.SIGINT)()
        self.assertEqual(self.go(scope, "--pair", "1,1")[0], 0)
        self.back(scope)

    def test_usb_gone(self):
        scope = Scope()

        def hook(line):
            if len(scope.sent) > 300:
                raise hds25s.usb.core.USBError("No such device")
        scope.hook = hook
        code, text, d = self.go(scope)
        self.assertEqual(code, 1)
        self.assertIn("switch the scope off and on", text)
        self.assertTrue(d["pairs"])

    def test_middle(self):
        every = {(a, b) for a in range(8) for b in range(8)}
        self.assertEqual(adcsweep.middle(every)[0], (3, 3))
        self.assertEqual(adcsweep.middle({(6, 6), (7, 6), (6, 7), (7, 7), (5, 6), (6, 5)})[0], (6, 6))
        self.assertIsNone(adcsweep.middle(set()))


if __name__ == "__main__":
    unittest.main()
