"""Mends the far levels of a squad that is already built: skin and shirt tails that come through the coarse socks and shorts go back under
them (sforge/skinlod.tuck).  Full-detail meshes, textures, clips and triangle counts are not touched.

    python3 tools/tuck_levels.py soccer_player.glb out.glb [--tuck-only]
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import skinlod as SL, tailor as T  # noqa: E402


KIT = ("jersey", "shorts", "socks")


def mend(P, kit=True):
    """{part or part_lodN: Part} of one player -> the far parts that changed.  `kit`: the far shirt, shorts and socks
    are made afresh from the full-detail ones first (not once a shirt has its rib collar: tools/build_faces makes its own far ones)."""
    parts = {k: v for k, v in P.items() if "_lod" not in k}
    lv = {k: [P.get("%s_lod%d" % (k, i)) for i in (1, 2)] for k in parts}
    was = {k: list(v) for k, v in lv.items()}
    if kit:
        lv.update(SL.lod_parts({k: parts[k] for k in KIT if k in parts}))
    SL.tuck_levels(parts, lv)
    return {"%s_lod%d" % (k, i + 1): v[i] for k, v in lv.items() for i in range(2) if v[i] is not None and v[i] is not was[k][i]}


def main(src, out, *how):
    names = [n.get("name", "") for n in T.read_glb(src)[0]["nodes"]]
    pre = sorted({m.group(1) for m in (re.match(r"(v\d+_)body$", n) for n in names) if m}, key=lambda s: int(s[1:-1]))
    T.replace_parts(src, out, {p: mend(T.read_parts(src, p), "--tuck-only" not in how) for p in pre})
    print("%d players mended -> %s" % (len(pre), out))


if __name__ == "__main__":
    main(*sys.argv[1:])
