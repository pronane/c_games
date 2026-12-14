#!/usr/bin/env python3
"""Regrow an identity's short hair as a Sprite Forge hair shell (#758).

Owner, 14 Dec (A40 face check): the close crops grown as cards read as ragged black flakes, lopsided and bald at
the front-left.  Every identity whose cut is a scalp style (haircards.SCALP_STYLES: buzz, crop, coils) gets
sforge.hairshell instead: the scalp above a hairline set from the eyes, lifted 1-2 mm, with its own strand texture
(alpha fading at a ragged hairline) and its LODs.  Under it the skin atlas is tinted towards the hair once
(haircards.scalp_tint over the same faces) so the gaps between strands read as hair, not skin; the skin material
is marked so a re-run does not tint twice.

    python3 sprite_forge/tools/regrow_hair.py --glb GAME/Data/models/soccer_player.glb --prefix v14_
    python3 sprite_forge/tools/regrow_hair.py --glb ... --all          # every scalp-style identity

Moved from the game's tools (owner, 14 Dec: feed every change back into Sprite Forge).
"""
from __future__ import annotations

import argparse
import io
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import haircards as H  # noqa: E402
from sforge import hairshell as HS  # noqa: E402
from sforge import lookmaps as LM  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402
from sforge.lookbuild import patch_glb  # noqa: E402
from sforge.tailor import read_parts, replace_parts  # noqa: E402

TINT = (.06, .045, .035)          # the scalp under a crop: near-black brown (the shell itself is tinted per player)
# no scalp tint (14 Dec): crop and coils shells are opaque inside the hairline, and a tint changed the skin atlas the
# game reads each face's tone from (the face picker moved players onto other faces).  A buzz shows its own scalp.
TINT_STRENGTH = {"buzz": 0.0, "crop": 0.0, "coils": 0.0}


def scalp_identities(glb):
    """{prefix: style} of the identities whose hair is a scalp style (by their hair material)."""
    j, _ = read_glb(glb)
    mats = j.get("materials", [])
    out = {}
    for n in j["nodes"]:
        nm = n.get("name", "")
        if not nm.endswith("_hair") or "mesh" not in n:
            continue
        m = mats[j["meshes"][n["mesh"]]["primitives"][0]["material"]]
        pre = nm[:-len("hair")]
        if m["name"].startswith("hair_shell_"):                 # already a shell: its style is on the material
            out[pre] = m.get("extras", {}).get("hair_style", "crop")
            continue
        style = next((v for k, v in H.STYLE_OF.items() if m["name"].startswith(k)), None)
        if style in H.SCALP_STYLES:
            out[pre] = style
    return out


def regrow(glb, pre, style, seed=16, log=print):
    parts = {k: v for k, v in read_parts(glb, pre).items() if "_lod" not in k}
    body, eyes = parts["body"], parts.get("eyes")
    if eyes is None:
        raise SystemExit("%s: no eyes - the hairline is set from them" % pre)
    heads = LM.head_joints(glb)
    tag = pre.rstrip("_")
    mat_name, img_name = "hair_shell_" + tag, "hair_shell_" + tag
    shell, _ = HS.shell_part(body, heads, eyes.V, style, material=mat_name)
    rgba, nrm, orm = HS.shell_texture(style, shell, seed=seed, maps=True)
    cov = HS.coverage(shell, rgba)
    log("%s: %s shell, %d tris, coverage %s" % (pre, style, len(shell.F), {k: round(v, 2) for k, v in cov.items()}))
    lods = SL.lod_parts({"hair": shell})
    add = {"hair": shell}
    for k in (1, 2):
        add["hair_lod%d" % k] = lods["hair"][k - 1] if "hair" in lods else None
        if add["hair_lod%d" % k] is not None:
            add["hair_lod%d" % k].material = mat_name
    # the scalp under the shell, once
    j, _ = read_glb(glb)
    skin_name = "skin_" + tag
    sm = next(m for m in j["materials"] if m["name"] == skin_name)
    tinted = {}
    if TINT_STRENGTH[style] > 0 and not sm.get("extras", {}).get("scalp_tint"):
        alb = np.asarray(Image.open(io.BytesIO(LM.glb_images(glb)[skin_name])).convert("RGB"), np.float32) / 255
        faces = body.F[HS.hairline_faces(body, heads, eyes.V)]
        out, mask = H.scalp_tint(alb, body, faces, TINT, strength=TINT_STRENGTH[style])
        b = io.BytesIO()
        Image.fromarray((np.clip(out, 0, 1) * 255 + .5).astype(np.uint8)).save(b, "JPEG", quality=95)
        tinted[skin_name] = b.getvalue()
        log("%s: scalp tinted over %.1f%% of the atlas" % (skin_name, 100 * float((mask > .1).mean())))
    materials = {mat_name: {"color": [.8, .8, .8], "roughness": .75, "image": img_name, "alpha": "MASK", "cutoff": .45}}
    from PIL import Image as _I

    def _jpg(a, size=None, q=90):
        im = _I.fromarray(a)
        if size:
            im = im.resize((size, size), _I.LANCZOS)
        b = io.BytesIO(); im.save(b, "JPEG", quality=q); return b.getvalue()
    # colour keeps its alpha (PNG); the normal map as a fine JPEG, the near-flat ORM at half size (file size, #557)
    images = {img_name: (HS.png_bytes(rgba), "image/png"), img_name + "_normal": (_jpg(nrm, q=92), "image/jpeg"),
              img_name + "_orm": (_jpg(orm, size=512), "image/jpeg")}

    def swap(i, im, raw):
        return tinted.get(im.get("name"))
    replace_parts(glb, glb, {pre: add}, materials=materials, images=images, image_filter=swap if tinted else None)

    def mark(jj):
        # the shell's normal and ORM maps (the images replace_parts added): textures and the material's slots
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
                m.setdefault("extras", {}).update({"alpha_to_coverage": True, "hair_shell": True, "hair_style": style,
                                                   "sprite_forge": "hairshell", "issue": 758})
            if m["name"] == skin_name and tinted:
                m.setdefault("extras", {})["scalp_tint"] = {"sprite_forge": "hairshell.hairline_faces", "style": style, "issue": 758}
    patch_glb(glb, mark)
    return cov


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--prefix")
    g.add_argument("--all", action="store_true")
    ap.add_argument("--style", choices=sorted(HS.STYLES), help="override the style read from the hair material")
    ap.add_argument("--seed", type=int, default=16)
    a = ap.parse_args(argv)
    todo = scalp_identities(a.glb)
    if a.prefix:
        todo = {a.prefix: a.style or todo.get(a.prefix)}
    for pre, style in sorted(todo.items()):
        if style not in HS.STYLES:
            print("%s: hair style %s is not a short style - left as it is" % (pre, style))
            continue
        regrow(a.glb, pre, a.style or style, seed=a.seed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
