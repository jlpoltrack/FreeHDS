#!/usr/bin/env python3
"""Remove a C function: its definition in FILE.c (from the line naming it to the next "}" at column 0, with the //
comment lines directly above) and its one-line declaration in FILE.h (with a // block of its own directly above).

    tools/rm_func.py src/gen.c gen_sine [more names...]
"""
import pathlib
import re
import sys


def strip_comments_above(lines: list[str], i: int) -> int:
    """Index of the first // line of the block directly above line i, if the block stands alone (blank line above it)."""
    j = i
    while j > 0 and lines[j - 1].lstrip().startswith("//"):
        j -= 1
    if j < i and (j == 0 or not lines[j - 1].strip()):
        return j
    return i


def remove_def(path: pathlib.Path, name: str) -> bool:
    lines = path.read_text().splitlines(keepends=True)
    pat = re.compile(r"^[A-Za-z_].*\b" + re.escape(name) + r"\(")
    for i, line in enumerate(lines):
        if pat.match(line) and not line.rstrip().endswith(";"):
            end = next(k for k in range(i, len(lines)) if lines[k].rstrip() == "}" or
                       (k == i and line.rstrip().endswith("}")))
            start = strip_comments_above(lines, i)
            if end + 1 < len(lines) and not lines[end + 1].strip() and (start == 0 or not lines[start - 1].strip()):
                end += 1  # one of the two blank lines around it
            del lines[start:end + 1]
            path.write_text("".join(lines))
            return True
    return False


def remove_decl(path: pathlib.Path, name: str) -> bool:
    if not path.exists():
        return False
    lines = path.read_text().splitlines(keepends=True)
    pat = re.compile(r"^[A-Za-z_].*\b" + re.escape(name) + r"\(.*\);")
    for i, line in enumerate(lines):
        if pat.match(line):
            start = i
            if i + 1 < len(lines) and not lines[i + 1].strip():
                start = strip_comments_above(lines, i)
            del lines[start:i + 1]
            path.write_text("".join(lines))
            return True
    return False


def main() -> int:
    src = pathlib.Path(sys.argv[1])
    ok = True
    for name in sys.argv[2:]:
        d = remove_def(src, name)
        h = remove_decl(src.with_suffix(".h"), name)
        print(f"{name}: definition {'removed' if d else 'NOT FOUND'}, declaration {'removed' if h else 'not found'}")
        ok &= d
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
