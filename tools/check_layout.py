#!/usr/bin/env python3
"""Checks that nothing repeats the flash layout out of step with src/layout.h: the linker scripts take it from the
header (no addresses of their own), and tools/re/mcuflash.py and Tools-Bench's oscupdate.py (the only other
copies) agree on every constant they share by name: the V2 layout of layout.h, and the frozen first layout's V1_*
names of layout_v1.h. Exit 77 when Tools-Bench isn't beside this repo (ctest: skipped).

    tools/check_layout.py [--bench ../Tools-Bench/hds25s/tools]
"""
import argparse
import ast
import re
import sys
from pathlib import Path

import oslayout as L

ROOT = Path(__file__).resolve().parent.parent


def assignments(path: Path) -> dict:
    """Module-level NAME = value (and tuple) assignments of upper-case names, evaluated in order."""
    ns: dict = {}
    for node in ast.parse(path.read_text()).body:
        if not isinstance(node, ast.Assign):
            continue
        try:
            value = eval(compile(ast.Expression(node.value), str(path), "eval"), {"__builtins__": {}}, ns)  # noqa: S307
        except Exception:
            continue
        for target in node.targets:
            names = target.elts if isinstance(target, ast.Tuple) else [target]
            values = value if isinstance(target, ast.Tuple) else [value]
            for n, v in zip(names, values):
                if isinstance(n, ast.Name) and n.id.isupper():
                    ns[n.id] = v
    return ns


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bench", type=Path, default=ROOT.parent / "Tools-Bench" / "hds25s" / "tools")
    args = ap.parse_args()
    bad = 0
    layout = {k: v for k, v in {**L.parse(), **L.parse(L.LAYOUT_V1_H)}.items() if k.isupper()}
    for name in ("app", "loader", "stage0"):
        text = (ROOT / "ld" / f"{name}.ld.in").read_text()
        code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        if '#include "layout.h"' not in code or re.search(r"0x0[0-9A-Fa-f]{7}\b", code):
            print(f"ld/{name}.ld.in: must take its addresses from layout.h")
            bad += 1
    copies = [("tools/re/mcuflash.py", ROOT / "tools" / "re" / "mcuflash.py")]
    missing = not args.bench.is_dir()
    if missing:
        print(f"Tools-Bench tools not found at {args.bench}: oscupdate.py not checked")
    else:
        copies.append(("oscupdate.py", args.bench / "oscupdate.py"))
    for fname, path in copies:
        theirs = assignments(path)
        shared = sorted(set(theirs) & set(layout))
        if not shared:
            print(f"{fname}: shares no layout constant (expected some)")
            bad += 1
        for k in shared:
            if theirs[k] != layout[k]:
                print(f"{fname}: {k} = {theirs[k]:#x}, layout.h says {layout[k]:#x}")
                bad += 1
        print(f"{fname}: {len(shared)} constants agree" if shared else "")
    # The USART0 rate is one constant per repo and the two must agree (the bridge's link_baud.h)
    mine = re.search(r"#define\s+UART_LINK_BAUD\s+(\d+)U", (ROOT / "src" / "uart_baud.h").read_text())
    bridge = args.bench.parent / "firmware" / "ble_bridge" / "main" / "link_baud.h"
    if not bridge.is_file():
        print(f"{bridge}: not found, the UART rate is not compared")
    else:
        theirs = re.search(r"#define\s+LINK_BAUD\s+(\d+)", bridge.read_text())
        if not mine or not theirs or mine[1] != theirs[1]:
            print(f"UART rate: uart_baud.h {mine and mine[1]}, link_baud.h {theirs and theirs[1]}")
            bad += 1
        else:
            print(f"UART rate: {mine[1]} baud in both")
    if missing and not bad:
        return 77
    print("layout: OK" if not bad else "layout: MISMATCH")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
