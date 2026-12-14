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
for style in ("crop", "coils", "buzz"):
    shell, dist = HS.shell_part(body, heads, eyes, style, material="hair_shell_t")
    ey, O = HS.eye_frame(eyes)
    # 1. no crack: the seam's two copies stay together after the lift
    rep = weld(body.V[np.unique(body.F[HS.hairline_faces(body, heads, eyes)])])
    gap = np.linalg.norm(shell.V - shell.V[rep], axis=1).max()
    rec("%s: the lifted shell has no crack down the back seam (copies %.2f mm apart)" % (style, gap * 1e3), gap < 1e-6, gap)
    # 2. lifted off the skin by the style's lift, everywhere
    r = np.linalg.norm(shell.V - np.array([0, 1.65, 0]), axis=1) - .1
    rec("%s: shell sits %.1f mm off the skin, all round" % (style, HS.STYLES[style]["lift"] * 1e3),
        np.all(r > HS.STYLES[style]["lift"] * .7) and np.all(r < HS.STYLES[style]["lift"] * 1.3), (r.min(), r.max()))
    # 3. nothing over the face: in front of the head, no hair below the forehead line
    front = shell.V[(shell.V[:, 2] - O[2] > .07)]
    rec("%s: no hair on the brows or face (front vertices at least 4 cm over the eyes)" % style,
        len(front) == 0 or front[:, 1].min() > ey + .04, None if not len(front) else front[:, 1].min() - ey)
    # 4. one hairline: a single outline (the seam is not an edge)
    loops = boundary_loops(weld(shell.V)[shell.F])
    rec("%s: one hairline, the back seam is not an edge" % style, len(loops) == 1, [len(l) for l in loops])
    # 5. even and symmetric coverage, nothing outside the hairline
    rgba = HS.shell_texture(style, shell, seed=3, size=512)
    cov = HS.coverage(shell, rgba)
    lo = {"buzz": .45, "crop": .6, "coils": .65}[style]
    rec("%s: covered all round (front, back, sides, top >= %.2f)" % (style, lo), min(cov.values()) >= lo, cov)
    rec("%s: left and right within 0.06 of each other (the cards left one side bald)" % style,
        abs(cov["left"] - cov["right"]) <= .06, cov)
    a = rgba[..., 3]
    from PIL import Image, ImageDraw
    mk = Image.new("L", (512, 512), 0)
    ImageDraw.Draw(mk).polygon([(u * 512, v * 512) for u, v in shell.extras["hairline_uv"]], fill=255)
    inside = np.asarray(mk) > 127
    from scipy.ndimage import binary_dilation
    near = binary_dilation(inside, iterations=int(3 * HS.JITTER / (shell.extras["m_per_uv"] / 512)) + 2)
    rec("%s: no strands outside the hairline (a few mm of ragged edge at most)" % style, int((a[~near] > 0).sum()) == 0,
        int((a[~near] > 0).sum()))

# hairline: high at the forehead, low at the nape, over the ear at the side
h = HS.hairline_height(np.array([0.0, 90.0, 180.0]))
rec("hairline: forehead > side > nape", h[0] > h[1] > h[2] and h[0] > .04 and h[2] < -.05, h)
# the smoothed outline keeps its size (no shrink of more than 5%) and loses the 1 cm notches
t = np.linspace(0, 2 * np.pi, 96, endpoint=False)
notched = np.c_[np.cos(t), np.sin(t)] * (1 + .06 * (np.arange(96) % 2))[:, None]
sm = HS.smooth_loop(notched)
rr = np.linalg.norm(sm, axis=1)
rec("hairline outline smoothed: notches gone, size kept", rr.std() < .01 and abs(rr.mean() - 1.03) < .05, (rr.std(), rr.mean()))

# eyes (owner, 14 Dec: brown irises read blue-grey): the cornea shell samples one corner of the eye map; MakeHuman's
# "brown" map had it lavender.  clear_cornea_patch blacks it out, keeps the iris, and is idempotent
import io  # noqa: E402
from PIL import Image  # noqa: E402
from sforge import skinshade as SS  # noqa: E402
eye = np.full((128, 128, 3), 180, np.uint8)
eye[40:60, 40:60] = (90, 60, 40)                                   # a brown iris
eye[115:125, 115:125] = (182, 195, 255)                            # the lavender cornea patch
b = io.BytesIO(); Image.fromarray(eye).save(b, "PNG")
fixed = SS.clear_cornea_patch(b.getvalue())
fa = np.asarray(Image.open(io.BytesIO(fixed)).convert("RGB"))
rec("eyes: the cornea patch is cleared to black, the iris kept", SS.cornea_patch_mean(fixed).max() < .01 and tuple(fa[50, 50]) == (90, 60, 40),
    (SS.cornea_patch_mean(fixed), fa[50, 50]))
rec("eyes: clearing is idempotent", SS.clear_cornea_patch(fixed) == fixed)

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
    eyemaps = {k: SS.cornea_patch_mean(v).max() for k, v in imgs.items() if k.startswith("eyes_")}
    rec("shipped: every eye map's cornea patch is dark (a lavender one turned brown irises blue)",
        eyemaps and max(eyemaps.values()) < .05, eyemaps)
    for v in ("v4", "v5", "v14", "v16"):
        p = read_parts(glb, v + "_")
        h = p.get("hair")
        rec("shipped %s: hair is a shell (hair_shell_%s), under 1000 triangles" % (v, v),
            h is not None and h.material == "hair_shell_" + v and len(h.F) < 1000, None if h is None else (h.material, len(h.F)))
        m = mats.get("hair_shell_" + v, {})
        rec("shipped %s: shell material is alpha-tested with its own texture" % v,
            m.get("alphaMode") == "MASK" and "hair_shell_" + v in imgs and m.get("extras", {}).get("hair_shell"), m)
        if h is not None and h.material == "hair_shell_" + v:
            e = p["eyes"].V
            ey, O = HS.eye_frame(e)
            front = h.V[h.V[:, 2] - O[2] > .07]
            rec("shipped %s: no hair on the brows or face" % v, len(front) == 0 or front[:, 1].min() > ey + .04)
            from PIL import Image
            import io
            rgba = np.asarray(Image.open(io.BytesIO(imgs["hair_shell_" + v])).convert("RGBA"))
            shell, _ = HS.shell_part(p["body"], heads, e, mats["hair_shell_" + v]["extras"]["hair_style"])
            cov = HS.coverage(shell, rgba)
            rec("shipped %s: even cover, left/right within 0.06, every side >= 0.45" % v,
                min(cov.values()) >= .45 and abs(cov["left"] - cov["right"]) <= .06, cov)
            lods = [read_parts(glb, v + "_").get("hair_lod%d" % k) for k in (1, 2)]
            rec("shipped %s: LOD1 and LOD2 are shells too" % v, all(x is not None and x.material == "hair_shell_" + v for x in lods),
                [None if x is None else x.material for x in lods])
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
