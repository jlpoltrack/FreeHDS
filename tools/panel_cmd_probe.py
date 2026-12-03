#!/usr/bin/env python3
"""Which of the web panel's queries (panel/src) the scope answers: each query once, its reply and the error it left.

    panel_cmd_probe.py [--ble [NAME]] [--dmm]

Queries only: nothing is set. Binary replies are read as IEEE blocks and shown by length. --dmm also asks the meter's
queries (the scope screen stays up otherwise). Run in Tools-Bench's venv with the scope on the open firmware.
"""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

SCOPE = """*IDN? SYST:CAP? SYST:MODE? SYST:REM? SYST:PAR? SYST:PERF? SYST:MEM? SYST:CLOC:MODE? SYST:CAL:FACT?
ACQ:STAT? ACQ:SETT? ACQ:SRAT? ACQ:MDEP? ACQ:ROLL? ACQ:INT? ACQ:INT:STAT? ACQ:PROG?
TIM:SCAL? TIM:OFFS? TRIG:STAT? TRIG:SWE? TRIG:MODE? TRIG:POS? TRIG:WHEN? TRIG:EDGE:SOUR? TRIG:EDGE:SLOP?
TRIG:EDGE:LEV? TRIG:EDGE:NREJ? TRIG:LEV:HIGH? TRIG:LEV:LOW? TRIG:TIME:LOW? TRIG:TIME:UPP?
CHAN1:DISP? CHAN1:SCAL? CHAN1:OFFS? CHAN1:COUP? CHAN1:PROB? CHAN2:DISP? CHAN2:SCAL?
WAV:PRE? WAV:SEQ? WAV:VIEW? WAV:MEAS? MEAS:FCNT:QUAL? DEC:STAT? DEC:RES?
SOUR:FUNC? SOUR:FREQ? SOUR:PULS:DCYC? SOUR:LEV:HIGH? SOUR:LEV:LOW? SOUR:LEV:PROF? SOUR:SQU:DRIV? SOUR:VOLT?
OUTP? OUTP:STAR? *OPC?""".split()
BINARY = ["WAV:DATA?", "WAV:FRAM?", "DEC:DATA?", 'MMEM:CAT? "SCREEN",0']
DMM = """SYST:DMM:RES? SYST:DMM:RANG:LIST? SYST:DMM:HOLD? SYST:DMM:HOLD:MODE? SYST:DMM:REL? SYST:DMM:TEMP:TYPE?
SYST:DMM:TEMP:CJUN? SYST:DMM:TEMP:UNIT? DMM:FUNC? FUNC? MEAS?""".split()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ble", nargs="?", const="HDS25S", help="through the BLE bridge (its name, default HDS25S)")
    ap.add_argument("--dmm", action="store_true", help="also the meter's queries (switches to the meter and back)")
    a = ap.parse_args()
    sys.path.append(str(HERE.parents[1] / "Tools-Bench" / "hds25s" / "tools"))
    import hds25s  # noqa: E402
    s = hds25s.HDS25S(ble=a.ble) if a.ble else hds25s.HDS25S()
    while not s.query("SYST:ERR?").startswith("0"):  # an older session's errors
        pass

    def one(q, binary=False):
        try:
            r = f"<{len(s.query_ieee(q, 5000))} bytes>" if binary else s.query(q)[:90]
        except Exception as e:  # noqa: BLE001 - a probe reports every failure and goes on
            r = f"<{type(e).__name__}: {e}>"
            s.wake()
        e = s.query("SYST:ERR?")
        print(f"{'ok  ' if e.startswith('0') else 'ERR '} {q:24} {r}   [{e}]")

    for q in SCOPE:
        one(q)
    for q in BINARY:
        one(q, True)
    if a.dmm:
        start = s.query("SYST:MODE?")
        s.write("SYST:MODE DMM")
        for q in DMM:
            one(q)
        s.write(f"SYST:MODE {start}")


if __name__ == "__main__":
    main()
