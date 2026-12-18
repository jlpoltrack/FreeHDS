#!/usr/bin/env python3
"""The front end's balls of an Owon image against FreeHDS's gateware, by running the image's traced logic.

    python3 tools/re/fabric/stockfront.py IMAGE MAP

For every value of stock's 58 (gain codes) and 29 (coupling), also with the relay pulse's AE and 7F held at 1: the
balls a few clocks after the write, against what gateware/rtl/front_end.v drives for the same value in FE_LINES
(docs/gateware-registers.md). 2A (attenuators) and 2E (bandwidth limits) sit in the pads' own registers, which the
simulator doesn't play: for them, each ball's data bit and that a register's two balls share one write clock. Prints
the differences; exit 1 if any.
"""
import sys

from stocknums import Stock

# ball: (stock's register, its bit; ours, from the same value)
BALLS = {"L4": (0x58, 0), "L3": (0x58, 1), "M4": (0x58, 2), "F4": (0x58, 3), "F3": (0x58, 4), "E3": (0x58, 5),
         "N1": (0x29, 0), "B3": (0x29, 2)}
VALUES = {0x58: range(64), 0x29: range(16)}
PADS = {0x2A: ("K3", "C3"), 0x2E: ("M3", "D3")}         # bits 0 and 1 in pad registers


def ours(index, value, ball):
    """front_end.v: pin_gain = FE_LINES 5:0 (stock's 58), pin_dc = bits 8 and 10 (29's bits 0 and 2 at 8): each ball
    the stock register's bit."""
    reg, bit = BALLS[ball]
    return value >> bit & 1 if reg == index else None


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    k = Stock(*sys.argv[1:])
    pins = {b: k.pin(b) for b in BALLS}
    s = k.sim(list(pins.values()), "gclk11")
    start = {b: s.value(g) for b, g in pins.items()}
    print("after configuration:", " ".join(f"{b}={v}" for b, v in start.items()))
    bad = [f"{b} is {v} after configuration, ours 0" for b, v in start.items() if v]
    checked = 0
    for pulse in (0, 1):
        for index, values in VALUES.items():
            for v in values:
                s = k.sim(list(pins.values()), "gclk11")
                k.write(s, 0xAE, pulse)
                k.write(s, 0x7F, pulse)
                k.write(s, index, v)
                for _ in range(8):
                    s.step()
                for b, g in pins.items():
                    want = ours(index, v, b)
                    got = s.value(g)
                    if want is None:
                        want = start[b]         # another register's ball keeps its level
                    checked += 1
                    if got != want:
                        bad.append(f"{index:02X} = {v:#x}, AE/7F {pulse}: {b} {got}, ours {want}")
    for index, balls in PADS.items():                   # FE_ATT 1:0 and FE_LINES 13:12 hold the same bits
        srcs = [k.t.name(k.pin(b)) for b in balls]
        clocks = {k.t.name(k.t.pad_clock(b)) for b in balls}
        print(f"{index:02X}: {', '.join(f'{b} = {d}' for b, d in zip(balls, srcs))} in pad registers on {clocks}")
        if srcs != ["D0", "D1"] or len(clocks) != 1:
            bad.append(f"{index:02X}'s balls take {srcs} on {clocks}, not D0 and D1 on one write clock")
    print(f"{checked} ball levels compared, {len(bad)} differ")
    for line in bad[:40]:
        print("  " + line)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
