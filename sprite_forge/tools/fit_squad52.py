#!/usr/bin/env python3
"""Fit the stored Meshy footballers to the 52-joint skeleton and store the result as Sprite Forge assets.

    python tools/fit_squad52.py                      # all fifteen
    python tools/fit_squad52.py --only gaelic_v0     # one

Reads  library_owned/src/meshy/hero/{gaelic,hurling}/v*/rigged.glb  (generated, fictional, owned).
The skeleton is squad52/rig.glb: the one the Gaelic and Aussie rules games share.
Writes library_owned/src/meshy/fitted/squad52/<name>.glb and index.json (sources, triangle counts, hashes).
The Gaelic game builds its squad from these files (its tools/build_sforge_players.py).
"""
import argparse
import hashlib
import json
import os
import sys

SF = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, SF)
from sforge import squadfit as SQ  # noqa: E402

MESHY = os.path.join(SF, "library_owned", "src", "meshy")
OUT = os.path.join(MESHY, "fitted", "squad52")
RIG = os.path.join(OUT, "rig.glb")
# some pull their socks up, some do not
PLAYERS = {
    "gaelic_v0": SQ.Fit(sock_top=0.455), "gaelic_v1": SQ.Fit(sock_top=0.36), "gaelic_v2": SQ.Fit(sock_top=0.42),
    "gaelic_v3": SQ.Fit(sock_top=0.46), "gaelic_v4": SQ.Fit(sock_top=0.34),
    "gaelic_v5": SQ.Fit(sock_top=0.44), "gaelic_v6": SQ.Fit(sock_top=0.40), "gaelic_v7": SQ.Fit(sock_top=0.38), "gaelic_v8": SQ.Fit(sock_top=0.45),
    "hurling_v0": SQ.Fit(sock_top=0.37), "hurling_v1": SQ.Fit(sock_top=0.45), "hurling_v2": SQ.Fit(sock_top=0.46),
    "hurling_v3": SQ.Fit(sock_top=0.43, waist=-0.012), "hurling_v4": SQ.Fit(sock_top=0.40), "hurling_v5": SQ.Fit(sock_top=0.44)}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", nargs="*", default=list(PLAYERS))
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--rig", default=RIG, help="GLB that owns the skeleton")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rig = SQ.read_rig(a.rig)
    index_path = os.path.join(a.out, "index.json")
    index = json.load(open(index_path)) if os.path.exists(index_path) else {
        "licence": "LicenseRef-Owned-Meshy", "ai_generated_not_scan": True, "no_real_likeness": True,
        "skeleton": "52 joints, MakeHuman names", "tool": "sprite_forge/tools/fit_squad52.py", "players": {}}
    for name in a.only:
        sport, v = name.split("_")
        player = SQ.fit_player(os.path.join(MESHY, "hero", sport, v), rig, PLAYERS[name])
        blob = SQ.write_player(os.path.join(a.out, name + ".glb"), player, a.rig, name, f"meshy/hero/{sport}/{v}")
        index["players"][name] = {"source": f"meshy/hero/{sport}/{v}", "sock_top_m": PLAYERS[name].sock_top,
                                  "triangles": {k: len(p.F) for k, p in player["parts"].items()},
                                  "bytes": len(blob), "sha256": hashlib.sha256(blob).hexdigest()}
        print(name, sum(len(p.F) for p in player["parts"].values()), "triangles", round(len(blob) / 1e6, 2), "MB", flush=True)
    index["players"] = dict(sorted(index["players"].items()))
    with open(index_path, "w") as f:
        json.dump(index, f, indent=1)
        f.write("\n")


if __name__ == "__main__":
    main()
