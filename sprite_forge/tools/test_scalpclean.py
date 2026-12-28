#!/usr/bin/env python3
"""Tests for sforge.scalpclean and the guard against a repeat (#758; owner, 14 Dec: "fix the reason it happened so it
doesn't happen again" - v4's blond painted scalp showed through his fade as an olive band, and an earlier scalp tint
moved players onto other faces because the game read each face's tone from its atlas pixels).

    python3 tools/test_scalpclean.py [squad_player.glb]
"""
from __future__ import annotations

import io
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import scalpclean as SC  # noqa: E402
from sforge.skintone import lab_to_rgb, rgb_to_lab  # noqa: E402
from sforge.tailor import Part  # noqa: E402

ran, fails = [], []


def rec(name, ok, detail=""):
    ran.append(name)
    if not ok:
        fails.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  -- %s" % (detail,)))


# a flat "body" covering the whole atlas (two triangles), a skin atlas with natural variation, and painted patches
S = 256
body = Part("body", np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0], [1, 1, 0]], float), np.tile([0, 0, 1.0], (4, 1)),
            np.array([[0, 0], [1, 0], [0, 1], [1, 1]], float), np.zeros((4, 4), int), np.c_[np.ones(4), np.zeros((4, 3))],
            np.array([[0, 1, 2], [1, 3, 2]]), material="skin_t")
rng = np.random.default_rng(3)
skin_lab = np.array([64.6, 12.6, 23.5])                     # v4's skin
lab = np.tile(skin_lab, (S, S, 1)) + rng.normal(0, [2.5, 1.2, 1.5], (S, S, 3))
lab[20:60, 20:60] = [20, 4, 8]                              # dark painted hair
lab[20:60, 100:140] = [59.3, 8.7, 35.0]                     # blond painted hair (v4's scalp)
rgb = np.clip(lab_to_rgb(lab), 0, 1).astype(np.float32)
foot = np.zeros((S, S), bool)
foot[:160, :160] = True                                     # under the hair: both patches and plain skin

m = SC.painted_mask(rgb, body, foot)
rec("dark painted hair is found", m[25:55, 25:55].mean() > .95, m[25:55, 25:55].mean())
rec("blond painted hair is found (close to fair skin; told apart by hue)", m[25:55, 105:135].mean() > .9, m[25:55, 105:135].mean())
rec("plain skin with natural variation is left alone", m[80:150, 20:150].mean() < .02, m[80:150, 20:150].mean())
rec("nothing outside the footprint is touched", not m[:, 170:].any() and not m[170:, :].any())

# 'outer' mode, the rest of the head and neck: strong paint only (owner, 14 Dec: v1's ginger temples and nape)
lab2 = np.tile(skin_lab, (S, S, 1)) + rng.normal(0, [2.5, 1.2, 1.5], (S, S, 3))
lab2[20:60, 20:60] = [38, 22, 40]                           # ginger paint (v1: ~30 darker, ~19 off in colour)
lab2[20:60, 100:140] = [20, 4, 8]                           # dark paint (v2)
lab2[100:140, 20:60] = skin_lab + [-8, 1, 1]                # natural shading at the nape / under the jaw
lab2[100:140, 100:140] = skin_lab + [20, -3, -6]            # lighter skin (v14's pale nape)
rgb2 = np.clip(lab_to_rgb(lab2), 0, 1).astype(np.float32)
mo = SC.painted_mask(rgb2, body, np.ones((S, S), bool), ref=skin_lab, outer=True)
rec("outer mode finds ginger paint", mo[25:55, 25:55].mean() > .95, mo[25:55, 25:55].mean())
rec("outer mode finds dark paint", mo[25:55, 105:135].mean() > .95, mo[25:55, 105:135].mean())
rec("outer mode leaves natural shading alone", mo[105:135, 25:55].mean() < .02, mo[105:135, 25:55].mean())
rec("outer mode leaves lighter skin alone", mo[105:135, 105:135].mean() < .02, mo[105:135, 105:135].mean())
rec("outer mode leaves plain skin alone", mo[170:250, 170:250].mean() < .01, mo[170:250, 170:250].mean())


out, mask = SC.clean(rgb, body, body.F)          # the whole flat body is under the hair here
# clean() over the whole flat body: both patches become skin, the plain skin keeps its look
lo = rgb_to_lab(out)
rec("cleaned paint lands on the skin's tone (dark patch)", np.abs(lo[30:50, 30:50].mean((0, 1)) - skin_lab * [SC.SHAVED, 1, 1]).max() < 4,
    lo[30:50, 30:50].mean((0, 1)))
rec("cleaned paint lands on the skin's tone (blond patch)", np.abs(lo[30:50, 110:130].mean((0, 1)) - skin_lab * [SC.SHAVED, 1, 1]).max() < 4,
    lo[30:50, 110:130].mean((0, 1)))
left = SC.painted_mask(out, body, np.ones((S, S), bool))[20:140, 20:140].mean()
rec("after cleaning under 3%% paint is left (feathered borders) - %.1f%%" % (100 * left), left < .03, left)
far = np.abs(out[100:150, 200:250] - rgb[100:150, 200:250])
rec("skin away from the paint is essentially unchanged (mean change %.4f)" % far.mean(), far.mean() < .005 and far.max() < .05,
    (far.mean(), far.max()))

# the shipped squad: the guard
glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    from PIL import Image
    from sforge import facialhair as FH
    from sforge import haircuts as HC
    from sforge import hairshell as HS
    from sforge import lookmaps as LM
    from sforge.glbpack import read_glb
    from sforge.tailor import read_parts
    j, _ = read_glb(glb)
    skins = [m for m in j["materials"] if m.get("name", "").startswith("skin_v")]
    missing = sorted({m["name"] for m in skins if "skin_luminance" not in m.get("extras", {})})
    rec("every face has its stored tone (the game's picker and shading read it, not the atlas)", not missing, missing)
    imgs = LM.glb_images(glb)
    # a stored tone belongs to the face it was measured on: a face swapped in with an old tone left on it would put
    # players on the wrong face (cleaning painted hair moved atlases by up to 0.06; a new face moves them far more)
    from sforge.skintone import game_luminance
    stale = {}
    for m in skins:
        st = m.get("extras", {}).get("skin_luminance")
        if st is not None and m["name"] in imgs:
            now = game_luminance(imgs[m["name"]])
            if now is not None and abs(now - st) > .08:
                stale[m["name"]] = (round(st, 3), round(now, 3))
    rec("every stored tone still belongs to its face (within 0.08 of the atlas)", not stale, stale)
    heads, fj = LM.head_joints(glb), FH.face_joints(glb)
    mats = {m["name"]: m for m in j["materials"]}
    from sforge.headfit import whole_heads
    for v in sorted({*HC.IDENTITY_CUTS, *FH.IDENTITY_BEARDS} - whole_heads(glb), key=lambda t: int(t[1:])):
        p = {k: x for k, x in read_parts(glb, v + "_").items() if "_lod" not in k}
        body_v, eyes = p["body"], p["eyes"].V
        rows = []
        for part in ("hair", "hairalt"):
            mt = mats.get("hair_shell_%s%s" % (v, "" if part == "hair" else "_alt"), {})
            cut = mt.get("extras", {}).get("hair_cut")
            if cut:
                rows.append(body_v.F[HS.hairline_faces(body_v, heads, eyes, HC.cut(cut))])
        bd = mats.get("beard_" + v, {}).get("extras", {}).get("beard")
        if bd:
            rows.append(body_v.F[FH.face_rows(body_v, fj, eyes, bd)])
        if not rows:
            continue
        if any(r is not None for r in rows[:2]) and (mats.get("hair_shell_" + v)):
            rows.append(body_v.F[HS.scalp_region_faces(body_v, heads, eyes)])     # and round the hair
        atlas = np.asarray(Image.open(io.BytesIO(imgs["skin_" + v])).convert("RGB"), np.float32) / 255
        # a clean-shaven synthetic face has no painted hair to find but strong paint (scalpclean.clean_identity)
        clean_face = bool(mats.get("skin_" + v, {}).get("extras", {}).get("clean_synthetic"))
        share = SC.painted_share(atlas, body_v, np.concatenate(rows), forehead_faces=body_v.F[HS.forehead_faces(body_v, heads, eyes)],
                                 outer=clean_face)
        rec("shipped %s: no %spainted hair under or round its generated hair (%.1f%%)" % (v, "strong " if clean_face else "", 100 * share),
            share < .03, share)
        # the rest of the head and neck: nothing hides old paint there now (owner, 14 Dec: v1's ginger temples)
        rest = SC.painted_share(atlas, body_v, body_v.F[HS.head_skin_faces(body_v, LM.head_neck_joints(glb), eyes)],
                                forehead_faces=body_v.F[HS.forehead_faces(body_v, heads, eyes)], outer=True)
        rec("shipped %s: no strong painted hair anywhere on the head or neck (%.1f%%)" % (v, 100 * rest), rest < .02, rest)
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
