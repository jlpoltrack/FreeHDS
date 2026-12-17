#!/usr/bin/env python3
"""The pin mapping on the scope (docs/gateware-pinmap.md): start the MCU's program over SWD, or read its result.

    python3 tools/re/pinmap.py decode RESULT.bin [--csv FILE]
    python3 tools/re/pinmap.py run [--out RESULT.bin]    # needs build/pinmap/pinmap.elf and the mapping gateware loaded

run writes RAM only, no flash; the program itself refuses when other gateware answers on the bus. Never tried on a
scope yet. Afterwards hold the power key 1 s to switch off.
"""
import argparse
import csv
import pathlib
import struct
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "gateware/pinmap"), str(pathlib.Path(__file__).resolve().parent)]
import balls  # noqa: E402
import mcuflash  # noqa: E402

MAGIC, HZ = 0x31504D46, 120e6
STATES = {0: "never started", 1: "still running", 2: "no answer", 3: "done", 4: "the MCU does not run at 120 MHz",
          5: "other gateware is loaded: nothing was sent"}
LINES = [f"D{i}" for i in range(16)] + [f"A{i}" for i in range(16, 24)] + ["NE", "NOE", "NWE"]
MCU = ("PD14 PD15 PD0 PD1 PE7 PE8 PE9 PE10 PE11 PE12 PE13 PE14 PE15 PD8 PD9 PD10 "
       "PD11 PD12 PD13 PE3 PE4 PE5 PE6 PE2 PD7 PD4 PD5").split()
RESULT, STACK = 0x20004000, 0x2000C000          # gateware/pinmap/mcu/ram.ld
HEAD, COUNTS = 11 + 27, 200                     # words before the survey, its entries (pinmap.h pm_result_t)
SIZE = 4 * (HEAD + 4 * COUNTS + 2 + 16)


def decode(data, csv_path):
    w = struct.unpack_from(f"<{SIZE // 4}I", data)
    if w[0] != MAGIC or w[1] not in (0, SIZE):
        print("not a result of this version's program")
        return 1
    state, dead = w[2], w[4]
    print(f"{STATES.get(state, state)} after {w[3]} rounds")
    if state != 3:
        return 1
    names = balls.balls()
    if dead:
        print("data lines without an answer: " + " ".join(LINES[i] for i in range(16) if dead >> i & 1)
              + ", so nothing was counted")
    ok = w[9] == w[10] == 0
    print(f"checks through the lines found: {w[9]} address and {w[10]} data errors")
    rows = []
    for i, m in enumerate(w[11:HEAD]):
        low, high = m & 0xFF, m >> 8                    # the number comes in both bytes: take each bit where its line lives
        ball = (low & ~dead) | (high & dead & 0xFF)
        sure = not dead & dead >> 8 & 0xFF
        name = names[ball] if sure and ball < len(names) else "?"
        note = "more than one ball" if w[8] >> i & 1 and not (dead | dead << 16) >> i & 1 else ""
        if name not in balls.TWO_WAY:
            note = (note + "; " if note else "") + "not among the likely bus balls"
        ok &= name != "?"
        rows.append((LINES[i], MCU[i], name, note))
        print(f"  {LINES[i]:4} {MCU[i]:5} {name:4} {note}")
    if not dead:
        counts = [w[HEAD + 4 * i:HEAD + 4 * i + 4] for i in range(len(names))]
        hz = sum(c[1] for c in counts) / sum(c[0] for c in counts) * HZ
        print(f"FPGA clock {hz / 1e6:.2f} MHz (oscillator {hz / 1e6 * 4:.0f})")
        bus = {r[2] for r in rows}
        for name, (cycles, clocks, highs, falls) in zip(names, counts):
            if name not in bus and (falls or highs != clocks):
                print(f"  {name:4} {falls / cycles * HZ / 1e6:8.3f} MHz, high {highs / clocks:4.0%}"
                      + ("  at most; faster signals fold down" if falls > clocks * 0.4 else ""))
        at = HEAD + 4 * COUNTS
        n = w[at]
        print(f"writes at full speed: {'arrived' if w[at + 1] == 0x5AA5 else 'LOST'}")
        ok &= w[at + 1] == 0x5AA5
        for k, what in enumerate(("read, NE", "read, NOE", "write, NE", "write, NWE")):
            cycles, clocks, highs, _ = w[at + 2 + 4 * k:at + 6 + 4 * k]
            print(f"  {what:10} low {(clocks - highs) / clocks * cycles / HZ * 1e9 / n:6.1f} ns")
    if csv_path:
        with open(csv_path, "w", newline="") as f:
            csv.writer(f).writerows([("line", "mcu pin", "ball", "note"), *rows])
    return not ok


def run(args):
    elf = pathlib.Path(args.elf).resolve()
    entry = struct.unpack_from("<I", elf.read_bytes(), 24)[0]
    out = pathlib.Path(args.out).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    out.unlink(missing_ok=True)
    # A core-only reset as in mcuflash: clocks and GPIO stay. DMA off first, or it writes into the program
    script = mcuflash.SESSION.format(speed=args.speed) + mcuflash.CHECK_MODEL + f"""hold_power
reset halt
hold_power
feed
mww 0x40021014 [expr {{[lindex [read_memory 0x40021014 32 1] 0] & ~3}}]
load_image {{{elf}}} 0 elf
verify_image {{{elf}}} 0 elf
mww {RESULT + 8:#x} 0
reg primask 1
reg xpsr 0x01000000
reg sp {STACK:#x}
reg pc {entry & ~1:#x}
resume
for {{set i 0}} {{$i < 200}} {{incr i}} {{
  sleep 50
  if {{[lindex [read_memory {RESULT + 8:#x} 32 1] 0] > 1}} {{ break }}
}}
dump_image {{{out}}} {RESULT:#x} {SIZE:#x}
shutdown
"""
    proc = subprocess.run(["openocd", "-f", args.interface, "-c", script], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, timeout=120)
    if proc.returncode or not out.exists():
        print(proc.stdout + "FAIL: no result")
        return 1
    return decode(out.read_bytes(), args.csv)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("decode")
    d.add_argument("result")
    r = sub.add_parser("run")
    r.add_argument("--elf", default=str(ROOT / "build/pinmap/pinmap.elf"))
    r.add_argument("--out", default=str(ROOT / "out/pinmap/result.bin"))
    r.add_argument("--interface", default="interface/cmsis-dap.cfg")
    r.add_argument("--speed", type=int, default=500)
    for p in (d, r):
        p.add_argument("--csv")
    a = ap.parse_args()
    return run(a) if a.cmd == "run" else decode(pathlib.Path(a.result).read_bytes(), a.csv)


if __name__ == "__main__":
    sys.exit(main())
