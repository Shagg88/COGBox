#!/usr/bin/env python3
"""strfuncs: which functions of a loaded Xbox 360 image use which strings (ours, MIT).

Finds every ASCII and UTF-16BE (UE3 TEXT()) string matching a pattern, then the code that builds its address (lis + addi
/ ori / a load displacement), and prints each using function (from .pdata) with all the matching strings it uses. UE3
keeps its profiling-marker names (draw events, stats, cycle counters) and log texts in shipping builds, so this names the
renderer's passes, the online calls etc. in all four games - Gears 1 / 2 included, which keep no native-function names.
The output is derived from the game: keep it out of git.

  strfuncs.py image.bin "BasePass|ShadowDepth|Translucen|Velocit|MotionBlur|PostProcess|Bloom|Fog|Distortion"
"""
import bisect
import collections
import re
import struct
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from funcscan import Image, BASE  # noqa: E402


def strings(raw, rx):
    out = {}
    for m in re.finditer(rb"[\x20-\x7e]{3,200}\x00", raw):   # ASCII
        s = m.group()[:-1].decode()
        if rx.search(s):
            out[BASE + m.start()] = s
    for m in re.finditer(rb"(?:\x00[\x20-\x7e]){3,200}\x00\x00", raw):   # UTF-16BE
        if m.start() % 2:
            continue
        s = m.group()[:-2].decode("utf-16-be")
        if rx.search(s):
            out[BASE + m.start()] = s
    return out


def main():
    img = Image(sys.argv[1])
    rx = re.compile(sys.argv[2], re.I)
    want = strings(img.raw, rx)
    pd = sorted(img.pdata())
    starts = [s for s, n in pd]

    def owner(a):
        i = bisect.bisect_right(starts, a) - 1
        return pd[i][0] if i >= 0 and a < pd[i][0] + pd[i][1] else None

    uses = collections.defaultdict(set)
    for a, b in img.code:
        his = {}
        for x in range(a, b - 3, 4):
            w = img.word(x)
            op, rt, ra, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
            if op == 15 and ra == 0:   # lis
                his[rt] = ((imm << 16) & 0xFFFFFFFF, x)
                continue
            if ra in his and x - his[ra][1] < 96 and op in (14, 24, 32, 34, 40, 48, 50):   # addi / ori / loads
                lo = (imm - 0x10000) if (op != 24 and imm & 0x8000) else imm
                t = (his[ra][0] + lo) & 0xFFFFFFFF if op != 24 else his[ra][0] | imm
                if t in want:
                    uses[owner(x)].add(want[t])
    print(f"{len(want)} matching strings, used by {len([f for f in uses if f])} functions")
    for f in sorted(k for k in uses if k):
        names = sorted(uses[f])
        print(f"{f:08X}  " + " | ".join(names[:8]) + (f" (+{len(names) - 8})" if len(names) > 8 else ""))


if __name__ == "__main__":
    main()
