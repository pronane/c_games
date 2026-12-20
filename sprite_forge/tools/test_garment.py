#!/usr/bin/env python3
"""Tests for sforge.garment (new kit made from the body, #758) - units, and with a game GLB the shipped kit.

    python3 sprite_forge/tools/test_garment.py [GAME/Data/models/soccer_player.glb]

Units need no Blender (the drape is not run); the shipped checks read the GLB only.
"""
from __future__ import annotations

import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import garment as GM  # noqa: E402
from sforge import tailor as T  # noqa: E402

ran, fails = [], []


def rec(name, ok, info=None):
    ran.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok or info is None else "  -- %s" % (info,)))
    if not ok:
        fails.append(name)


# ---------------------------------------------------------------- clip: openings land exactly on the cut
g = np.linspace(-1, 1, 21)
X, Y = np.meshgrid(g, g)
P = np.stack([X.ravel(), Y.ravel(), np.zeros(X.size)], 1)
F = np.array([[i * 21 + j, i * 21 + j + 1, (i + 1) * 21 + j] for i in range(20) for j in range(20)]
             + [[i * 21 + j + 1, (i + 1) * 21 + j + 1, (i + 1) * 21 + j] for i in range(20) for j in range(20)])
cut_at = .337
Q, FQ = GM.clip(P, F, P[:, 1] - cut_at)
rim = np.concatenate([np.array(lp) for lp in T.boundary_loops(FQ)])
bottom = rim[Q[rim, 1] < cut_at + 1e-9]
rec("clip: the cut edge lies exactly on the cut (no stair steps)", len(bottom) > 20 and np.allclose(Q[bottom, 1], cut_at),
    (len(bottom), float(np.abs(Q[bottom, 1] - cut_at).max()) if len(bottom) else None))
rec("clip: nothing below the cut is kept", Q[:, 1].min() >= cut_at - 1e-9, float(Q[:, 1].min()))
rec("clip: one clean opening (a single boundary loop)", len(T.boundary_loops(FQ)) == 1, len(T.boundary_loops(FQ)))

# ---------------------------------------------------------------- offset_shell: one surface, outside the body
# a closed box body: the shell is EASE off it, on the outside only
bv = np.array([[x, y, z] for x in (-.1, .1) for y in (0, .4) for z in (-.1, .1)], float)
bf = np.array([[0, 1, 3], [0, 3, 2], [4, 6, 7], [4, 7, 5], [0, 4, 5], [0, 5, 1], [2, 3, 7], [2, 7, 6],
               [0, 2, 6], [0, 6, 4], [1, 5, 7], [1, 7, 3]])
# winding outward
c = bv[bf].mean(1)
n = np.cross(bv[bf[:, 1]] - bv[bf[:, 0]], bv[bf[:, 2]] - bv[bf[:, 0]])
flip = ((c - bv.mean(0)) * n).sum(1) < 0
bf[flip] = bf[flip][:, ::-1]
S, SF = GM.offset_shell(bv, bf, np.array([-.2, -.1, -.2]), np.array([.2, .5, .2]), lambda y: np.full_like(y, .03), vox=.01)
used = np.unique(SF)
inside = (np.abs(S[used, 0]) < .1 - .005) & (np.abs(S[used, 2]) < .1 - .005) & (S[used, 1] > .005) & (S[used, 1] < .395)
rec("offset_shell: no second surface inside the body", not inside.any(), int(inside.sum()))
side = used[(np.abs(S[used, 1] - .2) < .1) & (np.abs(S[used, 2]) < .05) & (S[used, 0] > 0)]
rec("offset_shell: the shell stands EASE off the skin (3 cm +- 6 mm)",
    len(side) > 0 and np.abs(S[side, 0] - .13).max() < .006, float(np.abs(S[side, 0] - .13).max()) if len(side) else None)

# ---------------------------------------------------------------- smooth_cloth keeps a hem's size
ang = np.linspace(0, 2 * np.pi, 40, endpoint=False)
ring = np.stack([.1 * np.cos(ang), np.zeros_like(ang), .1 * np.sin(ang)], 1)
ring2 = ring + [0, .05, 0]
Pr = np.concatenate([ring, ring2])
Fr = np.array([[i, (i + 1) % 40, 40 + i] for i in range(40)] + [[(i + 1) % 40, 40 + (i + 1) % 40, 40 + i] for i in range(40)])
Ps = GM.smooth_cloth(Pr.copy(), Fr, 20)
r0 = np.linalg.norm(Ps[:40, [0, 2]], axis=1).mean()
rec("smooth_cloth: a hem keeps its size (no gathering in)", abs(r0 - .1) < .003, r0)

# ---------------------------------------------------------------- pose: out and back
names = ["Hips", "LUpperArm", "RUpperArm", "LThigh", "RThigh"]
jp = {"Hips": np.zeros(3), "LUpperArm": np.array([-.2, 1.4, 0]), "RUpperArm": np.array([.2, 1.4, 0]),
      "LThigh": np.array([-.1, .9, 0]), "RThigh": np.array([.1, .9, 0])}
Pa = np.array([[-.2, 1.1, 0], [.1, .5, 0], [0, 1.2, 0]])
Ja = np.array([[1, 0, 0, 0], [4, 0, 0, 0], [0, 0, 0, 0]])
Wa = np.array([[1.0, 0, 0, 0]] * 3)
out = GM.pose(Pa, Ja, Wa, names, jp)
back = GM.pose(out, Ja, Wa, names, jp, inverse=True)
rec("pose: the arm goes out (left arm to -x) and the torso stays", out[0, 0] < -.35 and np.allclose(out[2], Pa[2]), out[0])
rec("pose: posing back undoes it", np.allclose(back, Pa, atol=1e-9), np.abs(back - Pa).max())

# ---------------------------------------------------------------- specs follow the owner's references
sp = {s.name: s for s in GM.soccer_specs()}
rec("specs: shorts made before the shirt (the shirt hangs over them)", [s.name for s in GM.soccer_specs()] == ["shorts", "jersey"])
rec("specs: shorts near the knee (8-14 cm above it, owner 19 Dec)", .08 <= sp["shorts"].leg_above_knee <= .14,
    sp["shorts"].leg_above_knee)
rec("specs: the shirt is worn out over the shorts' waistband", sp["jersey"].bottom < sp["shorts"].top - .08,
    (sp["jersey"].bottom, sp["shorts"].top))
rec("specs: a rib collar", sp["jersey"].collar > .008, sp["jersey"].collar)

# ---------------------------------------------------------------- shipped
glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb:
    from sforge.glbpack import read_glb
    j, _ = read_glb(glb)
    ids = sorted({n["name"][:-5] for n in j["nodes"] if n.get("name", "").endswith("_body") and "mesh" in n
                  and n["name"][:-5][1:].isdigit()}, key=lambda t: int(t[1:]))
    for v in ids:
        p = T.read_parts(glb, v + "_")
        if "jersey" not in p or "shorts" not in p:
            continue
        je, sh, body = p["jersey"], p["shorts"], p["body"]
        # the shirt hangs over the shorts: its hem lower than their waistband, all the way round
        wb = float(sh.V[:, 1].max())
        rec("shipped %s: the shirt's hem is under the shorts' waistband (worn out)" % v,
            float(je.V[:, 1].min()) < wb - .04, (float(je.V[:, 1].min()), wb))
        # where both are, the shirt is outside the shorts
        from scipy.spatial import cKDTree
        band = sh.V[(sh.V[:, 1] > wb - .05)]
        # the shirt's outer face only (the turned-in hem faces inwards)
        cen = np.array([0, 0, .02])
        outer = (((je.V - cen)[:, [0, 2]] * je.N[:, [0, 2]]).sum(1) > 0)
        JV, JN = je.V[outer], je.N[outer]
        d, k = cKDTree(JV).query(band)
        Nj = JN[k] / np.maximum(np.linalg.norm(JN[k], axis=1, keepdims=True), 1e-9)
        through = int((((band - JV[k]) * Nj).sum(1) > .002)[d < .03].sum())
        rec("shipped %s: the waistband doesn't show through the shirt (%d)" % (v, through), through <= 5, through)
        # budget
        rec("shipped %s: kit within the game budget (shirt <= 6.5k, shorts <= 4.5k triangles)" % v,
            len(je.F) <= 6500 and len(sh.F) <= 4500, (len(je.F), len(sh.F)))
        for lod in ("jersey_lod1", "jersey_lod2", "shorts_lod1", "shorts_lod2"):
            q = p.get(lod)
            base = p[lod.split("_")[0]]
            rec("shipped %s: %s simpler than LOD0" % (v, lod), q is not None and len(q.F) < len(base.F),
                None if q is None else len(q.F))
        # the upper arm has skin under the (now shorter) sleeve: no hole in the body there
        names, jpp = GM.joints(glb)
        reach = GM.hidden_reach(body, jpp)
        a, e = jpp["LUpperArm"], jpp["LForearm"]
        rec("shipped %s: no hole in the upper arm's skin below the sleeve" % v, reach.get("UpperArm", 0) < .45,
            reach.get("UpperArm"))

print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
