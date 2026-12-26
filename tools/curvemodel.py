#!/usr/bin/env python3
"""The MCU's sin(x)/x curve in a built image, emulated: the instructions the host tests don't have, and its time.

    uv run --no-project --with unicorn==2.1.3 --with pyelftools --with capstone tools/curvemodel.py build/app.elf

First sinc.c's filter against its table one product at a time (gateware/tools/sinc_coef.py), every phase, points at even and
odd addresses, random and at the range's ends: exit 1 on any difference. Then the scope's own backend on made-up registers of
an image of ours, a stopped record at several scales: what the poll that draws the curve takes more than an idle one, by
cyclemodel.py's cycle counts (some per cent low: its docstring). Last, captures that write over the record during its read:
how long the next one is made to wait (ACQ_CMD 8 to its next write). docs/hds2202s-curve.md has the figures.
"""
import math
import pathlib
import random
import struct
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "gateware/tools"))
import cyclemodel as cm  # noqa: E402
import sinc_coef  # noqa: E402
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE  # noqa: E402

FEATURES = 0x0FFF                   # an image of ours for the other models
ID = {0x00: 0x4648, 0x04: 0x4453, 0x05: 1, 0x08: 3, 0x0F: FEATURES, 0x49: 1}
SINC_ONE, NONE = 1 << 18, (-32768, 32767)


class Scope(cm.Timed):
    """The image with an FPGA that answers as ours: its IDs, a record that is there as soon as it is started, and its words."""
    def __init__(self, elf: pathlib.Path):
        super().__init__(elf)
        self.regs, self.rec, self.pos, self.writes, self.un = dict(ID), [0] * 32768, 0, 0, 0
        self.records, self.since, self.waits = None, None, []  # captures done, when set each look finds more; the waits, us
        self.uc.hook_add(UC_HOOK_MEM_READ, self._read, begin=0x60000000, end=0x61FFFFFF)
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self._reg, begin=0x60000000, end=0x61FFFFFF)
        self.uc.hook_add(UC_HOOK_MEM_READ, self._unaligned, begin=0x20000000, end=0x2000FFFF)

    def _read(self, uc, _access, addr, _size, _value, _data):
        r = (addr - 0x60000000) >> 17
        if r == 0x71:
            v, self.pos = self.rec[self.pos & 0x7FFF], self.pos + 1
        elif r == 0x1A:                     # ACQ_STATUS: done, a real trigger's record ready
            v = 5 | 8 | 0x10 if self.regs.get(0x10, 0) & 1 else 0
        else:
            v = self.regs.get(r, 0)
        if self.records is not None:
            if r in (0x19, 0x24) and self.since is None:
                self.records += 50
            v = {0x19: self.records, 0x1A: 1, 0x24: 0x102, 0x2A: self.records, 0x2B: self.records >> 16}.get(r, v)
        uc.mem_write(addr, struct.pack("<H", v & 0xFFFF))

    def _reg(self, _uc, _access, addr, _size, value, _data):
        r = (addr - 0x60000000) >> 17
        self.writes += r == 0xDB
        if r == 0x10 and self.since is not None:
            self.waits.append(self.us() - self.since)
        if r == 0x10:
            self.since = self.us() if value & 8 else None
        if r == 0x70:
            self.pos = value & 0x7FFF
        elif r not in ID:
            self.regs[r] = value & 0xFFFF

    def _unaligned(self, _uc, _access, addr, size, _value, _data):
        self.un += self.on and size == 4 and addr & 3 != 0

    def us(self) -> float:
        return (self.code + self.taken * cm.REFILL + self.slow * cm.SLOW_WORD + self.bus * cm.BUS_HALF + self.un) / cm.MHZ

    def timed(self, fn: str, *args) -> float:
        """fn's time in ms."""
        self.clear()
        self.un, self.on, self.writes = 0, True, 0
        self.call(fn, 5_000_000, args)
        self.on = False
        return self.us() / 1000


def filter_check(m: Scope) -> int:
    """sinc_columns' spans against the table; the number that differ."""
    table, rnd, bad, n = sinc_coef.table(), random.Random(1), 0, 0
    pts, out = 0x20000000 + 0xF000 - 4096, 0x20000000 + 0xF000
    if pts < m.sym["_edata"] if "_edata" in m.sym else False:
        sys.exit("the image's statics reach the emulator's buffers")
    for k in range(480):
        p = [rnd.randint(-32768, 32767) if k % 3 else rnd.choice((-32768, 32767)) for _ in range(64)]
        at = pts + 2 * (k & 1)
        m.uc.mem_write(at, struct.pack("<64h", *p))
        first, step = rnd.randrange(SINC_ONE), rnd.randrange(1, 65537)
        m.uc.mem_write(0x2000FF00, struct.pack("<3I", 40 * SINC_ONE, out, 10))       # the fifth argument on, for the copy below
        m.columns(at, first, step, out)
        got = struct.unpack("<20h", bytes(m.uc.mem_read(out, 40)))
        for c in range(10):
            vals = []
            for j in range(4 * c, 4 * c + 5):
                a = first + j * step
                row = table[a >> 12 & 63]
                s = sum(w * p[(a >> 18) + i] for i, w in enumerate(row))
                vals.append(max(-32768, min(32767, (s + 256) >> 9)))
            bad += got[2 * c:2 * c + 2] != (max(vals), min(vals))
            n += 1
    print(f"the filter: {n} columns of 5 values, {bad} not as its table one product at a time")
    return bad


def columns(self, p, at, step, out):
    """sinc_columns(p, at, step, 0, 40 points, out, 10): three of its arguments on the stack."""
    uc = self.uc
    sp = 0x20010000 - 32
    uc.mem_write(sp, struct.pack("<3I", 40 * SINC_ONE, out, 10))
    uc.reg_write(cm.rt.UC_ARM_REG_SP, sp)
    uc.reg_write(cm.rt.UC_ARM_REG_LR, cm.rt.RET | 1)
    for i, v in enumerate((p, at, step, 0)):
        uc.reg_write(cm.rt.UC_ARM_REG_R0 + i, v & 0xFFFFFFFF)
    uc.emu_start(self.sym["sinc_columns"] | 1, cm.rt.RET, count=200000)


Scope.columns = columns


def times(m: Scope) -> None:
    for fn in ("board_power_hold", "log_init", "board_tick_start", "fpga_bus_init", "lcd_init"):
        m.call(fn, 20_000_000, tick=20000)
    m.call("scope_hw_choose", 100000, (0,))
    m.call("scope_init", 20_000_000, tick=20000)
    m.call("scope_settled", 100000)
    m.regs[0xD0] = 0x40
    m.call("scope_curve_force", 100000, (1,))
    m.call("scope_ref_left", 100000)            # no reference is shown
    m.call("scope_set_vernier", 100000, (1,))
    status = 0x2000F800
    print("points a column   one channel, ms   two channels, ms   (the readout of a channel, ms)")
    for points in (0.05, 0.1, 0.2, 0.5, 1.0):
        line = []
        for two in (0, 1):
            for i in range(32768):
                f = 0.09 if two else 0.045
                v = [int(100 * math.sin(2 * math.pi * f * (2 * i + k if not two else i * (1 + k / 3))) + random.gauss(0, 1.5)) & 255
                     for k in (0, 1)]
                m.rec[i] = v[0] | v[1] << 8
            m.call("scope_set_display", 1_000_000, (2, two))
            m.call("scope_set_timebase", 1_000_000, (m.call("timebase_of_ns", 100000, (100, 0)),))
            m.call("scope_set_sweep", 1_000_000, (2,))
            for _ in range(8):              # the front end's settling, the capture, its record
                m.ms(m.millis() + 200)
                m.call("scope_poll", 5_000_000, tick=20000)
            m.call("scope_set_timebase", 1_000_000, (m.call("timebase_of_ns", 100000, (round(points * (200 if two else 100)), 0)),))
            drew = m.timed("scope_poll")
            words = m.writes
            idle = m.timed("scope_poll")
            if words != 300 * (two + 1) or m.writes:
                sys.exit(f"{points} points a column, {two + 1} channels: {words} slot words, then {m.writes}")
            read = m.timed("scope_read_screen", 1, status, 600)
            line += [drew - idle, read]
        print(f"{points:12.2f} {line[0]:18.2f} {line[2]:18.2f} {line[1]:18.2f} {line[3]:.2f}")


def waits(m: Scope) -> None:
    for i, v in enumerate((0, 0, 0, 0, 0, 0, 0x40, 0)):  # a segment's entry: its first word 0, its trigger where planned
        m.rec[0x7FF0 + i] = v
    m.records = 0
    print("the next capture's wait, us: running, then 2 segments; a picture, a readout of one channel")
    for two, ns in ((0, 20), (0, 100), (1, 20), (1, 200)):  # as the HDS2202S's 5 and 25 ns/div: 0.2 and 1 point a column
        line = []
        for segs in (0, 1):
            m.call("scope_set_display", 1_000_000, (2, two))
            m.call("scope_set_timebase", 1_000_000, (m.call("timebase_of_ns", 100000, (ns, 0)),))
            m.call("scope_set_sweep", 1_000_000, (0,))
            m.call("scope_set_segments_n", 1_000_000, (0,))
            m.call("scope_set_segments", 1_000_000, (segs,))
            m.call("scope_run", 5_000_000, (1,), tick=20000)
            for _ in range(6):
                m.ms(m.millis() + 200)
                m.call("scope_poll", 5_000_000, tick=20000)
            for fn, args in (("scope_poll", ()), ("scope_read_screen", (1, 0x2000F800, 600))):
                m.ms(m.millis() + 200)
                m.waits.clear()
                took = m.timed(fn, *args)
                if len(m.waits) != 1:
                    sys.exit(f"{fn}: {len(m.waits)} waits, not one")
                line.append(f"{m.waits[0]:5.0f} of {1000 * took:5.0f}")
        print(f"{two + 1} channels, {ns:3} ns/div: " + "   ".join(line))


def main() -> int:
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    m = Scope(pathlib.Path(sys.argv[1]))
    bad = filter_check(m)
    times(m)
    waits(m)
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
