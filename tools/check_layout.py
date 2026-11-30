#!/usr/bin/env python3
"""Checks that nothing repeats the flash layout out of step with src/layout.h: the linker scripts take it from the
header (no addresses of their own), and Tools-Bench's mcuflash.py and oscupdate.py (the only other copies) agree
on every constant they share by name. Exit 77 when Tools-Bench isn't beside this repo (ctest: skipped).

    tools/check_layout.py [--bench ../Tools-Bench/hds25s/tools]
"""
import argparse
import ast
import re
import sys
from pathlib import Path

import oslayout as L

ROOT = Path(__file__).resolve().parent.parent
BENCH_FILES = ("mcuflash.py", "oscupdate.py")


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
    layout = {k: v for k, v in L.parse().items() if k.isupper()}
    for name in ("app", "loader", "stage0"):
        text = (ROOT / "ld" / f"{name}.ld.in").read_text()
        code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        if '#include "layout.h"' not in code or re.search(r"0x0[0-9A-Fa-f]{7}\b", code):
            print(f"ld/{name}.ld.in: must take its addresses from layout.h")
            bad += 1
    if not args.bench.is_dir():
        print(f"Tools-Bench tools not found at {args.bench}: linker scripts only")
        return 1 if bad else 77
    for fname in BENCH_FILES:
        theirs = assignments(args.bench / fname)
        shared = sorted(set(theirs) & set(layout))
        if not shared:
            print(f"{fname}: shares no layout constant (expected some)")
            bad += 1
        for k in shared:
            if theirs[k] != layout[k]:
                print(f"{fname}: {k} = {theirs[k]:#x}, layout.h says {layout[k]:#x}")
                bad += 1
        print(f"{fname}: {len(shared)} constants agree" if shared else "")
    print("layout: OK" if not bad else "layout: MISMATCH")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
