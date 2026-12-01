#!/usr/bin/env python3
"""Delete a block of lines from a file: from the first line containing START through the first later line containing END."""
import pathlib
import sys


def main() -> int:
    if len(sys.argv) != 4:
        print("usage: cut_lines.py <file> <start text> <end text>", file=sys.stderr)
        return 2
    path, start, end = pathlib.Path(sys.argv[1]), sys.argv[2], sys.argv[3]
    lines = path.read_text().splitlines(keepends=True)
    i = next((k for k, l in enumerate(lines) if start in l), None)
    if i is None:
        print(f"start not found: {start!r}", file=sys.stderr)
        return 1
    j = next((k for k in range(i, len(lines)) if end in lines[k]), None)
    if j is None:
        print(f"end not found: {end!r}", file=sys.stderr)
        return 1
    del lines[i:j + 1]
    path.write_text("".join(lines))
    print(f"cut lines {i + 1}-{j + 1}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
