"""COGBox: read and decompile a title update's script patches (ScriptPatch_<Package>.bin). Our code (MIT).

A title update can replace UnrealScript functions without shipping new packages: TU/ScriptPatch_<Package>.bin, LZX-
compressed like the packages (job b2458 decompresses them to .raw). The decompressed data is UE3's linker patch, big-
endian, every name written as an FString (u32 length incl. the terminator, then the bytes):

  FString  package name
  TArray<FString>        names    - appended to the package's name table (script indices continue after it)
  TArray<FObjectExport>  exports  - appended to the export table: class, super, outer (i32), name (FString), archetype,
                                    object flags (u64), serial size, serial offset, export flags, net object counts
                                    (TArray<i32>), package guid (16), package flags
  TArray<FObjectImport>  imports  - (FString class package, FString class, i32 outer, FString name)
  TArray<(FString name, TArray<u8> data)>   new objects - the serialized new exports, by name, in export order
  TArray<(FString name, TArray<u8> data)>   changed class default objects
  TArray<enum patches>   (FString name, FString path, TArray<FString> values) - none seen so far
  TArray<(FString name, FString function path, TArray<u8> bytecode)>   script patches - a function's new bytecode

The bytecode uses the patched package's indices, so it is decoded in the context of the disc package with the patch's
names / exports / imports appended (the same as the engine's linker after patching).

usage: python -I ue3_scriptpatch.py <ScriptPatch_X.raw> list
       python -I ue3_scriptpatch.py <ScriptPatch_X.raw> decompile [regex on the function path]
The disc packages are found as in ue3script.py (UE3_PKG_DIR / UE3_EXTRA).
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ue3script  # noqa: E402


class PatchError(Exception):
    pass


class ScriptPatch:
    def __init__(self, data):
        self.b = data
        self.pos = 0
        self.package = self.fstring()
        self.names = [self.fstring() for _ in range(self.count(4))]
        self.exports = []
        for _ in range(self.count(48)):
            e = {}
            e["class_index"], e["super_index"], e["outer"] = self.i32(), self.i32(), self.i32()
            e["name"] = self.fstring()
            e["archetype"] = self.i32()
            e["object_flags"] = self.u64()
            e["serial_size"], e["serial_offset"] = self.i32(), self.i32()
            e["export_flags"] = self.u32()
            self.skip(4 * self.count(4))
            self.skip(16)
            e["package_flags"] = self.u32()
            self.exports.append(e)
        self.imports = []
        for _ in range(self.count(16)):
            cpkg, cls = self.fstring(), self.fstring()
            outer = self.i32()
            self.imports.append({"class_package": cpkg, "class": cls, "outer": outer, "name": self.fstring()})
        self.new_objects = [(self.fstring(), self.blob()) for _ in range(self.count(8))]
        self.defaults = [(self.fstring(), self.blob()) for _ in range(self.count(8))]
        self.enums = []
        for _ in range(self.count(12)):
            name, path = self.fstring(), self.fstring()
            self.enums.append((name, path, [self.fstring() for _ in range(self.count(4))]))
        self.scripts = [(self.fstring(), self.fstring(), self.blob()) for _ in range(self.count(12))]
        if self.pos != len(self.b):
            raise PatchError(f"{len(self.b) - self.pos} bytes left after the script patches")

    # --- reads (bounds-checked: the input is a game file)
    def take(self, n):
        if n < 0 or self.pos + n > len(self.b):
            raise PatchError(f"read of {n} at 0x{self.pos:X} runs past the end")
        v = self.b[self.pos:self.pos + n]
        self.pos += n
        return v

    def skip(self, n):
        self.take(n)

    def i32(self):
        return struct.unpack(">i", self.take(4))[0]

    def u32(self):
        return struct.unpack(">I", self.take(4))[0]

    def u64(self):
        return struct.unpack(">Q", self.take(8))[0]

    def count(self, min_size):
        n = self.i32()
        if n < 0 or n * min_size > len(self.b) - self.pos:
            raise PatchError(f"bad count {n} at 0x{self.pos - 4:X}")
        return n

    def fstring(self):
        n = self.i32()
        if n == 0:
            return ""
        if n < 0:
            return self.take(-2 * n).decode("utf-16-le").rstrip("\0")
        return self.take(n).rstrip(b"\0").decode("latin-1")

    def blob(self):
        return self.take(self.count(1))


def apply(world, patch):
    """Append the patch's names / exports / imports / data to its disc package (in memory) and return
    [(function path, Func)] for the script patches, ready for ue3script.decompile."""
    p = world.pkgs.get(patch.package)
    if p is None:
        raise PatchError(f"disc package {patch.package} is not loaded (UE3_EXTRA?)")
    base_names, base_exports, base_imports = len(p.names), len(p.exports), len(p.imports)
    p.names = p.names + patch.names
    data = bytearray(p.b)
    by_name = {}
    for name, blob in patch.new_objects:
        by_name.setdefault(name, []).append(blob)
    for e in patch.exports:
        e = dict(e)
        blobs = by_name.get(e["name"])
        if blobs:
            blob = blobs.pop(0)
            e["serial_offset"], e["serial_size"] = len(data), len(blob)
            data += blob
        p.exports.append(e)
    p.imports = p.imports + patch.imports
    paths = {}
    for i in range(base_exports):  # (review) disc functions only: an appended export may have no data
        if p.obj_class(i + 1) == "Function":
            paths.setdefault(p.obj_path(i + 1), i + 1)
    out = []
    code_at = []
    for name, path, code in patch.scripts:
        code_at.append(len(data))
        data += code
    p.b = bytes(data)
    for (name, path, code), at in zip(patch.scripts, code_at):
        key = path.split(".", 1)[1].replace(":", ".") if "." in path else path
        idx = paths.get(key)
        if idx is None:
            out.append((path, None))
            continue
        try:
            f = world.read_function(p, idx)
        except Exception:  # noqa: BLE001
            out.append((path, None))
            continue
        f.code_start, f.code_end = at, at + len(code)
        f.patched = True
        out.append((path, f))
    print(f"{patch.package}: +{len(patch.names)} names (from {base_names}), +{len(patch.exports)} exports "
          f"(from {base_exports}), +{len(patch.imports)} imports (from {base_imports}), "
          f"{len(patch.defaults)} changed defaults, {len(patch.enums)} enums, {len(patch.scripts)} script patches")
    return out


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    patch = ScriptPatch(open(sys.argv[1], "rb").read())
    mode = sys.argv[2]
    if mode == "list":
        print(f"package {patch.package}: {len(patch.names)} names, {len(patch.exports)} exports, "
              f"{len(patch.imports)} imports, {len(patch.new_objects)} new objects")
        for name, _ in patch.defaults:
            print(f"  default  {name}")
        for name, path, values in patch.enums:
            print(f"  enum     {path} ({len(values)} values)")
        for name, path, code in patch.scripts:
            print(f"  script   {path}  ({len(code)} bytes)")
        return
    rx = re.compile(sys.argv[3] if len(sys.argv) > 3 else ".")
    world = ue3script.World()
    total = bad = 0
    for path, f in apply(world, patch):
        if not rx.search(path):
            continue
        total += 1
        if f is None:
            print(f"== {path}: NEW function (no disc export) - not decoded")
            continue
        print(f"== TU {path}  flags={ue3script.flag_names(f.flags, ue3script.FUNC_FLAGS)} bytes={f.code_end - f.code_start}")
        wide = ue3script.wide_script(f.pkg)
        try:
            if not wide:  # locals_of reads the 575 property layout
                for l in ue3script.locals_of(f):
                    print("   " + l)
            lines, ok, consumed = ue3script.decompile(world, f)
            print("\n".join(lines))
            # Gears 3 / Judgment: the patch holds the bytecode's in-memory size of bytes (object references 8 bytes there,
            # 4 in the file form), so a decode that reached EndOfScript has read the whole function
            if wide and not ok and lines and lines[-1].endswith("<EndOfScript>"):
                ok = True
            if not ok:
                bad += 1
                print(f"  !! decode ended at 0x{consumed:X}, code size 0x{f.code_end - f.code_start:X}")
        except Exception as ex:  # noqa: BLE001
            bad += 1
            print(f"  !! {ex}")
    print(f"script patches decoded={total} failed={bad}")


if __name__ == "__main__":
    main()
