#!/usr/bin/env python3
"""pool_fields.py: name the fields of a game's Pool at given byte offsets.

    python3 tools/pool_fields.py src/games/game_snake.cpp 3-23 25-47 52-53

The offsets are what `KC_POOL_AUDIT=1 build/host_tests pool_audit` prints
(test/test_pool.cpp). The layout is clang's (the host build), the same as
the chip's for these types (no pointers or longs in a Pool but TENNIS FOR
TWO's, whose host layout differs).
"""
import os
import re
import subprocess
import sys

FW = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLAGS = ["-std=gnu++17", "-DKC_HOST", "-DKC_RADIO=1", "-Itest", "-Isrc", "-Isrc/games", "-Ifactory", "-Iradiotest",
         "-Itwotest", "-Iusb", "-fsigned-char", "-fsyntax-only", "-Xclang", "-fdump-record-layouts"]


def layout(path, record="Pool"):
    out = subprocess.run(["clang++", *FLAGS, path], cwd=FW, capture_output=True, text=True).stdout
    blocks = out.split("*** Dumping AST Record Layout")
    for b in blocks:
        lines = b.strip().splitlines()
        if lines and re.search(r"\|\s+struct \w+::" + record + r"$", lines[0]):
            fields = []
            for l in lines[1:]:
                m = re.match(r"\s*(\d+)(?::\d+-\d+)?\s*\|(\s+)(.*)$", l)
                if not m:
                    continue
                fields.append((int(m.group(1)), len(m.group(2)), m.group(3)))
            size = int(re.search(r"sizeof=(\d+)", b).group(1))
            return fields, size
    raise SystemExit(f"no struct {record} in {path}")


def main():
    path, *spans = sys.argv[1:]
    fields, size = layout(path)
    top = [(o, d) for o, ind, d in fields if ind == 3]  # the Pool's own members
    want = set()
    for s in spans:
        a, _, b = s.partition("-")
        want |= set(range(int(a), int(b or a) + 1))
    for i, (o, d) in enumerate(top):
        end = top[i + 1][0] if i + 1 < len(top) else size
        hit = sorted(x for x in want if o <= x < end)
        if hit:
            print(f"  {o:5d}..{end - 1:<5d} {d}   (bytes {hit[0]}..{hit[-1]}, {len(hit)} of {end - o})")


if __name__ == "__main__":
    main()
