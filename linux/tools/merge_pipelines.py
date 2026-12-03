#!/usr/bin/env python3
# COGBox-linux: merges COGBox shader-pipeline lists (<game>/shadercache/pipelines.list) into one, without duplicates.
#
# A list is a 12-byte header (magic "NGPL", version, record size) and fixed-size records: the guest shaders' hashes and
# the pipeline description, written field by field so the same pipeline always has the same bytes. No game data. The
# renderer builds every listed pipeline while the game loads, so a merged list (several play sessions, several PCs)
# means fewer shader hitches the first time an area is played. Lists are GPU-independent: the driver's cache is not.
#
#   merge_pipelines.py OUT IN [IN ...]   (OUT may be one of the INs; it is written last)
#   merge_pipelines.py --info IN [IN ...]
import struct
import sys

MAGIC, VERSION = 0x4C50474E, 1


def read_list(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 12:
        raise ValueError(f"{path}: too short for a pipelines.list")
    magic, version, size = struct.unpack_from("<III", data, 0)
    if magic != MAGIC or version != VERSION:
        raise ValueError(f"{path}: not a pipelines.list of this version (magic {magic:08X}, version {version})")
    body = data[12:]
    if size == 0 or len(body) % size:
        raise ValueError(f"{path}: {len(body)} bytes of records is not a whole number of {size}-byte records")
    return size, [body[i:i + size] for i in range(0, len(body), size)]


def main(argv):
    if len(argv) >= 3 and argv[1] == "--info":
        for p in argv[2:]:
            size, recs = read_list(p)
            print(f"{p}: {len(recs)} records ({len(set(recs))} distinct), {size} bytes each")
        return 0
    if len(argv) < 3:
        print(__doc__ if __doc__ else "usage: merge_pipelines.py OUT IN [IN ...]", file=sys.stderr)
        return 2
    out, ins = argv[1], argv[2:]
    size, seen, merged = None, set(), []
    for p in ins:
        s, recs = read_list(p)
        if size is None:
            size = s
        elif s != size:
            raise ValueError(f"{p}: {s}-byte records, the others have {size}")
        new = 0
        for r in recs:
            if r not in seen:
                seen.add(r)
                merged.append(r)
                new += 1
        print(f"{p}: {len(recs)} records, {new} new")
    with open(out + ".tmp", "wb") as f:
        f.write(struct.pack("<III", MAGIC, VERSION, size))
        f.writelines(merged)
    import os
    os.replace(out + ".tmp", out)
    print(f"{out}: {len(merged)} records")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
