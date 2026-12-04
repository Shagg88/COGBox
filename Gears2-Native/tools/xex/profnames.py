#!/usr/bin/env python3
"""profnames: put names on the guest functions in a gow2_profile report (ours, MIT).

The built-in sampling profiler (devtools/profiler.cpp, --gow2_profile=S) names recompiled functions by guest address
(sub_XXXXXXXX). This adds what we know about each one, from a names file of "ADDR name" lines - built in the cloud from
the game image (kernel thunks, engine native names where the image keeps them, our hook sites, the renderer strings a
function uses: strfuncs.py / natives.py / the renderer map). The names file is derived from the game: keep it out of
git. The profile report itself is the game log's gow2_profile lines.

  profnames.py names.txt gow2.log > profile-named.txt
"""
import re
import sys


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    names = {}
    for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
        p = line.split(None, 1)
        if len(p) == 2:
            try:
                names[int(p[0], 16)] = p[1].strip()
            except ValueError:
                pass
    rx = re.compile(r"(?:sub_|0x)?(8[0-9A-Fa-f]{7})\b")
    for line in open(sys.argv[2], encoding="utf-8", errors="replace"):
        if "gow2_profile" not in line:
            continue
        line = line.rstrip("\n")

        def tag(m):
            a = int(m.group(1), 16)
            n = names.get(a)
            return f"{m.group(0)} <{n}>" if n else m.group(0)

        print(rx.sub(tag, line))


if __name__ == "__main__":
    main()
