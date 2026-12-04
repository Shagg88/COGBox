"""match: carry function names from one game's image to another's (ours, MIT). Judgment -> Gears 3: 1018 of 1020
names agree (99.8%); across the older engine of Gears 1 / 2 it finds few. Output is game-derived: keep it out of git.
Each .pdata function is hashed with every address-like field masked (remap.mask); a hash that is unique in both images
gives the name. Then names spread along direct calls: if A(src)->B(src) and A'(dst) matched A, the call at the same
position in A' names B' (when the function lengths agree within 25%).
usage: match.py src.bin src-names.tsv dst.bin out.tsv"""
import sys, struct, hashlib, collections
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from funcscan import Image, BASE
from remap import mask
def funcs(img):
    out = []
    for f in img.pdata():
        s, n = f[0], f[1]
        if n > 0: out.append((s, n))
    return out
def fhash(img, s, n):
    h = hashlib.blake2b(digest_size=12)
    for a in range(s, s + n, 4): h.update(struct.pack('>I', mask(img.word(a))))
    return h.digest()
def calls(img, s, n):
    r = []
    for a in range(s, s + n, 4):
        w = img.word(a)
        if (w >> 26) == 18 and (w & 3) == 1:   # bl
            d = w & 0x03FFFFFC
            if d & 0x02000000: d -= 0x04000000
            r.append((a + d) & 0xFFFFFFFF)
    return r
src, dst = Image(sys.argv[1]), Image(sys.argv[3])
names = {}
for l in open(sys.argv[2]):
    p = l.rstrip('\n').split('\t')
    names[int(p[0], 16)] = p[1]
sf, df = funcs(src), funcs(dst)
slen = dict(sf); dlen = dict(df)
sh = collections.defaultdict(list); dh = collections.defaultdict(list)
for s, n in sf: sh[fhash(src, s, n)].append(s)
for s, n in df: dh[fhash(dst, s, n)].append(s)
m = {}
for h, a in sh.items():
    b = dh.get(h)
    if b and len(a) == 1 and len(b) == 1 and slen[a[0]] >= 16: m[a[0]] = b[0]
exact = len(m)
# propagate along calls
changed = True; rounds = 0
taken = set(m.values())
while changed and rounds < 8:
    changed = False; rounds += 1
    for a, b in list(m.items()):
        ca, cb = calls(src, a, slen[a]), calls(dst, b, dlen.get(b, 0))
        if len(ca) != len(cb) or not ca: continue
        for x, y in zip(ca, cb):
            if x in m or y in taken or x not in slen or y not in dlen: continue
            if not (0.75 <= dlen[y] / slen[x] <= 1.33): continue
            m[x] = y; taken.add(y); changed = True
with open(sys.argv[4], 'w') as fo:
    n = 0
    for a, b in sorted(m.items(), key=lambda t: t[1]):
        if a in names: fo.write(f"{b:08X}\t{names[a]}\tfrom {a:08X}\n"); n += 1
print(f"functions src {len(sf)} dst {len(df)}; exact unique matches {exact}; after call propagation {len(m)} ({rounds} rounds); named {n} of {len(names)}")
