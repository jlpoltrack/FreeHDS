#!/usr/bin/env python3
"""The mapping gateware's balls: number to name, and TD's pin file for them.

Ball numbers 0-26 are the likely bus balls (docs/gateware.md "Stock's I/O table"), the only ones with an output driver;
the rest are inputs. Configuration and JTAG balls are left out.
"""
import json
import pathlib

DB = pathlib.Path(__file__).resolve().parents[2] / "tools/re/fpgaio-db.json"
TWO_WAY = "A11 A12 A13 A14 B12 B14 B15 B16 C10 C11 C13 C15 C16 E10 E16 F15 D11 D12 D14 D16 E11 E13 E15 F13 F14 G14 H13".split()
NEVER = {"R3"}          # INIT_B, beside the configuration balls the database refuses


def balls():
    db = json.loads(DB.read_text())
    usable = {b for b in db["balls"] if b not in db["refused"]} - NEVER
    assert set(TWO_WAY) <= usable and len(set(TWO_WAY)) == 27
    return TWO_WAY + sorted(usable - set(TWO_WAY), key=lambda b: (b[0], int(b[1:])))


def pin_file():
    """Every ball 3.3 V with the weak pull-up that unused and unconfigured balls have too."""
    names = [f"bus[{i}]" for i in range(27)] + [f"other[{i}]" for i in range(len(balls()) - 27)]
    return "".join(f"set_pin_assignment {{ {n} }} {{ LOCATION = {b}; IOSTANDARD = LVCMOS33; PULLTYPE = PULLUP; }}\n"
                   for n, b in zip(names, balls()))


if __name__ == "__main__":
    for i, b in enumerate(balls()):
        print(i, b)
