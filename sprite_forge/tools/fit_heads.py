"""Put generated heads (forge.py meshy hero) on the players of a game's squad GLB.  No credits, no GPU.

    python tools/fit_heads.py SQUAD.glb OUT.glb --sport soccer --map v0=v11,v1=v12
"""
import argparse
import io
import json
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, HERE)
from sforge import headfit as HF  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge import tailor as T  # noqa: E402


def png(a):
    f = io.BytesIO(); Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)).save(f, "PNG"); return f.getvalue()


def jpg(a):
    f = io.BytesIO(); Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)).save(f, "JPEG", quality=93, subsampling=0); return f.getvalue()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("glb"); ap.add_argument("out"); ap.add_argument("--sport", default="soccer"); ap.add_argument("--map", required=True)
    ap.add_argument("--base", help="the player whose body they all get (default: the one replaced)"); ap.add_argument("--tris", type=int, default=12000); a = ap.parse_args()
    root = os.path.join(HERE, "library_owned", "src", "meshy", "hero", a.sport)
    marks = json.load(open(os.path.join(HERE, "game_packs", "meshy", "head_marks_%s.json" % a.sport)))["marks"]
    by, imgs, lums = {}, {}, {}
    for pair in a.map.split(","):
        hero, slot = pair.split("="); pre = slot + "_"
        body, sheets, rep = HF.fit_head(os.path.join(root, hero), a.glb, pre, HF.Marks(**marks[hero]), tris=a.tris, base=a.base and a.base + "_")
        old = T.read_parts(a.glb, pre); new = {"body": body}; new.update(HF.drops(old))
        cur = {k: v for k, v in old.items() if "_lod" not in k and k not in new}; cur["body"] = body
        new["body_lod1"], new["body_lod2"] = SL.lod_parts(cur, log=print)["body"]
        by[pre] = new
        for k, v in sheets.items():
            imgs["skin_" + slot + k] = jpg(v) if k == "" else png(v)
        lums["skin_" + slot] = HF.tone(sheets[""][:, :sheets[""].shape[0]])
    T.replace_parts(a.glb, a.out, by, image_filter=lambda i, im, raw: imgs.get(im.get("name")))
    from sforge.lookbuild import patch_glb

    def tones(j):
        for m in j["materials"]:
            if m["name"] in lums:
                m.setdefault("extras", {}).update(skin_luminance=round(lums[m["name"]], 6), skin_shading_luminance=round(lums[m["name"]], 6), skin_tone_source="fit_heads (generated head)", whole_head=True)
    patch_glb(a.out, tones); print("wrote", a.out, os.path.getsize(a.out) // 1000000, "MB")


if __name__ == "__main__":
    main()
