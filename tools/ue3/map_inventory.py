"""COGBox: what a (decompressed) map package asks of the renderer and memory - for shader warm-up lists and pool sizes.
Our code (MIT). Read-only; prints JSON: export counts by class, every material it exports or imports (path), every
texture it exports with its size in the package, and its streaming-level names.

python -I tools/ue3/map_inventory.py <pkg.upk>
"""
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ue3pkg import Pkg  # noqa: E402

MAT = ("Material", "MaterialInstanceConstant", "MaterialInstanceTimeVarying", "DecalMaterial", "MaterialInstance")


def main():
    p = Pkg(sys.argv[1])
    counts = collections.Counter()
    mats, textures, streaming = set(), [], []
    for i, e in enumerate(p.exports):
        cls = p.obj_class(i + 1)
        counts[cls] += 1
        if cls in MAT:
            mats.add(p.obj_path(i + 1))
        elif cls in ("Texture2D", "TextureCube", "LightMapTexture2D", "ShadowMapTexture2D", "TextureMovie"):
            textures.append((p.obj_path(i + 1), cls, e["serial_size"]))
        elif cls.startswith("LevelStreaming"):
            streaming.append(p.obj_path(i + 1))
    for i, im in enumerate(p.imports):
        if im.get("class") in MAT:
            mats.add(p.obj_path(-(i + 1)))
    out = {
        "package": os.path.basename(sys.argv[1]),
        "exports": len(p.exports),
        "classes": dict(counts.most_common(40)),
        "materials": sorted(mats),
        "texture_bytes": sum(t[2] for t in textures),
        "textures": len(textures),
        "largest_textures": sorted(textures, key=lambda t: -t[2])[:20],
        "streaming": streaming,
    }
    print(json.dumps(out))


if __name__ == "__main__":
    main()
