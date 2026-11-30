#!/usr/bin/env python3
"""Emulates app.elf (Cortex-M4, unicorn) and lists every peripheral and FPGA write it makes; with two ELFs,
compares them. For refactors that must leave hardware behaviour alone (e.g. a driver swap).

    uv run --no-project --with unicorn --with pyelftools tools/regtrace.py OLD.elf [NEW.elf]
        [--flash ../Tools-Bench/hds25s/out/firmware/gd32f303-flash-a.bin] [-v]

Scenarios: "boot" runs reset_handler until the cap (no interrupts, millis stays 0, so it stops in the first
wait on time); "drivers" calls the init functions, keys_tick x20, usb_poll at 1000 ms and board_power_off.
"Effective" writes leave out stores that rewrite a plain register's current value. No hardware is touched.
"""
import argparse
import difflib
import pathlib
import sys

from elftools.elf.elffile import ELFFile
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc, UcError
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP

ROOT = pathlib.Path(__file__).resolve().parent.parent
RET = 0x30000000  # return pad: functions called with LR here stop the run
CFG0_120MHZ = 0x0021040A  # as the bootloader leaves it: PLL from 12 MHz HXTAL x10, APB1 /2
REGS = {
    0x40021000: "RCU_CTL", 0x40021004: "RCU_CFG0", 0x4002100C: "RCU_APB2RST", 0x40021010: "RCU_APB1RST",
    0x40021014: "RCU_AHBEN", 0x40021018: "RCU_APB2EN", 0x4002101C: "RCU_APB1EN", 0x40021024: "RCU_RSTSCK",
    0x4002102C: "RCU_CFG1", 0x40003000: "FWDGT_CTL", 0xA0000000: "EXMC_SNCTL0", 0xA0000004: "EXMC_SNTCFG0",
    0xA0000104: "EXMC_SNWTCFG0", 0xE000E010: "SYST_CTRL", 0xE000E014: "SYST_LOAD", 0xE000E018: "SYST_VAL",
    0xE000ED04: "SCB_ICSR", 0xE000ED08: "SCB_VTOR", 0xE000ED20: "SCB_SHPR3", 0xE000ED88: "SCB_CPACR",
}
for _n, _b in zip("ABCDE", range(0x40010800, 0x40011C00, 0x400)):
    REGS.update({_b: f"GPIO{_n}_CTL0", _b + 4: f"GPIO{_n}_CTL1", _b + 0x10: f"GPIO{_n}_BOP",
                 _b + 0x14: f"GPIO{_n}_BC"})
for _n, _b in (("USART0", 0x40013800), ("USART1", 0x40004400)):
    REGS.update({_b + 4: f"{_n}_DATA", _b + 8: f"{_n}_BAUD", _b + 0xC: f"{_n}_CTL0"})
for _i in range(8):
    REGS.update({0xE000E100 + 4 * _i: f"NVIC_ISER{_i}", 0xE000E180 + 4 * _i: f"NVIC_ICER{_i}",
                 0xE000E280 + 4 * _i: f"NVIC_ICPR{_i}"})
ACTION = {a for a, n in REGS.items() if n.endswith(("_BOP", "_BC", "_DATA", "FWDGT_CTL", "ICSR"))
          or n.startswith(("NVIC_", "SYST_VAL"))}


def name(addr: int) -> str:
    if 0x60000000 <= addr < 0x62000000:
        return f"FPGA[{(addr - 0x60000000) >> 17:02X}]"
    base = addr & ~3
    return REGS.get(base, f"{base:08X}") + (f"+{addr - base}" if addr != base else "")


class Machine:
    def __init__(self, elf_path: pathlib.Path, flash: pathlib.Path | None):
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        for base, size in ((0x08000000, 0x80000), (0x20000000, 0x10000), (0x40000000, 0x30000),
                           (0x60000000, 0x2000000), (0xA0000000, 0x1000), (0xE0000000, 0x100000),
                           (RET, 0x1000), (0x1FFFF000, 0x1000)):  # last: unique ID, read by usb.c
            uc.mem_map(base, size)
        if flash:
            uc.mem_write(0x08000000, flash.read_bytes())  # the unit's record at 0x0807D800 (scope.c reads it)
        with elf_path.open("rb") as f:
            elf = ELFFile(f)
            for seg in elf.iter_segments():
                if seg["p_type"] == "PT_LOAD" and seg["p_filesz"]:
                    uc.mem_write(seg["p_paddr"], seg.data())
                    uc.mem_write(seg["p_vaddr"], seg.data())  # .data ready for direct calls
            self.sym = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
                        if s.name and s["st_info"]["type"] in ("STT_FUNC", "STT_OBJECT")}
        w = lambda a, v: uc.mem_write(a, v.to_bytes(4, "little"))
        w(0x40021004, CFG0_120MHZ)
        w(0x40021014, 0x14)
        w(0x40021024, 0x0C000000)
        for b in range(0x40010800, 0x40011C00, 0x400):
            w(b, 0x44444444)
            w(b + 4, 0x44444444)
            w(b + 8, 0xFFFF if b in (0x40011000, 0x40011800) else 0)  # keys idle high, power key low
        w(0x40010C00, 0x44484444)
        w(0x40010804, 0x88844444)
        for b in (0x40013800, 0x40004400):
            w(b, 0xC0)  # STAT0: TBE, TC
        uc.mem_write(0x60000000 + (0x49 << 17), (1).to_bytes(2, "little"))  # FPGA ready
        uc.mem_write(RET, b"\xfe\xe7")
        self.trace = []
        uc.hook_add(UC_HOOK_MEM_WRITE, self._write, begin=0x40000000, end=0xFFFFFFFF)

    def _write(self, uc, _access, addr, size, value, _data):
        old = int.from_bytes(uc.mem_read(addr, size), "little")
        self.trace.append((addr, size, value & ((1 << 8 * size) - 1), old))

    def call(self, fn: str, cap: int) -> None:
        if fn not in self.sym:
            self.trace.append((0, -1, 0, 0))  # absent from this image (meter_init before the merged image)
            return
        self.uc.reg_write(UC_ARM_REG_SP, 0x20010000)
        self.uc.reg_write(UC_ARM_REG_LR, RET | 1)
        try:
            self.uc.emu_start(self.sym[fn] | 1, RET, count=cap)
        except UcError as e:
            pc = self.uc.reg_read(UC_ARM_REG_PC)
            self.trace.append((0, 0, 0, 0))
            print(f"  {fn}: {e} at {pc:08X}", file=sys.stderr)

    def text(self, sym: str, length_sym: str) -> str:
        n = int.from_bytes(self.uc.mem_read(self.sym[length_sym], 4), "little")
        return bytes(self.uc.mem_read(self.sym[sym], min(n, 2048))).decode(errors="replace")


def run(elf: pathlib.Path, flash: pathlib.Path | None, cap: int):
    out = {}
    m = Machine(elf, flash)
    m.call("reset_handler", cap)
    out["boot"] = (m.trace, m.text("ring", "head"))
    m = Machine(elf, flash)
    for fn in ("board_power_hold", "board_watchdog_feed", "log_init", "keys_init", "board_tick_start",
               "fpga_bus_init", "meter_init", "usb_init"):
        m.call(fn, 2_000_000)
    for _ in range(20):
        m.call("keys_tick", 100_000)
    m.call("board_power_key", 1000)
    m.uc.mem_write(m.sym["millis"], (1000).to_bytes(4, "little"))
    m.call("usb_poll", 100_000)
    m.call("board_power_off", 200)
    out["drivers"] = (m.trace, "")
    return out


def lines(trace, effective: bool) -> list[str]:
    res, prev = [], None
    for addr, size, val, old in trace:
        if (addr, size, val) == prev:
            continue  # repeats in a loop (watchdog feeds, polls): the count depends on code speed
        prev = (addr, size, val)
        if effective and addr & ~3 not in ACTION and not 0x60000000 <= addr < 0x62000000 and val == old:
            continue
        res.append(f"{name(addr):16} {val:0{2 * size}X}" if size > 0 else
                   "<function not linked>" if size else "<emulation error>")
    return res


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("elf", type=pathlib.Path, nargs="+")
    ap.add_argument("--flash", type=pathlib.Path,
                    default=ROOT.parent / "Tools-Bench/hds25s/out/firmware/gd32f303-flash-a.bin")
    ap.add_argument("--cap", type=int, default=20_000_000, help="instructions for the boot scenario")
    ap.add_argument("-v", action="store_true", help="print the traces")
    args = ap.parse_args()
    flash = args.flash if args.flash.exists() else None
    runs = [run(e, flash, args.cap) for e in args.elf]
    bad = 0
    for sc in runs[0]:
        for eff in (False, True):
            ls = [lines(r[sc][0], eff) for r in runs]
            kind = "effective" if eff else "all"
            print(f"{sc}, {kind} writes: " + ", ".join(str(len(x)) for x in ls))
            if args.v or len(ls) == 1:
                print("\n".join("  " + x for x in ls[0]))
            if len(ls) == 2 and ls[0] != ls[1]:
                bad += eff
                for d in difflib.unified_diff(ls[0], ls[1], "old", "new", n=2, lineterm=""):
                    print("  " + d)
        logs = [r[sc][1] for r in runs]
        if logs[0]:
            print(f"{sc} log ({'same' if len(set(logs)) == 1 else 'DIFFERS'}):")
            for lg in logs if len(set(logs)) > 1 else logs[:1]:
                print("".join("  " + x + "\n" for x in lg.splitlines()), end="")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
