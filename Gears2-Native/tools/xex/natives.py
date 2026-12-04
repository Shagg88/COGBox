"""natives: name the UE3 native functions in a loaded Xbox 360 image (tools/xextool). Ours, MIT.
Gears 3 and Judgment keep each native's name ("AWorldInfoexecPrepareMapChange") with its code address in the engine's
registration tables; Gears 1 / 2 do not (their names exist only in game memory). The output is derived from the game:
keep it out of git.
UE3 registers natives as {const char* "execName", Native func} pairs (big-endian words, 8 bytes); tables end with {0,0}.
Usage: natives.py image.bin out.tsv"""
import re, struct, sys, bisect
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from funcscan import Image, BASE
img = Image(sys.argv[1]); b = img.raw
N = len(b)
CODE = img.code
def in_code(a): return any(x <= a < y for x, y in CODE)
# ASCII strings starting with "exec"
strs = {}
for m in re.finditer(rb'(?<=\x00)[A-Za-z0-9_]{0,80}exec[A-Za-z0-9_]{1,120}\x00', b):
    t = m.group()[:-1].decode(); i = t.find('exec')
    strs[BASE + m.start()] = (t[:i] + '::' + t[i:]) if i > 0 else t
out = []
tables = []
for off in range(0, N - 8, 4):
    p, f = struct.unpack_from('>II', b, off)
    if p in strs and in_code(f):
        out.append((BASE + off, f, strs[p]))
# group into tables (consecutive 8-byte pairs)
out.sort()
cur = []
for e in out:
    if cur and e[0] != cur[-1][0] + 8:
        tables.append(cur); cur = []
    cur.append(e)
if cur: tables.append(cur)
with open(sys.argv[2], 'w') as fo:
    for t in tables:
        for at, f, n in t:
            fo.write(f"{f:08X}\t{n}\ttable {t[0][0]:08X}\n")
print(f"{len(strs)} exec strings, {len(out)} pairs, {len(tables)} tables")
