"""COGBox: print the serialized layout of a few Function exports (sizes, 56 head bytes, 32 tail bytes and where the
function's own name index sits in the tail) so ue3script.py can be taught the layout of newer UE3 versions.
usage: python -I fnlayout.py <tools dir> <pkg.upk> [count]"""
import struct, sys
sys.path.insert(0, sys.argv[1])
from ue3pkg import Pkg
p = Pkg(sys.argv[2])
want = int(sys.argv[3]) if len(sys.argv) > 3 else 8
print(f"{sys.argv[2]}: ver={p.file_version} lic={p.licensee} names={len(p.names)} exports={len(p.exports)}")
shown = 0
for i, e in enumerate(p.exports):
    if p.obj_class(i + 1) != "Function" or e["serial_size"] < 60:
        continue
    b = p.b[e["serial_offset"]:e["serial_offset"] + e["serial_size"]]
    nm = e["name"].rsplit("_", 1)[0] if e["name"] not in p.names else e["name"]
    idx = p.names.index(nm) if nm in p.names else -1
    hits = [len(b) - o for o in range(len(b) - 4, max(0, len(b) - 40), -1) if struct.unpack_from(">i", b, o)[0] == idx]
    print(f"  {p.obj_path(i + 1)} size={len(b)} nameidx={idx} name-at-from-end={hits}")
    print("    head " + b[:56].hex(" "))
    print("    tail " + b[-32:].hex(" "))
    shown += 1
    if shown >= want:
        break
