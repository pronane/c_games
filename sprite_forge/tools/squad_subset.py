#!/usr/bin/env python3
"""A squad GLB cut down to some of its identities, without animations: how synthetic people (synth_squad) travel
to a game's rebuild (Arena FC Tools/add_identities.py --src) without carrying the whole squad and its clips.

    python3 tools/squad_subset.py SQUAD.glb OUT.glb --keep v9,v12,v15
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import lookbuild as LB  # noqa: E402
from sforge import tailor as T  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402


def _drop_unused_materials(j):
    """materials no kept mesh uses go (dedupe_and_prune then drops their textures and images)"""
    used = sorted({p["material"] for m in j["meshes"] for p in m["primitives"] if "material" in p})
    new = {o: n for n, o in enumerate(used)}
    j["materials"] = [j["materials"][o] for o in used]
    for m in j["meshes"]:
        for p in m["primitives"]:
            if "material" in p:
                p["material"] = new[p["material"]]
    # textures and images no kept material uses
    refs = []

    def walk(o):
        if isinstance(o, dict):
            if "index" in o:                     # a textureInfo (baseColorTexture, normalTexture ...)
                refs.append(o)
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(j["materials"])
    tex = sorted({r["index"] for r in refs})
    tnew = {o: n for n, o in enumerate(tex)}
    for r in refs:
        r["index"] = tnew[r["index"]]
    j["textures"] = [j["textures"][o] for o in tex]
    imgs = sorted({t["source"] for t in j["textures"]})
    inew = {o: n for n, o in enumerate(imgs)}
    for t in j["textures"]:
        t["source"] = inew[t["source"]]
    j["images"] = [j["images"][o] for o in imgs]


def main(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument("glb"); a.add_argument("out"); a.add_argument("--keep", required=True)
    args = a.parse_args(argv)
    keep = {k.rstrip("_") + "_" for k in args.keep.split(",")}
    j, _ = read_glb(args.glb)
    drop = {}
    for nd in j["nodes"]:
        m = re.match(r"(v\d+_)(.+)$", nd.get("name", ""))
        if "mesh" in nd and m and m.group(1) not in keep:
            drop.setdefault(m.group(1), {})[m.group(2)] = None
    T.replace_parts(args.glb, args.out, drop)
    LB.patch_glb(args.out, lambda jj: jj.__setitem__("animations", []))
    LB.patch_glb(args.out, _drop_unused_materials)
    T.replace_parts(args.out, args.out, {})           # rebuilds the buffer: the dropped images' bytes go
    LB.dedupe_and_prune(args.out)
    print("wrote %s (%.1f MB): %s" % (args.out, os.path.getsize(args.out) / 1e6, ",".join(sorted(keep))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
