"""COGBox: decompress Gears of War 1's script packages (UE3 Xbox 360, LZO-compressed). Our code (MIT).

Gears 1 packages (job b2458) start with a little-endian header: the tag C1 83 2A 9E, the tag again where the block size
goes (= the engine's default 128 KB), the total compressed and uncompressed sizes, then one (compressed, uncompressed)
pair per block, then the blocks. Each block is LZO1X data (its first byte starts a literal run that holds the package's
own big-endian header). A plain LZO1X decoder below - written from the format's description, bounds-checked.

usage: python -I ue3_lzo.py <in.xxx> <out.upk>
"""
import struct
import sys


class LzoError(Exception):
    pass


def lzo1x_decompress(src: bytes, out_len: int) -> bytes:
    out = bytearray()
    ip = 0
    n = len(src)

    def byte():
        nonlocal ip
        if ip >= n:
            raise LzoError("input overrun")
        v = src[ip]
        ip += 1
        return v

    def run_length(t, mask):
        # a zero length byte adds 255 per zero byte, then the next byte (+ mask)
        if t:
            return t
        extra = 0
        while True:
            b = byte()
            if b:
                return extra + mask + b
            extra += 255

    def copy_literals(count):
        nonlocal ip
        if ip + count > n:
            raise LzoError("literal overrun")
        out.extend(src[ip:ip + count])
        ip += count

    def copy_match(dist, count):
        start = len(out) - dist
        if start < 0:
            raise LzoError("match before the start")
        for i in range(count):  # may overlap: byte by byte
            out.append(out[start + i])

    t = byte()
    state = 0  # literals copied by the last instruction (0, 1-3, 4+)
    if t > 17:
        copy_literals(t - 17)
        state = 4 if t - 17 >= 4 else t - 17
        t = byte()
    else:
        ip -= 1
        t = byte()
        if t < 16:
            copy_literals(run_length(t, 15) + 3)
            state = 4
            t = byte()
    while True:
        if t >= 64:  # M2: 3-8 bytes, distance <= 2 KB
            count = (t >> 5) + 1
            dist = ((t >> 2) & 7) + (byte() << 3) + 1
        elif t >= 32:  # M3: distance <= 16 KB
            count = run_length(t & 31, 31) + 2
            b0 = byte()
            b1 = byte()
            dist = ((b0 >> 2) + (b1 << 6)) + 1
            t = b0
        elif t >= 16:  # M4: distance 16-48 KB, or the end marker
            count = run_length(t & 7, 7) + 2
            b0 = byte()
            b1 = byte()
            dist = ((t & 8) << 11) + (b0 >> 2) + (b1 << 6)
            t = b0
            if dist == 0:
                break  # end of stream
            dist += 0x4000
        else:
            if state == 0:  # a literal run
                copy_literals(run_length(t, 15) + 3)
                state = 4
                t = byte()
                continue
            if state < 4:  # M1 after 1-3 literals: 2 bytes, distance <= 1 KB
                count = 2
                dist = (t >> 2) + (byte() << 2) + 1
            else:  # M1 after a literal run of 4+: 3 bytes, distance 2-3 KB
                count = 3
                dist = (t >> 2) + (byte() << 2) + 2049
        copy_match(dist, count)
        lit = t & 3  # the low bits of the last byte read: 0-3 literals follow
        if lit:
            copy_literals(lit)
            state = lit
        else:
            state = 0
        if len(out) > out_len:
            raise LzoError("output overrun")
        t = byte()
    if len(out) != out_len:
        raise LzoError(f"wrote {len(out)} of {out_len}")
    return bytes(out)


def decompress_stream(data):
    """One fully compressed stream (tag, block size, sizes, block table, blocks) -> its bytes. Raises LzoError."""
    if len(data) < 16:
        raise LzoError("too short")
    le = data[:4] == b"\xc1\x83\x2a\x9e"
    e = "<" if le else ">"
    tag, block, total_c, total_u = struct.unpack_from(e + "4I", data, 0)
    if tag != 0x9E2A83C1:
        raise LzoError("bad tag")
    if block == 0x9E2A83C1:
        block = 0x20000
    nblocks = (total_u + block - 1) // block if block else 0
    pos = 16 + nblocks * 8
    if block == 0 or pos > len(data):
        raise LzoError("bad header")
    out = bytearray()
    for i in range(nblocks):
        c, u = struct.unpack_from(e + "2I", data, 16 + i * 8)
        if pos + c > len(data):
            raise LzoError(f"block {i} runs past the stream")
        out += lzo1x_decompress(data[pos:pos + c], u)
        pos += c
    return bytes(out)


def main():
    data = open(sys.argv[1], "rb").read()
    if len(data) < 16:
        raise SystemExit("too short")
    le = data[:4] == b"\xc1\x83\x2a\x9e"
    e = "<" if le else ">"
    tag, block, total_c, total_u = struct.unpack_from(e + "4I", data, 0)
    if tag != 0x9E2A83C1:
        raise SystemExit("bad tag")
    if block == 0x9E2A83C1:
        block = 0x20000
    nblocks = (total_u + block - 1) // block
    pos = 16 + nblocks * 8
    if block == 0 or pos > len(data):
        raise SystemExit("bad header")
    out = bytearray()
    for b in range(nblocks):
        c, u = struct.unpack_from(e + "2I", data, 16 + b * 8)
        if pos + c > len(data):
            raise SystemExit(f"block {b} runs past the file")
        out += lzo1x_decompress(data[pos:pos + c], u)
        pos += c
    open(sys.argv[2], "wb").write(out)
    print(f"{'little' if le else 'big'}-endian header, {nblocks} block(s), {total_c} -> {len(out)} bytes")


if __name__ == "__main__":
    main()
