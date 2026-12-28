#!/usr/bin/env python3
"""Tests for sforge.hairshell (#758; owner, 14 Dec: the short cuts read as ragged flakes, lopsided, bald at the
front-left).  A synthetic head (a sphere skinned to one head joint, split along a back seam with a normal per side
like a real skin) checks the shell's construction; given a game's squad GLB, the shipped short cuts are checked too.

    python3 tools/test_hairshell.py [squad_player.glb]
"""
from __future__ import annotations

import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import hairshell as HS  # noqa: E402
from sforge.tailor import Part, boundary_loops, weld  # noqa: E402

ran, fails = [], []


def rec(name, ok, detail=""):
    ran.append(name)
    if not ok:
        fails.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  -- %s" % (detail,)))


def sphere_head(R=.1, centre=(0, 1.65, 0), nlat=24, nlon=36):
    """A UV sphere whose longitude seam (at the back, x = 0, z < 0) is split: two vertices per seam position, each
    with a normal tilted to its own side - the way a skin is cut along its UV seam."""
    c = np.array(centre, float)
    V, N, F = [], [], []
    idx = {}
    for i in range(nlat + 1):
        th = np.pi * i / nlat
        for k in range(nlon + 1):                               # k = 0 and k = nlon sit at the same position
            ph = np.pi + 2 * np.pi * k / nlon                     # starts at the back
            n = np.array([np.sin(th) * np.sin(ph), np.cos(th), np.sin(th) * np.cos(ph)])
            idx[i, k] = len(V)
            V.append(c + R * n)
            tilt = np.array([.15, 0, 0]) * (1 if k == 0 else -1 if k == nlon else 0)
            m = n + tilt
            N.append(m / np.linalg.norm(m))
    for i in range(nlat):
        for k in range(nlon):
            a, b, cc, d = idx[i, k], idx[i, k + 1], idx[i + 1, k], idx[i + 1, k + 1]
            F += [(a, cc, b), (b, cc, d)]
    V, N, F = np.array(V), np.array(N), np.array(F, np.int64)
    J = np.zeros((len(V), 4), int)
    W = np.zeros((len(V), 4)); W[:, 0] = 1
    UV = np.zeros((len(V), 2))
    body = Part("body", V, N, UV, J, W, F, material="skin")
    # eyes 9.5 cm in front of the origin at eye height, as on the squad (eye centres 1.675 m, z .085)
    eyes = np.array([[-.033, 1.66, .09], [.033, 1.66, .09], [-.033, 1.69, .085], [.033, 1.69, .085]])
    return body, eyes


body, eyes = sphere_head()
heads = {0}
from sforge import haircuts as HC  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402
from scipy.ndimage import binary_dilation  # noqa: E402
ey, O = HS.eye_frame(eyes)
for name in HC.CUTS:
    c = HC.cut(name)
    shell, dist = HS.shell_part(body, heads, eyes, name, material="hair_shell_t")
    # 1. no crack: the seam's two copies stay together after the lift
    rep = weld(body.V[np.unique(body.F[HS.hairline_faces(body, heads, eyes, c)])])
    gap = np.linalg.norm(shell.V - shell.V[rep], axis=1).max()
    rec("%s: no crack down the back seam (copies %.2f mm apart)" % (name, gap * 1e3), gap < 1e-6, gap)
    # 2. no bowl (owner, 14 Dec): no step at the hairline, fuller on top than at the sides, never off the cut's range
    r = np.linalg.norm(shell.V - np.array([0, 1.65, 0]), axis=1) - .1
    at_edge = r[dist < 1e-6]
    top = r[shell.N[:, 1] > .9]
    side = r[(np.abs(shell.N[:, 1]) < .3) & (dist > .025)]
    rec("%s: no step at the hairline (lift there %.1f mm)" % (name, at_edge.max() * 1e3), at_edge.max() <= .001, at_edge.max())
    rec("%s: lift between the hairline's and the top's (%.1f..%.1f mm)" % (name, r.min() * 1e3, r.max() * 1e3),
        r.min() > 0 and r.max() <= c["top_thick"] * 1.05, (r.min(), r.max()))
    if c["top_thick"] >= 2 * c["side_thick"]:
        rec("%s: fuller on top than at the sides (%.1f vs %.1f mm), not one even cap" % (name, top.mean() * 1e3, side.mean() * 1e3),
            len(top) and len(side) and top.mean() > 1.6 * side.mean(), (top.mean(), side.mean() if len(side) else None))
    # 3. nothing over the face: in front of the head no hair below the face floor (a fringe may come down to it)
    front = shell.V[(shell.V[:, 2] - O[2] > .07)]
    floor = HS._face_floor(c)
    rec("%s: no hair on the brows or face (front at least %.1f cm over the eyes)" % (name, floor * 100),
        len(front) == 0 or front[:, 1].min() > ey + floor - .002, None if not len(front) else front[:, 1].min() - ey)
    # 4. one hairline: a single outline (the seam is not an edge)
    loops = boundary_loops(weld(shell.V)[shell.F])
    rec("%s: one hairline, the back seam is not an edge" % name, len(loops) == 1, [len(l) for l in loops])
    # 5. coverage: symmetric, full on top for a full cut, nothing outside the hairline
    rgba = HS.shell_texture(name, shell, seed=3, size=512)
    cov = HS.coverage(shell, rgba)
    bald = c.get("bald_above") is not None
    # a see-through buzz, or a balding cut's narrow band, scatters a little more on a coarse head
    tol = .06 if c["coverage"] >= 1 and not bald else .08
    rec("%s: left and right within %.2f of each other (the cards left one side bald)" % (name, tol),
        abs(cov["left"] - cov["right"]) <= tol, cov)
    if bald:
        rec("%s: nothing above the bald line (%.1f cm over the eyes)" % (name, c["bald_above"] * 100),
            shell.V[:, 1].max() < ey + c["bald_above"] + .004, shell.V[:, 1].max() - ey)
    else:
        rec("%s: the top is covered (>= %.2f)" % (name, .95 if c["coverage"] >= 1 else .6),
            cov["top"] >= (.95 if c["coverage"] >= 1 else .6), cov)
    a = rgba[..., 3]
    mk = Image.new("L", (512, 512), 0)
    ImageDraw.Draw(mk).polygon([(u * 512, v * 512) for u, v in shell.extras["hairline_uv"]], fill=255)
    inside = np.asarray(mk) > 127
    near = binary_dilation(inside, iterations=int(3 * HS.JITTER / (shell.extras["m_per_uv"] / 512)) + 2)
    rec("%s: no strands outside the hairline (a few mm of ragged edge at most)" % name, int((a[~near] > 0).sum()) == 0,
        int((a[~near] > 0).sum()))
    # 6. the fade: a skin fade leaves the low sides thinner than the top; a full cut is opaque on top
    S = shell.V
    low_side = (np.abs(S[:, 0]) > .07) & (S[:, 1] < ey + .0)
    if c["fade"] != "none" and c["skin"] and low_side.any():
        uvp = np.clip((shell.UV[low_side] * 512).astype(int), 0, 511)
        uvt = np.clip((shell.UV[shell.N[:, 1] > .9] * 512).astype(int), 0, 511)
        lo_a = (a[uvp[:, 1], uvp[:, 0]] > 114).mean()
        hi_a = (a[uvt[:, 1], uvt[:, 0]] > 114).mean()
        rec("%s: the %s skin fade thins the low sides (%.2f) below the top (%.2f)" % (name, c["fade"], lo_a, hi_a),
            lo_a < hi_a - .2, (lo_a, hi_a))
    if c["coverage"] >= 1 and not bald:
        uvt = np.clip((shell.UV[shell.N[:, 1] > .8] * 512).astype(int), 0, 511)
        rec("%s: opaque on top (strands in colour, no alpha holes to flicker)" % name,
            (a[uvt[:, 1], uvt[:, 0]] >= 250).mean() > .97, (a[uvt[:, 1], uvt[:, 0]] >= 250).mean())
    rgba2, nrm, orm = HS.shell_texture(name, shell, seed=3, size=256, maps=True)
    rec("%s: normal and ORM maps come with the colour (strand relief, occluded gaps)" % name,
        nrm.shape == (256, 256, 3) and orm.shape == (256, 256, 3) and nrm[..., 2].min() > 127 and nrm[..., :2].std() > 2,
        (nrm[..., :2].std(),))

# fringes come down onto the forehead; others stay up
fr = HS.hairline_height(np.array([0.0]), HC.cut("french_crop_high_fade"))[0]
no = HS.hairline_height(np.array([0.0]), HC.cut("crew_cut_taper"))[0]
rec("a fringe brings the front hairline down (%.1f vs %.1f cm over the eyes), never onto the brows" % (fr * 100, no * 100),
    fr < no - .01 and fr + 0 >= HS._face_floor(HC.cut("french_crop_high_fade")) - .01, (fr, no))
# the fade heights follow barbers' convention: low (above the ear) < mid (brow level) < high (temples)
rec("fade heights: low < mid < high", HC.FADE_TOP["low"] < HC.FADE_TOP["mid"] < HC.FADE_TOP["high"], HC.FADE_TOP)
# every recipe is complete
need = {"texture", "top_len", "top_thick", "side_thick", "fade", "skin", "fringe", "fringe_style", "line_up", "coverage"}
rec("every haircut recipe is complete", all(need <= set(v) for v in HC.CUTS.values()),
    {k: sorted(need - set(v)) for k, v in HC.CUTS.items() if not need <= set(v)})
rec("the squad's short cuts are in the catalogue", all(v in HC.CUTS for v in HC.IDENTITY_CUTS.values()), HC.IDENTITY_CUTS)

# hairline: high at the forehead, a sideburn in front of the ear, over the ear, low at the nape (no bowl)
h = HS.hairline_height(np.array([0.0, 76.0, 92.0, 180.0]))
rec("hairline: forehead > over the ear > sideburn, and the nape lowest at the back",
    h[0] > h[2] > h[1] and h[3] < -.05 and h[0] > .04, h)
# the smoothed outline keeps its size (no shrink of more than 5%) and loses the 1 cm notches
t = np.linspace(0, 2 * np.pi, 96, endpoint=False)
notched = np.c_[np.cos(t), np.sin(t)] * (1 + .06 * (np.arange(96) % 2))[:, None]
sm = HS.smooth_loop(notched)
rr = np.linalg.norm(sm, axis=1)
rec("hairline outline smoothed: notches gone, size kept", rr.std() < .01 and abs(rr.mean() - 1.03) < .05, (rr.std(), rr.mean()))

# a game's squad GLB, when given
glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    from sforge import lookmaps as LM
    from sforge.glbpack import read_glb
    from sforge.tailor import read_parts
    j, _ = read_glb(glb)
    mats = {m["name"]: m for m in j["materials"]}
    imgs = LM.glb_images(glb)
    heads = LM.head_joints(glb)
    # every face that wears a catalogue cut (since 19 Dec: the clean-shaven synthetic squad, v0-v8 and v14, too);
    # the cap was 1000 on the first four converted heads - a full crop on the new heads is ~1,400-1,540 (a body is 33k)
    import re as _re
    empty = [n.get("name") for n in j["nodes"] if _re.match(r"v\d+_", n.get("name", ""))
             and not any(x in n for x in ("mesh", "children", "skin"))]
    rec("shipped: no identity part left as an empty node (a dropped part goes with its node)", not empty, empty[:8])
    from sforge.headfit import whole_heads
    for v in sorted(set(HC.IDENTITY_CUTS) - whole_heads(glb), key=lambda t: int(t[1:])):
        p = read_parts(glb, v + "_")
        h = p.get("hair")
        rec("shipped %s: hair is a shell (hair_shell_%s), under 1600 triangles" % (v, v),
            h is not None and h.material == "hair_shell_" + v and len(h.F) < 1600, None if h is None else (h.material, len(h.F)))
        m = mats.get("hair_shell_" + v, {})
        rec("shipped %s: shell material is blended (the game: over a depth pre-pass) with its own texture" % v,
            m.get("alphaMode") == "BLEND" and "hair_shell_" + v in imgs and m.get("extras", {}).get("hair_shell"), m)
        rec("shipped %s: shell has its normal and ORM maps" % v,
            "normalTexture" in m and "metallicRoughnessTexture" in m.get("pbrMetallicRoughness", {}), m)
        sk = mats.get("skin_" + v, {}).get("extras", {}).get("scalp_tint", {})
        rec("shipped %s: the shell left the skin atlas alone (a tint moved the face picker's tone reading)" % v,
            not (isinstance(sk, dict) and str(sk.get("sprite_forge", "")).startswith("hairshell")), sk)
        if h is not None and h.material == "hair_shell_" + v:
            e = p["eyes"].V
            ey, O = HS.eye_frame(e)
            front = h.V[h.V[:, 2] - O[2] > .07]
            ex = mats["hair_shell_" + v].get("extras", {})
            rec("shipped %s: no hair on the brows or face" % v,
                len(front) == 0 or front[:, 1].min() > ey + HS._face_floor(HC.cut(ex.get("hair_cut", "crew_cut_taper"))) - .002)
            rec("shipped %s: wears its catalogue cut (%s)" % (v, HC.IDENTITY_CUTS.get(v)), ex.get("hair_cut") == HC.IDENTITY_CUTS.get(v), ex)
            from PIL import Image
            import io
            rgba = np.asarray(Image.open(io.BytesIO(imgs["hair_shell_" + v])).convert("RGBA"))
            shell, _ = HS.shell_part(p["body"], heads, e, ex.get("hair_cut", "crew_cut_taper"))
            cov = HS.coverage(shell, rgba)
            rec("shipped %s: even cover, left/right within 0.06, every side >= 0.45" % v,
                min(cov.values()) >= .45 and abs(cov["left"] - cov["right"]) <= .06, cov)
            lods = [read_parts(glb, v + "_").get("hair_lod%d" % k) for k in (1, 2)]
            rec("shipped %s: LOD1 and LOD2 are shells too" % v, all(x is not None and x.material == "hair_shell_" + v for x in lods),
                [None if x is None else x.material for x in lods])
# each short-haired face carries a second cut (players sharing a face need not share a haircut)
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    for v, alt in ((x, c) for x, c in HC.IDENTITY_ALT_CUTS.items() if x not in whole_heads(glb)):
        pa = read_parts(glb, v + "_")
        ha = pa.get("hairalt")
        m = mats.get("hair_shell_%s_alt" % v, {})
        rec("shipped %s: its second cut (%s) is there, with LODs" % (v, alt),
            ha is not None and ha.material == "hair_shell_%s_alt" % v and m.get("extras", {}).get("hair_cut") == alt
            and all(pa.get("hairalt_lod%d" % k) is not None for k in (1, 2)), None if ha is None else (ha.material, m.get("extras")))
        rec("shipped %s: the second cut differs from the first" % v, alt != HC.IDENTITY_CUTS.get(v))

# the web tier keeps the shells with flat detail maps (web texture budget)
web = sys.argv[2] if len(sys.argv) > 2 else ""
if web and os.path.exists(web):
    from sforge import lookmaps as LM
    from PIL import Image
    import io
    wi = LM.glb_images(web)
    maps = {k: Image.open(io.BytesIO(v)).size for k, v in wi.items() if k.startswith("hair_shell_") and k.endswith(("_normal", "_orm"))}
    rec("web: the shells' normal/ORM maps are flat 4x4 (web texture budget)", maps and all(sz == (4, 4) for sz in maps.values()), maps)
    rec("web: the shells' colour textures are there", any(k.startswith("hair_shell_") and not k.endswith(("_normal", "_orm")) for k in wi))
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
