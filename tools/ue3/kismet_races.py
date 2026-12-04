"""COGBox: find Kismet remote events that can be lost at high frame rates (GitHub #556). Our code (MIT).

A level's Kismet often signals "X loaded" with a remote event (SeqAct_ActivateRemoteEvent) from its streaming sequence,
while the listener (SeqEvent_RemoteEvent) starts disabled and is switched on later by other script (often after a fade).
If the level finishes loading before that, the event fires at a disabled listener and is lost - at 30 fps the fade wins,
at high frame rates the load can win (Judgment University: Courtyard2loaded never stopped the loading movie).

Reads the kismet_scan.py dumps (<Game>/maps/kismet/*.jsonl) and lists, per game, every remote event that has at least one
listener starting disabled (bEnabled false), with where it is fired from and which listeners start off. Events fired
from a streaming / loading sequence, or named like "...loaded", come first: those are the ones a fast load can beat.

usage: python -I kismet_races.py <work\\ue3script> [out.txt]
"""
import collections
import glob
import json
import os
import sys


def scan(game_dir):
    fired = collections.defaultdict(list)
    listen = collections.defaultdict(list)
    for f in sorted(glob.glob(os.path.join(game_dir, "maps", "kismet", "*.jsonl"))):
        level = os.path.basename(f)[:-6]
        try:
            lines = open(f, encoding="utf-8", errors="replace").read().splitlines()
        except OSError:
            continue
        for line in lines:
            try:
                d = json.loads(line)
            except ValueError:
                continue
            if not isinstance(d, dict):
                continue
            p = d.get("props")
            p = p if isinstance(p, dict) else {}
            cls = str(d.get("cls") or "")
            ev = p.get("EventName")
            if not ev or not isinstance(ev, str):
                continue
            path = str(d.get("path") or "").split("PersistentLevel.")[-1]
            if cls.endswith("SeqAct_ActivateRemoteEvent"):
                fired[ev].append((level, path))
            elif cls.endswith("SeqEvent_RemoteEvent"):
                listen[ev].append((level, path, p.get("bEnabled")))
    rows = []
    for ev, ls in listen.items():
        off = [x for x in ls if x[2] is False]
        if not off:
            continue
        src = fired.get(ev, [])
        loadish = "load" in ev.lower() or any(("stream" in s[1].lower() or "load" in s[1].lower()) for s in src)
        rows.append((0 if loadish else 1, ev, src, off, len(ls)))
    rows.sort(key=lambda r: (r[0], r[1].lower()))
    return rows


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    root = sys.argv[1]
    out = open(sys.argv[2], "w", encoding="utf-8") if len(sys.argv) > 2 else sys.stdout
    for game in ("Gears1", "Gears2", "Gears3", "Judgment"):
        d = os.path.join(root, game)
        n = len(glob.glob(os.path.join(d, "maps", "kismet", "*.jsonl")))
        rows = scan(d)
        load_rows = [r for r in rows if r[0] == 0]
        print(f"== {game}: {n} Kismet dumps, {len(rows)} remote events with a listener starting disabled, "
              f"{len(load_rows)} of them fired from streaming / named 'loaded'", file=out)
        for _, ev, src, off, total in rows:
            tag = "LOAD" if (_ == 0) else "    "
            srcs = "; ".join(f"{l}:{p}" for l, p in src[:3]) + (f" (+{len(src) - 3})" if len(src) > 3 else "")
            offs = "; ".join(f"{l}:{p}" for l, p, _b in off[:4]) + (f" (+{len(off) - 4})" if len(off) > 4 else "")
            print(f"  {tag} {ev}: fired from [{srcs or 'nowhere in these dumps'}] | {len(off)} of {total} listener(s) "
                  f"start disabled [{offs}]", file=out)
    if out is not sys.stdout:
        out.close()


if __name__ == "__main__":
    main()
