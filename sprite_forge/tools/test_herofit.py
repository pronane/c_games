#!/usr/bin/env python3
"""sforge.herofit: a generated hero fitted to a game skeleton (hurling's, with the shipped v2 hero).

    python tools/test_herofit.py
"""
import os
import sys

import numpy as np

SF = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, SF)
from sforge import herofit as HF  # noqa: E402

n = 0


def ok(cond, label):
    global n
    assert cond, label
    n += 1
    print("PASS", label)


h = HF.load_hero(os.path.join(SF, "library_owned", "src", "meshy", "hero", "hurling", "v2", "rigged.glb"))
st = HF.split_regions(h)
F, L, V = st["F"], st["L"], st["V"]
cy = V[F][:, :, 1].mean(1)
ok(set(np.unique(L)) == set(range(5)), "all five regions found")
ok(cy[L == HF.JERSEY].min() > cy[L == HF.SHORTS].mean() and cy[L == HF.BOOTS].max() < 0.2, "regions sit where they should")
area = lambda f, v: np.linalg.norm(np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]]), axis=1).sum() / 2  # noqa: E731
ok(abs(area(F, V) / area(h.F, h.V) - 1) < 1e-6, "cutting keeps the surface area")

parts = [HF.reduce_region(st, r, t) for r, t in ((HF.SKIN, 6000), (HF.JERSEY, 3000), (HF.SHORTS, 1500), (HF.SOCKS, 1000), (HF.BOOTS, 850))]
ok(sum(len(p.F) for p in parts) < 13500, "inside the triangle budget")


def border(p):
    e = np.sort(np.concatenate([p.F[:, [0, 1]], p.F[:, [1, 2]], p.F[:, [2, 0]]]), 1)
    u, c = np.unique(e, axis=0, return_counts=True)
    return {tuple(np.round(p.V[i], 5)) for i in np.unique(u[c == 1])}


jersey, shorts = border(parts[1]), border(parts[2])
ok(len(jersey & shorts) > 60, "jersey and shorts share the waist line exactly (no cracks)")
uv = HF.kit_uv(parts[1])
ok(uv.min() >= 0 and uv[:, 1].max() <= 0.5 and (uv[parts[1].edge < 0.010, 1] < 0.05).all(), "jersey UVs stay in their band; the edge takes trim")

s18, c18 = np.sin(np.radians(18)), np.cos(np.radians(18))
bind = {"neck": (0, 1.48, 0), "head": (0, 1.55, 0)}
for s, x in (("L", 1.0), ("R", -1.0)):
    d = np.array([s18 * x, -c18, 0])
    sh = np.array([0.21 * x, 1.40, 0])
    bind.update({s + "_arm": sh, s + "_fore": sh + d * 0.29, s + "_hand": sh + d * 0.55, s + "_thigh": (0.09 * x, 0.92, 0),
                 s + "_shin": (0.09 * x, 0.50, 0), s + "_foot": (0.09 * x, 0.08, 0)})
bind = {k: np.array(v, float) for k, v in bind.items()}
pose = HF.Conform(h, st, bind)
P, N = pose(parts[0].V, parts[0].N, parts[0].W)
ok(np.allclose(np.linalg.norm(N, axis=1), 1, atol=1e-6), "posed normals are unit length")
for S, s in (("Left", "L"), ("Right", "R")):
    w = parts[0].W[:, h.bones.index(S + "ForeArm")]
    m = w > 0.95
    a, b = bind[s + "_fore"], bind[s + "_hand"]
    d = (b - a) / np.linalg.norm(b - a)
    off = P[m] - a
    off = off - np.outer(off @ d, d)
    ok(np.linalg.norm(off.mean(0)) < 0.02, f"{S.lower()} forearm lies on the game's forearm bone")
w = parts[0].W[:, h.bones.index("RightHand")] + parts[0].W[:, h.bones.index("RightHandMiddle4")]
d = bind["R_hand"] - bind["R_fore"]
Q = HF.close_hand(P, w, bind["R_hand"], d, np.array([1.0, 0, 0.2]))
reach = lambda X: ((X[w > 0.5] - bind["R_hand"]) @ (d / np.linalg.norm(d))).max()  # noqa: E731
ok(reach(Q) < reach(P) - 0.03 and np.allclose(Q[w < 0.01], P[w < 0.01]), "the grip hand closes and nothing else moves")

head = P[P[:, 1] > bind["head"][1]]
shell, cage, cover = HF.fit_helmet(head, (1, 1, 1), (0.5, 0.5, 0.5))
SV = shell.arrays()[0]
ok(SV[:, 1].max() > head[:, 1].max(), "helmet sits over the hair")
ok(0.1 < cover(head).mean() < 0.9, "hidden scalp is found, the face is kept")
print(f"test_herofit: ALL PASS ({n} checks)")
