#!/usr/bin/env python3
"""Regrow an identity's hair with Sprite Forge (#758; owner, 13 Dec: "the hair and skin in the black player ...
does not look natural at all").  For a scalp style (haircards.SCALP_STYLES) the cards are rebuilt on the scalp cap
and the identity's skin atlas is tinted under them (haircards.scalp_tint), once - the material is marked.

    python3 arena-fc/Tools/regrow_hair.py [--prefix v5_] [--glb arena-fc/Data/models/soccer_player.glb]
"""
from __future__ import annotations

import argparse
import io
import os
import sys

import numpy as np
from PIL import Image

ARENA = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.abspath(os.path.join(ARENA, "..", "sprite_forge")))
from sforge import haircards as H  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge import lookmaps as LM  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402
from sforge.lookbuild import patch_glb  # noqa: E402
from sforge.tailor import read_parts, replace_parts  # noqa: E402

SCALP_COLOUR = {"v5_": (0.045, 0.035, 0.03)}       # near-black brown: the hair colour the tint goes towards


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--glb", default=os.path.join(ARENA, "Data", "models", "soccer_player.glb"))
    ap.add_argument("--prefix", default="v5_")
    ap.add_argument("--seed", type=int, default=16)
    ap.add_argument("--tint", action="store_true", help="also tint the scalp under the hair (an atlas with no hair painted)")
    a = ap.parse_args(argv)
    pre = a.prefix
    parts = {k: v for k, v in read_parts(a.glb, pre).items() if "_lod" not in k}
    body, hair = parts["body"], parts.get("hair")
    style = next((v for k, v in H.STYLE_OF.items() if hair is not None and hair.material.startswith(k)), None)
    if style not in H.SCALP_STYLES:
        print("%s: style %s is not grown on the scalp - nothing to do" % (pre, style))
        return 0
    heads = LM.head_joints(a.glb)
    # identity_hair with no shell: the scalp cap, the style's cards, the skin clearance
    hair_mat = hair.material
    parts_noshell = dict(parts)
    parts_noshell["hair"] = H.Part(hair.name, hair.V, hair.N, hair.UV, hair.J, hair.W, hair.F, material=hair_mat)
    skin_name = "skin_" + pre.rstrip("_")
    raw = LM.glb_images(a.glb)[skin_name]
    alb = np.asarray(Image.open(io.BytesIO(raw)).convert("RGB"), np.float32) / 255
    new, got, _ = H.identity_hair(parts_noshell, {}, heads, seed=a.seed, skin_atlas=alb)
    new["hair"].material = hair_mat
    lods = SL.lod_parts(new)
    add = dict(new)
    for k in (1, 2):
        add["hair_lod%d" % k] = lods["hair"][k - 1] if "hair" in lods else None
    print("%s: %s, %d cards, %d tris" % (pre, got, new["hair"].extras.get("cards", 0), len(new["hair"].F)))
    # the scalp under the hair, once
    j, _ = read_glb(a.glb)
    sm = next(m for m in j["materials"] if m["name"] == skin_name)
    done = sm.get("extras", {}).get("scalp_tint")
    tinted = {}
    dom0 = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    hv0 = body.V[np.isin(dom0, list(heads))]
    cap0 = H.scalp_cap(body, heads, np.array([0.0, hv0[:, 1].mean(), np.percentile(hv0[:, 2], 40)]))
    share = H.painted_share(body, alb, cap0)
    print("%s: %.0f%% of the scalp has hair painted on" % (pre, 100 * share))
    if (a.tint or share <= .1) and not done:
        dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
        hv = body.V[np.isin(dom, list(heads))]
        centre = np.array([0.0, hv[:, 1].mean(), np.percentile(hv[:, 2], 40)])
        cap = H.scalp_cap(body, heads, centre)
        out, mask = H.scalp_tint(alb, body, cap, SCALP_COLOUR.get(pre, (.05, .04, .035)))
        b = io.BytesIO()
        Image.fromarray((np.clip(out, 0, 1) * 255 + .5).astype(np.uint8)).save(b, "JPEG", quality=95)
        tinted[skin_name] = b.getvalue()
        print("%s: scalp tinted over %.1f%% of the atlas" % (skin_name, 100 * float((mask > .1).mean())))

    def swap(i, im, raw):
        return tinted.get(im.get("name"))
    replace_parts(a.glb, a.glb, {pre: add}, image_filter=swap if tinted else None)
    if tinted:
        def mark(jj):
            for m in jj["materials"]:
                if m["name"] == skin_name:
                    m.setdefault("extras", {})["scalp_tint"] = {"sprite_forge": "haircards.scalp_tint", "style": got, "issue": 758}
        patch_glb(a.glb, mark)
    return 0


if __name__ == "__main__":
    sys.exit(main())
