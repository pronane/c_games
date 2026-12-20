#!/usr/bin/env python3
"""Replace identities' shirts and shorts with new garments made from their bodies (sforge.garment), LODs included,
in place.  Owner, 19 Dec: new assets, not more fixes to the old kit.

    python3 sprite_forge/tools/build_kit.py --glb GAME/Data/models/soccer_player.glb \\
        [--ids v0,v6] [--builds BUILDS_DIR --map v0=sp000,v6=sp028]

Identities with a synthetic-person capture (--map, BUILDS_DIR/<id>/out/<id>.glb) get their own athletic torso under
the shirt; the rest a footballer of their height.
"""
from __future__ import annotations

import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import garment as GM  # noqa: E402
from sforge import tailor as T  # noqa: E402


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    ap.add_argument("--ids", help="comma list (default: every identity)")
    ap.add_argument("--builds", help="synthetic-person builds folder")
    ap.add_argument("--map", default="", help="vN=personid,...")
    ap.add_argument("--also", action="append", default=[], help="another GLB of the same identities (the web build): "
                    "the same new parts go into it for the identities it has")
    a = ap.parse_args(argv)
    from sforge.glbpack import read_glb
    j, _ = read_glb(a.glb)
    ids = a.ids.split(",") if a.ids else sorted(
        {m.group(1) for n in j["nodes"] for m in [re.match(r"^(v\d+)_body$", n.get("name", ""))] if m and "mesh" in n},
        key=lambda t: int(t[1:]))
    who = dict(kv.split("=") for kv in a.map.split(",") if kv)
    by_prefix = {}
    for v in ids:
        b = None
        if v in who and a.builds:
            b = os.path.join(a.builds, who[v], "out", who[v] + ".glb")
        parts = GM.build(a.glb, v + "_", b)
        by_prefix[v + "_"] = GM.game_parts(parts)
    T.replace_parts(a.glb, a.glb, by_prefix)
    for other in a.also:
        oj, _ = read_glb(other)
        have = {n.get("name", "") for n in oj["nodes"]}
        # only the identities that GLB ships (the web build lists its variants)
        variants = ((oj.get("asset", {}).get("extras", {}) or {}).get("arena_fc", {}) or {}).get("variants")
        sub = {}
        for pre, parts in by_prefix.items():
            if pre + "body" in have and (not variants or pre.rstrip("_") in variants):
                ships = set(T.read_parts(other, pre))           # only the levels that GLB ships (web: LOD1/LOD2)
                sub[pre] = {k: q for k, q in parts.items() if k in ships}
        if sub:
            T.replace_parts(other, other, sub)
            print("%s: %s" % (os.path.basename(other), ", ".join(sorted(sub))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
