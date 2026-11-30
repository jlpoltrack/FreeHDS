#!/usr/bin/env python3
"""Write the HDS25S GD32F303's internal flash over SWD, inside the app range only.

  selftest [--page ADDR]: on a blank page, program a pattern, verify, erase, verify blank. Drives the FMC
                          registers directly (no code on the target), so the stock firmware resumes afterwards.
  restore-app IMAGE:      write the app range (0x0800C800-0x0807CFFF) from a full 512 KB dump, verify it, reset.
                          First checks what is there; --force writes even when it differs from IMAGE.
  write-app BIN:          erase the app range and write OpenScopemeter's install.bin (stage 0, loader slots A and B,
                          main image, commit record), verify it, reset. Anything else is refused.
  hold-power:             with the power key held, halt the MCU and drive PA1 (power hold) high.

Refuses any page outside 0x0800C800-0x0807CFFF: the Owon bootloader and the per-unit pages
(0x0807D000-0x0807FFFF) are never written (docs/plan-open-firmware.md).
"""
import argparse
import hashlib
import struct
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / "out" / "firmware" / "restore"
FLASH = 0x08000000
APP_START, APP_END = 0x0800C800, 0x0807D000  # end exclusive
# The layout, repeated from src/layout.h (tools/check_layout.py compares them):
# stage 0 where Owon's bootloader jumps, loader slots A and B, then the main image
STAGE0_BASE = 0x0800C800
STAGE0_SIZE = 0x800
SLOT_SIZE = 0xC000
SLOT_A_BASE = STAGE0_BASE + STAGE0_SIZE
SLOT_B_BASE = SLOT_A_BASE + SLOT_SIZE
SLOT_IMAGE_MAX = SLOT_SIZE - 0x800
SLOT_HEADER_OFF = SLOT_IMAGE_MAX
LOADER_TAG_OFF = 0x100
SLOT_MAGIC, LOADER_TAG_MAGIC, COMMIT_MAGIC = 0x4F534C53, 0x4F534C54, 0x4F53434C
APP_BASE = SLOT_B_BASE + SLOT_SIZE
SETTINGS_BASE = 0x0807B800
COMMIT_PAGE = 0x0807C800
APP_MAX = SETTINGS_BASE - APP_BASE
FLASH_END = APP_END
# OpenScopemeter's settings live at 0x0807B800-0x0807C7FF: write-app (and selftest's default page) clear them,
# so its stored settings go back to defaults; oscupdate.py updates leave them alone
PAGE = 0x800
CHUNK = 0x8000  # programmed per algorithm run; the watchdog is fed between chunks (19 s timeout)
FMC = 0x40022000  # KEY0 +0x04, STAT0 +0x0C, CTL0 +0x10, ADDR0 +0x14
PATTERN = [0x1234, 0x5678, 0x9ABC, 0xDEF0, 0x0F0F, 0xA55A, 0x0000, 0xFFFE]

PREAMBLE = """transport select swd
adapter speed {speed}
swd newdap chip cpu -enable
dap create chip.dap -chain-position chip.cpu
target create chip.cpu cortex_m -dap chip.dap
gdb_port disabled
tcl_port disabled
telnet_port disabled
init
halt
# FWDGT_HOLD: freeze the watchdog while halted
mww 0xE0042004 [expr {{[lindex [read_memory 0xE0042004 32 1] 0] | 0x100}}]
proc rd32 {{a}} {{ return [lindex [read_memory $a 32 1] 0] }}
proc fmc_wait {{}} {{
  for {{set i 0}} {{$i < 100000}} {{incr i}} {{ if {{!([rd32 0x4002200C] & 1)}} return }}
  error "FMC busy timeout"
}}
proc fmc_check {{what}} {{
  set s [rd32 0x4002200C]
  if {{$s & 0x14}} {{ error "$what: FMC error, STAT0 [format 0x%x $s]" }}
}}
proc fmc_unlock {{}} {{
  if {{[rd32 0x40022010] & 0x80}} {{ mww 0x40022004 0x45670123; mww 0x40022004 0xCDEF89AB }}
  if {{[rd32 0x40022010] & 0x80}} {{ error "FMC did not unlock" }}
  mww 0x4002200C 0x34
}}
proc fmc_lock {{}} {{ mww 0x40022010 0x80 }}
proc page_blank {{p}} {{
  foreach w [read_memory $p 32 512] {{ if {{$w != 0xffffffff}} {{ return 0 }} }}
  return 1
}}
proc page_erase {{p}} {{
  mww 0x40022010 0x2; mww 0x40022014 $p; mww 0x40022010 0x42
  fmc_wait; mww 0x40022010 0; fmc_check "erase [format 0x%08x $p]"
}}
"""


def selftest_script(page: int, speed: int) -> str:
    prog = "\n".join(f"mwh {page + 2 * i:#x} {v:#06x}; fmc_wait" for i, v in enumerate(PATTERN))
    expect = " ".join(f"{v:#x}" for v in PATTERN)
    return PREAMBLE.format(speed=speed) + f"""
if {{![page_blank {page:#x}]}} {{ resume; error "page {page:#010x} is not blank: not touching it" }}
echo "page {page:#010x} blank"
fmc_unlock
mww 0x40022010 0x1
{prog}
mww 0x40022010 0; fmc_check program
set got [read_memory {page:#x} 16 {len(PATTERN)}]
echo "programmed: $got"
foreach a $got b {{{expect}}} {{ if {{$a != $b}} {{ fmc_lock; resume; error "readback mismatch" }} }}
echo "readback OK"
page_erase {page:#x}
fmc_lock
if {{![page_blank {page:#x}]}} {{ resume; error "page not blank after erase" }}
echo "erased, blank again: SELFTEST PASS"
resume
shutdown
"""


SESSION = """transport select swd
adapter speed {speed}
swd newdap chip cpu -enable
dap create chip.dap -chain-position chip.cpu
target create chip.cpu cortex_m -dap chip.dap -work-area-phys 0x20000000 -work-area-size 0x4000 -work-area-backup 0
cortex_m reset_config vectreset
flash bank gd32 stm32f1x 0x08000000 0 0 0 chip.cpu
gdb_port disabled
tcl_port disabled
telnet_port disabled
init
halt
mww 0xE0042004 [expr {{[lindex [read_memory 0xE0042004 32 1] 0] | 0x100}}]
proc feed {{}} {{ mww 0x40003000 0xAAAA }}
# PA1 = power hold: GPIOA clock on, PA1 push-pull output, high
proc hold_power {{}} {{
  mww 0x40021018 [expr {{[lindex [read_memory 0x40021018 32 1] 0] | 0x4}}]
  mww 0x40010800 [expr {{([lindex [read_memory 0x40010800 32 1] 0] & ~0xF0) | 0x30}}]
  mww 0x40010810 0x2
}}
"""


def openocd(interface: str, script: str) -> subprocess.CompletedProcess:
    proc = subprocess.run(["openocd", "-f", interface, "-c", script],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(proc.stdout)
    return proc


def restore_app(args) -> int:
    full = Path(args.image).read_bytes()
    if len(full) != 0x80000:
        print(f"refused: {args.image} is {len(full)} bytes, expected a full 512 KB dump")
        return 2
    app = full[APP_START - FLASH:APP_END - FLASH]
    OUT.mkdir(parents=True, exist_ok=True)
    before = OUT / "app_before.bin"
    pre = SESSION.format(speed=args.speed)
    size = APP_END - APP_START

    # 1. Read what is there now; resume the firmware untouched. Skipped with --no-precheck (app known broken:
    # resuming it would run the bootloader, which drops the power hold).
    if not args.no_precheck:
        proc = openocd(args.interface,
                       pre + f"dump_image {{{before}}} {APP_START:#x} {size:#x}\nresume\nshutdown\n")
        if proc.returncode or not before.exists():
            print("FAIL: could not read the app range")
            return 1
        same = before.read_bytes() == app
        print(f"app range now {'matches' if same else 'DIFFERS FROM'} {args.image}")
        if not same and not args.force:
            print("not writing: pass --force to replace it")
            return 1
    elif not args.force:
        print("refused: --no-precheck needs --force")
        return 2

    return program_app(args, app)


def program_app(args, data: bytes) -> int:
    """Erase the whole app range, program DATA at its start, verify, reset."""
    data += b"\xff" * (len(data) % 2)
    OUT.mkdir(parents=True, exist_ok=True)
    after = OUT / "app_after.bin"
    # Erase the app pages in groups and program in chunks, feeding the watchdog in between. A core-only
    # reset (vectreset) clears firmware interrupts (an IRQ into erased flash hung the flash algorithm,
    # 2026-11-29) but leaves GPIO alone, and PA1 is driven high anyway so the board stays powered.
    first, last = (APP_START - FLASH) // PAGE, (APP_END - FLASH) // PAGE - 1
    lines = [SESSION.format(speed=args.speed), "hold_power", "reset halt", "hold_power", "reg primask 1",
             "flash probe 0"]
    for s in range(first, last + 1, 16):
        lines.append(f"feed; flash erase_sector 0 {s} {min(s + 15, last)}")
    for off in range(0, len(data), CHUNK):
        part = OUT / f"app_{off:06x}.bin"
        part.write_bytes(data[off:off + CHUNK])
        lines.append(f"feed; flash write_bank 0 {{{part}}} {APP_START - FLASH + off:#x}")
    lines += ["feed", f"dump_image {{{after}}} {APP_START:#x} {len(data):#x}", "reset run", "shutdown"]
    after.unlink(missing_ok=True)
    proc = openocd(args.interface, "\n".join(lines) + "\n")
    if proc.returncode or not after.exists() or after.read_bytes() != data:
        print("FAIL: the app range does not match the image; rerun to retry (bootloader untouched)")
        return 1
    print(f"PASS: {len(data)} bytes written and verified, sha256 {hashlib.sha256(data).hexdigest()}; reset")
    return 0


def _vectors_ok(img: bytes, base: int, length: int) -> bool:
    sp, reset = struct.unpack_from("<II", img)
    return 0x20000000 < sp <= 0x2000FFF0 and sp % 8 == 0 and reset & 1 and base <= reset - 1 < base + length


def check_install(data: bytes) -> list[str]:
    """Why DATA is not a complete OpenScopemeter install image (build/install.bin), empty if it is: stage 0 whose
    entry lies in its page, at least one loader slot that stage 0 would start (header, vectors, tag, CRC), and the
    main image with a matching commit record. Bare loaders, bare main images and old-layout images fail."""
    why = []
    if len(data) != COMMIT_PAGE + 16 - STAGE0_BASE:
        return [f"{len(data)} bytes; an install image is {COMMIT_PAGE + 16 - STAGE0_BASE} (stage 0 up to the commit record)"]
    if not _vectors_ok(data, STAGE0_BASE, STAGE0_SIZE):
        why.append("no stage 0 at the start (its entry must lie in its own page)")
    versions = []
    for name, base in (("A", SLOT_A_BASE), ("B", SLOT_B_BASE)):
        img = data[base - STAGE0_BASE:base - STAGE0_BASE + SLOT_SIZE]
        magic, version, length, crc, check = struct.unpack_from("<5I", img, SLOT_HEADER_OFF)
        ok = (magic == SLOT_MAGIC and check == ~(magic ^ version ^ length ^ crc) & 0xFFFFFFFF and version != 0
              and LOADER_TAG_OFF + 8 <= length <= SLOT_IMAGE_MAX and _vectors_ok(img, base, length)
              and struct.unpack_from("<II", img, LOADER_TAG_OFF) == (LOADER_TAG_MAGIC, version)
              and zlib.crc32(img[:length]) == crc)
        versions.append(version if ok else None)
        if not ok:
            why.append(f"loader slot {name} is not a valid loader slot")
    if all(v is None for v in versions):
        why.append("no valid loader slot: stage 0 would have nothing to start")
    app_off = APP_BASE - STAGE0_BASE
    magic, length, crc, check = struct.unpack_from("<4I", data, COMMIT_PAGE - STAGE0_BASE)
    app = data[app_off:app_off + length]
    if not (magic == COMMIT_MAGIC and check == ~(magic ^ length ^ crc) & 0xFFFFFFFF and 8 <= length <= APP_MAX
            and _vectors_ok(app, APP_BASE, length) and zlib.crc32(app) == crc):
        why.append("no intact main image with a matching commit record")
    return why


def write_app(args) -> int:
    data = Path(args.image).read_bytes()
    problems = check_install(data)
    if problems:
        print(f"refused: {args.image} is not an OpenScopemeter install image (this repo's "
              "build/install.bin): " + "; ".join(problems))
        print("A bare loader or main image never goes here: update the main image over USB with "
              "Tools-Bench oscupdate.py")
        return 2
    return program_app(args, data)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--interface", default="interface/cmsis-dap.cfg", help="OpenOCD interface config")
    ap.add_argument("--speed", type=int, default=500, help="SWD clock in kHz")
    sub = ap.add_subparsers(dest="cmd", required=True)
    st = sub.add_parser("selftest", help="program, verify and erase one blank page")
    st.add_argument("--page", type=lambda s: int(s, 0), default=0x0807C000)
    ra = sub.add_parser("restore-app", help="write the app range from a full 512 KB dump")
    ra.add_argument("image")
    ra.add_argument("--force", action="store_true", help="write even if the app range differs from IMAGE")
    ra.add_argument("--no-precheck", action="store_true", help="skip the read-only check (with --force)")
    sub.add_parser("hold-power", help="halt the MCU and drive PA1 (power hold) high; hold the power key first")
    wa = sub.add_parser("write-app", help="erase the app range and write OpenScopemeter's install.bin")
    wa.add_argument("image", help="Hardware-OpenScopemeter build/install.bin")
    args = ap.parse_args()
    if args.cmd == "restore-app":
        return restore_app(args)
    if args.cmd == "write-app":
        return write_app(args)
    if args.cmd == "hold-power":
        proc = openocd(args.interface, SESSION.format(speed=args.speed) +
                       "hold_power\necho \"PA1 high: power key can be released\"\nshutdown\n")
        return 0 if proc.returncode == 0 and "PA1 high" in proc.stdout else 1

    if args.page % PAGE or not (APP_START <= args.page and args.page + PAGE <= APP_END):
        print(f"refused: {args.page:#010x} is not a page inside {APP_START:#010x}-{APP_END - 1:#010x}")
        return 2
    proc = subprocess.run(["openocd", "-f", args.interface, "-c", selftest_script(args.page, args.speed)],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(proc.stdout)
    ok = proc.returncode == 0 and "SELFTEST PASS" in proc.stdout
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
