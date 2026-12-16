#!/usr/bin/env python3
"""Derive a new squad identity from an existing one in a different skin tone (#758; owner, 13 Dec: the dark-skinned
players got mid-brown faces - only one of 13 identities had deep skin).

The source's geometry (head, body, kit, eyes, lashes, beard) is copied under a new prefix; its skin atlas is moved to
the tone of a reference identity with Sprite Forge's Lab colour transfer (sforge.skintone.retone) at a chosen
lightness, and wired with the source's normal and ORM maps (same geometry, same detail).  Hair is either the
source's own cards and base shell, or a short cut drawn as a Sprite Forge hair shell (regrow_hair.py, sforge.hairshell).
Moved from the game's tools (owner, 14 Dec: feed every change back into Sprite Forge).
Idempotent: a prefix that already exists is left alone.

    python3 sprite_forge/tools/derive_identity.py --glb GAME/Data/models/soccer_player.glb --src v9_ --dst v15_ --tone v5_ \
        --lightness 24 [--hair keep|coils]
"""
from __future__ import annotations

import argparse
import copy
import io
import json
import os
import subprocess
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from sforge import lookmaps as LM  # noqa: E402
from sforge import skintone as ST  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402
from sforge.lookbuild import patch_glb  # noqa: E402
from sforge.tailor import read_parts, replace_parts  # noqa: E402



def atlas(glb, name, size=None):
    im = Image.open(io.BytesIO(LM.glb_images(glb)[name])).convert("RGB")
    if size:
        im = im.resize((size, size), Image.LANCZOS)
    return np.asarray(im, np.float32) / 255


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--glb", required=True)
    ap.add_argument("--src", required=True)
    ap.add_argument("--dst", required=True)
    ap.add_argument("--tone", default="v5_", help="identity whose skin undertone and spread to take")
    ap.add_argument("--lightness", type=float, help="Lab L* of the new skin (default: the tone identity's)")
    ap.add_argument("--hair", default="keep", choices=["keep", "coils"])
    ap.add_argument("--eyes", default="eyes_brown", help="eye material (deep-skinned identities: dark brown irises)")
    a = ap.parse_args(argv)
    src, dst = a.src, a.dst
    sid, did = src.rstrip("_"), dst.rstrip("_")
    if read_parts(a.glb, dst):
        print("%s exists - left as it is" % dst)
        return 0
    parts = read_parts(a.glb, src)
    if "body" not in parts:
        print("no %sbody" % src)
        return 1
    # the skin, moved to the tone
    sa = atlas(a.glb, "skin_" + sid)
    ta = atlas(a.glb, "skin_" + a.tone.rstrip("_"), size=sa.shape[0])
    tb = read_parts(a.glb, a.tone)["body"]
    cov_s = ST.uv_mask(sa.shape, parts["body"].UV, parts["body"].F)
    cov_t = ST.uv_mask(ta.shape, tb.UV, tb.F)
    tm, ts = ST.lab_stats(ta, cov_t)
    new = ST.retone(sa, tm, ts, a.lightness, cov_s)
    b = io.BytesIO()
    Image.fromarray((new * 255 + .5).astype(np.uint8)).save(b, "JPEG", quality=95)
    skin_img = "skin_" + did
    print("%s: skin from %s in %s's tone at L* %.1f -> luminance %.3f" % (dst, src, a.tone, a.lightness or tm[0], ST.luminance(new, cov_s)))
    add = {}
    for name, p in parts.items():
        if a.hair == "coils" and name.startswith("hairinner"):
            continue                                      # the coiled crop has no base shell
        q = copy.copy(p)
        if p.material == "skin_" + sid:
            q.material = skin_img
        elif p.material == "hair_cards_" + sid:
            q.material = "hair_cards_" + did
        elif p.material.startswith("eyes_") and a.eyes:
            q.material = a.eyes
        add[name] = q
    replace_parts(a.glb, a.glb, {dst: add}, images={skin_img: (b.getvalue(), "image/jpeg")})

    def wire(j):
        mats = j["materials"]
        first = {}
        for k, m in enumerate(mats):
            first.setdefault(m["name"], k)
        img_ix = {im.get("name"): k for k, im in enumerate(j["images"])}
        texs = j.setdefault("textures", [])
        texs.append({"source": img_ix[skin_img], "sampler": 0, "name": skin_img})
        t_new = len(texs) - 1
        # skin_<dst>: the source's full material (normal, ORM) with the new colour; its LOD2 twin without normals
        for nm_src, nm_dst, recolour in (("skin_" + sid, skin_img, True), ("hair_cards_" + sid, "hair_cards_" + did, False)):
            if nm_src not in first or nm_dst not in first:
                continue
            full = copy.deepcopy(mats[first[nm_src]])
            full["name"] = nm_dst
            full.setdefault("extras", {}).pop("lod2_of", None)
            if recolour:
                full["pbrMetallicRoughness"]["baseColorTexture"] = {"index": t_new}
                full["extras"]["derived"] = {"from": sid, "tone": a.tone.rstrip("_"), "lightness": a.lightness,
                                             "sprite_forge": "skintone.retone", "issue": 758}
            mats[first[nm_dst]] = full
        lod2_twin = None
        for nd in j["nodes"]:
            nm = nd.get("name", "")
            if not nm.startswith(dst) or "mesh" not in nd or not nm.endswith("_lod2"):
                continue
            for pr in j["meshes"][nd["mesh"]]["primitives"]:
                if pr.get("material") == first.get(skin_img):
                    if lod2_twin is None:
                        c = copy.deepcopy(mats[first[skin_img]])
                        c.pop("normalTexture", None)
                        c.setdefault("extras", {}).update({"lod2_of": first[skin_img], "normal_map": False})
                        mats.append(c)
                        lod2_twin = len(mats) - 1
                    pr["material"] = lod2_twin
    patch_glb(a.glb, wire)
    if a.hair == "coils":
        r = subprocess.run([sys.executable, os.path.join(HERE, "regrow_hair.py"), "--glb", a.glb, "--prefix", dst, "--style", "coils"], text=True, capture_output=True)
        print(r.stdout.strip() or r.stderr.strip())
        if r.returncode:
            return r.returncode
    return 0


if __name__ == "__main__":
    sys.exit(main())
