#!/usr/bin/env python3
"""Regrow an identity's facial hair from a grooming recipe (sforge.facialhair, #758).

Owner, 14 Dec: v14's moustache "is like someone put a marker on the face and started scribbling"; the beards of v1,
v2 and v5 were blocky painted shells (beardshell0/1) with cards on top (facialhair).  Each bearded identity gets one
generated layer over the face skin instead: its recipe's moustache, chin and cheek zones, short strands growing
down, stubble as fine dots, normal and ORM maps, and LODs.  The old beard shells and cards are removed.  No skin atlas
is touched (the game's face picker reads its tone from it).  Re-running replaces the layer and its textures in place.

    python3 sprite_forge/tools/regrow_beard.py --glb GAME/Data/models/soccer_player.glb --all [--web WEB.glb]
    python3 sprite_forge/tools/regrow_beard.py --glb ... --prefix v14_ --beard heavy_stubble
    python3 sprite_forge/tools/regrow_beard.py --list
"""
from __future__ import annotations

import argparse
import io
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import facialhair as FH  # noqa: E402
from sforge import hairshell as HS  # noqa: E402
from sforge import lookmaps as LM  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402
from sforge.lookbuild import patch_glb  # noqa: E402
from sforge.tailor import read_parts, replace_parts  # noqa: E402

OLD = ("beardshell0", "beardshell1", "facialhair")


def _jpg(a, size=None, q=90):
    from PIL import Image
    im = Image.fromarray(a)
    if size:
        im = im.resize((size, size), Image.LANCZOS)
    b = io.BytesIO()
    im.save(b, "JPEG", quality=q)
    return b.getvalue()


def regrow(glb, pre, name, seed=21, log=print):
    b = FH.beard(name)
    parts = {k: v for k, v in read_parts(glb, pre).items() if "_lod" not in k}
    body, eyes = parts["body"], parts.get("eyes")
    if eyes is None:
        raise SystemExit("%s: no eyes - the face frame is set from them" % pre)
    tag = pre.rstrip("_")
    mat = img = "beard_" + tag
    part, dens, length = FH.face_part(body, FH.face_joints(glb), eyes.V, b, material=mat)
    rgba, nrm, orm = FH.beard_texture(b, part, dens, length, seed=seed, maps=True)
    log("%s: %s, %d tris, %.0f%% of its texels hair" % (pre, b["name"], len(part.F), 100 * float((rgba[..., 3] > 114).mean())))
    lods = SL.lod_parts({"facialhair": part})
    add = {"facialhair": part}
    for k in (1, 2):
        lp = lods["facialhair"][k - 1] if "facialhair" in lods else None
        if lp is not None:
            lp.material = mat
        add["facialhair_lod%d" % k] = lp
    # the old painted beard shells and their LODs go
    present = set(read_parts(glb, pre))
    for o in ("beardshell0", "beardshell1"):
        for suf in ("", "_lod1", "_lod2"):
            if o + suf in present:
                add[o + suf] = None
    materials = {mat: {"color": [.8, .8, .8], "roughness": .85, "image": img, "alpha": "BLEND"}}
    new = {img: (HS.png_bytes(rgba), "image/png"), img + "_normal": (_jpg(nrm, q=92), "image/jpeg"),
           img + "_orm": (_jpg(orm, size=512), "image/jpeg")}
    have = set(LM.glb_images(glb))
    replace_parts(glb, glb, {pre: add}, materials=materials,
                  images={k: v for k, v in new.items() if k not in have},
                  image_filter=lambda i, im, raw: new[im.get("name")][0] if im.get("name") in new and im.get("name") in have else None)

    def mark(jj):
        ix = {im.get("name"): k for k, im in enumerate(jj.get("images", []))}
        texs = jj.setdefault("textures", [])

        def tex(nm):
            for k, t in enumerate(texs):
                if t.get("source") == ix[nm]:
                    return k
            texs.append({"source": ix[nm], "sampler": 0})
            return len(texs) - 1
        for m in jj["materials"]:
            if m["name"] == mat:
                m["normalTexture"] = {"index": tex(img + "_normal")}
                m.setdefault("pbrMetallicRoughness", {})["metallicRoughnessTexture"] = {"index": tex(img + "_orm")}
                m["occlusionTexture"] = {"index": tex(img + "_orm")}
                m["alphaMode"] = "BLEND"
                m.pop("alphaCutoff", None)
                m.setdefault("extras", {}).update({"facial_hair": True, "beard": b["name"],
                                                   "sprite_forge": "facialhair", "issue": 758})
    patch_glb(glb, mark)
    # painted hair under the layer (v14's painted moustache) would show through stubble: clean it (#758)
    from sforge import scalpclean as SC
    import numpy as np
    body2 = read_parts(glb, pre)["body"]
    faces = body2.F[FH.face_rows(body2, FH.face_joints(glb), eyes.V, b)]
    SC.clean_identity(glb, pre, faces, log=log,
                      forehead_faces=body2.F[HS.forehead_faces(body2, LM.head_joints(glb), eyes.V)],
                      outer_faces=body2.F[HS.head_skin_faces(body2, LM.head_neck_joints(glb), eyes.V)])


def bearded(glb):
    """Prefixes with facial hair now (old shells/cards or a generated layer), plus the squad's assignments."""
    j, _ = read_glb(glb)
    out = set()
    for n in j["nodes"]:
        nm = n.get("name", "")
        for o in OLD:
            if nm.endswith("_" + o):
                out.add(nm[:-len(o)])
    out |= {k + "_" for k in FH.IDENTITY_BEARDS}
    return sorted(out)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--prefix")
    g.add_argument("--all", action="store_true")
    g.add_argument("--list", action="store_true")
    ap.add_argument("--beard", choices=sorted(FH.BEARDS))
    ap.add_argument("--seed", type=int, default=21)
    ap.add_argument("--web", help="re-split this web-tier GLB from --glb afterwards, with flat detail maps")
    a = ap.parse_args(argv)
    if a.list:
        for k, v in FH.BEARDS.items():
            print("%-18s moustache %4.1f mm (%s), chin %4.1f, cheeks %4.1f, %s line%s" % (
                k, v["moustache"] * 1e3, v["moustache_style"], v["chin"] * 1e3, v["cheeks"] * 1e3, v["line"],
                ", stubble" if v["stubble"] else ""))
        return 0
    if not a.glb or not (a.prefix or a.all):
        ap.error("--glb and one of --prefix / --all are required")
    todo = [a.prefix] if a.prefix else bearded(a.glb)
    for pre in todo:
        name = a.beard or FH.IDENTITY_BEARDS.get(pre.rstrip("_"))
        if not name:
            print("%s: no beard recipe assigned - left as it is" % pre)
            continue
        regrow(a.glb, pre, name, seed=a.seed)
    if a.web:
        from sforge import lookbuild as LB
        LB.web_split(a.glb, a.web, web_identities=9)
        HS.web_tier(a.web)
    return 0


if __name__ == "__main__":
    sys.exit(main())
