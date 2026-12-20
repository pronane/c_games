#!/usr/bin/env python3
"""Regrow an identity's short hair as a Sprite Forge hair shell, from a haircut recipe (#758).

Owner, 14 Dec: the close crops grown as cards read as ragged black flakes; the first shells read as a bowl cut
("look at haircuts online, generate synthetic haircuts and use them via Sprite Forge").  Every identity with a short
cut gets sforge.hairshell generated from its recipe in sforge.haircuts (top length, fade height and finish, burst,
fringe, line-up, texture): the scalp above a hairline set from the eyes, lifted by the cut's thickness, with its own
strand texture, normal and ORM maps, and LODs.  No skin atlas is touched (a scalp tint changed the skin tone the game's
face picker reads).  Re-running replaces the shell and its textures in place.

    python3 sprite_forge/tools/regrow_hair.py --glb GAME/Data/models/soccer_player.glb --all
    python3 sprite_forge/tools/regrow_hair.py --glb ... --prefix v14_ --cut french_crop_high_fade
    python3 sprite_forge/tools/regrow_hair.py --list                 # the catalogue
    python3 sprite_forge/tools/regrow_hair.py --glb ... --all --web GAME/Data/models/soccer_player_web.glb

Moved from the game's tools (owner, 14 Dec: feed every change back into Sprite Forge).
"""
from __future__ import annotations

import argparse
import io
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import haircards as H  # noqa: E402
from sforge import haircuts as HC  # noqa: E402
from sforge import hairshell as HS  # noqa: E402
from sforge import lookmaps as LM  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402
from sforge.lookbuild import patch_glb  # noqa: E402
from sforge.tailor import read_parts, replace_parts  # noqa: E402


def short_cut_identities(glb):
    """{prefix: cut name} of the identities with a short cut: shells already (the squad's assignment, else their
    recorded cut) and scalp-style cards (haircards.SCALP_STYLES)."""
    j, _ = read_glb(glb)
    mats = j.get("materials", [])
    out = {}
    for n in j["nodes"]:
        nm = n.get("name", "")
        if not nm.endswith("_hair") or "mesh" not in n:
            continue
        m = mats[j["meshes"][n["mesh"]]["primitives"][0]["material"]]
        pre = nm[:-len("hair")]
        tag = pre.rstrip("_")
        if m["name"].startswith("hair_shell_"):
            ex = m.get("extras", {})
            out[pre] = HC.IDENTITY_CUTS.get(tag) or ex.get("hair_cut") or HC.STYLE_CUT.get(ex.get("hair_style"), "crew_cut_taper")
            continue
        style = next((v for k, v in H.STYLE_OF.items() if m["name"].startswith(k)), None)
        if style in H.SCALP_STYLES or tag in HC.IDENTITY_CUTS:     # scalp-style cards, or assigned a recipe cut
            out[pre] = HC.IDENTITY_CUTS.get(tag) or HC.STYLE_CUT.get(style, "crew_cut_taper")
    # an identity assigned a cut but with no hair at all (a clean-shaven synthetic face swapped in, 15 Dec: its old
    # hair parts are dropped) gets its cut too
    bodies = {n.get("name", "")[:-len("body")] for n in j["nodes"] if n.get("name", "").endswith("_body") and "mesh" in n}
    for tag, name in HC.IDENTITY_CUTS.items():
        if tag + "_" in bodies:
            out.setdefault(tag + "_", name)
    return out


def _jpg(a, size=None, q=90):
    from PIL import Image
    im = Image.fromarray(a)
    if size:
        im = im.resize((size, size), Image.LANCZOS)
    b = io.BytesIO()
    im.save(b, "JPEG", quality=q)
    return b.getvalue()


def regrow(glb, pre, cut_name, seed=16, log=print, part_name="hair"):
    """Grow cut `cut_name` on identity `pre` as part `part_name` ("hair", or "hairalt" for the face's second cut)."""
    c = HC.cut(cut_name)
    parts = {k: v for k, v in read_parts(glb, pre).items() if "_lod" not in k}
    body, eyes = parts["body"], parts.get("eyes")
    if eyes is None:
        raise SystemExit("%s: no eyes - the hairline is set from them" % pre)
    heads = LM.head_joints(glb)
    tag = pre.rstrip("_")
    mat_name = img_name = "hair_shell_" + tag + ("" if part_name == "hair" else "_alt")
    shell, _ = HS.shell_part(body, heads, eyes.V, c, name=part_name, material=mat_name)
    rgba, nrm, orm = HS.shell_texture(c, shell, seed=seed, maps=True)
    cov = HS.coverage(shell, rgba)
    log("%s: %s, %d tris, coverage %s" % (pre, c["name"], len(shell.F), {k: round(v, 2) for k, v in cov.items()}))
    lods = SL.lod_parts({"hair": shell})
    add = {part_name: shell}
    # an identity moving off strip hair (cards over a "hairinner" base) loses the base too
    present = set(read_parts(glb, pre))
    if part_name == "hair":
        for suf in ("", "_lod1", "_lod2"):
            if "hairinner" + suf in present:
                add["hairinner" + suf] = None
    for k in (1, 2):
        lp = lods["hair"][k - 1] if "hair" in lods else None
        if lp is not None:
            lp.name = "%s_lod%d" % (part_name, k)
            lp.material = mat_name
        add["%s_lod%d" % (part_name, k)] = lp
    materials = {mat_name: {"color": [.8, .8, .8], "roughness": .75, "image": img_name, "alpha": "BLEND"}}
    # colour keeps its alpha (PNG); the normal map as a fine JPEG, the near-flat ORM at half size (file size, #557)
    new = {img_name: (HS.png_bytes(rgba), "image/png"), img_name + "_normal": (_jpg(nrm, q=92), "image/jpeg"),
           img_name + "_orm": (_jpg(orm, size=512), "image/jpeg")}
    have = set(LM.glb_images(glb))
    # images already in the file (a re-run) are replaced in place; the others are added
    replace_parts(glb, glb, {pre: add}, materials=materials,
                  images={k: v for k, v in new.items() if k not in have},
                  image_filter=lambda i, im, raw: new[im.get("name")][0] if im.get("name") in new and im.get("name") in have else None)

    def mark(jj):
        # the shell's normal and ORM maps: textures and the material's slots
        ix = {im.get("name"): k for k, im in enumerate(jj.get("images", []))}
        texs = jj.setdefault("textures", [])

        def tex(name):
            for k, t in enumerate(texs):
                if t.get("source") == ix[name]:
                    return k
            texs.append({"source": ix[name], "sampler": 0})
            return len(texs) - 1
        for m in jj["materials"]:
            if m["name"] == mat_name:
                m["normalTexture"] = {"index": tex(img_name + "_normal")}
                m.setdefault("pbrMetallicRoughness", {})["metallicRoughnessTexture"] = {"index": tex(img_name + "_orm")}
                m["occlusionTexture"] = {"index": tex(img_name + "_orm")}
                m["alphaMode"] = "BLEND"                  # the game draws it blended over a depth pre-pass
                m.pop("alphaCutoff", None)
                ex = m.setdefault("extras", {})
                ex.pop("alpha_to_coverage", None)
                ex.update({"hair_shell": True, "hair_cut": c["name"], "hair_style": c["name"],
                           "sprite_forge": "hairshell+haircuts", "issue": 758})
    patch_glb(glb, mark)
    return cov


def clean_under_cuts(glb, pre, cuts, log=print):
    """Painted hair off the skin under every cut this identity wears (#758: v4's blond paint showed through his
    fade as an olive band).  sforge.scalpclean stores the face's tone first if it has none."""
    from sforge import scalpclean as SC
    import numpy as np
    parts = {k: v for k, v in read_parts(glb, pre).items() if "_lod" not in k}
    body, eyes = parts["body"], parts["eyes"]
    heads = LM.head_joints(glb)
    # the cuts' own footprints and the whole scalp region round them (paint below a shorter new hairline shows too)
    faces = np.concatenate([body.F[HS.hairline_faces(body, heads, eyes.V, HC.cut(c))] for c in cuts]
                           + [body.F[HS.scalp_region_faces(body, heads, eyes.V)]])
    # and strong paint on the rest of the head and neck: the strip hair that hid it is gone (v1's ginger temples)
    return SC.clean_identity(glb, pre, faces, log=log, forehead_faces=body.F[HS.forehead_faces(body, heads, eyes.V)],
                             outer_faces=body.F[HS.head_skin_faces(body, LM.head_neck_joints(glb), eyes.V)])


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--prefix")
    g.add_argument("--all", action="store_true")
    g.add_argument("--list", action="store_true")
    ap.add_argument("--cut", choices=sorted(HC.CUTS), help="haircut recipe (default: the identity's assignment)")
    ap.add_argument("--seed", type=int, default=16)
    ap.add_argument("--web", help="also re-split this web-tier GLB from --glb (lookbuild.web_split, 9 identities) "
                                   "with the shells' detail maps flat (web texture budget)")
    a = ap.parse_args(argv)
    if a.list:
        for k, v in HC.CUTS.items():
            print("%-24s top %2.0f mm, %s fade%s, fringe %s, %s%s" % (
                k, v["top_len"] * 1e3, v["fade"], " (skin)" if v["skin"] else "", v["fringe_style"], v["texture"],
                ", lined up" if v["line_up"] else ""))
        return 0
    if not a.glb or not (a.prefix or a.all):
        ap.error("--glb and one of --prefix / --all are required")
    todo = short_cut_identities(a.glb)
    if a.prefix:
        todo = {a.prefix: a.cut or todo.get(a.prefix) or "crew_cut_taper"}
    for pre, name in sorted(todo.items()):
        regrow(a.glb, pre, a.cut or name, seed=a.seed)
        alt = HC.IDENTITY_ALT_CUTS.get(pre.rstrip("_"))
        if alt and not a.cut:
            regrow(a.glb, pre, alt, seed=a.seed + 1, part_name="hairalt")
        clean_under_cuts(a.glb, pre, [a.cut or name] + ([alt] if alt and not a.cut else []))
    if a.web:
        from sforge import lookbuild as LB
        LB.web_split(a.glb, a.web, web_identities=9)
        HS.web_tier(a.web)
    return 0


if __name__ == "__main__":
    sys.exit(main())
