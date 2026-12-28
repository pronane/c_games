"""Different builds on one skeleton: limbs and trunk made thicker or leaner round their own bones, clothes with them.

The joints do not move, so every clip and every foot plant works as before.  The shares come from generated heroes measured
against each other (measure): between six of them limb lengths and shoulders differ by 1-2 %, limb thickness by up to 17 %.
"""
from __future__ import annotations

import numpy as np

from . import tailor as T

LIMBS = {"upperarm": ("UpperArm", "Forearm"), "forearm": ("Forearm", "Hand"), "thigh": ("Thigh", "Shin"), "calf": ("Shin", "Foot")}
TRUNK = ("Hips", "Spine", "Chest")


def reshape(p, at, names, build):
    """`build`: {"upperarm", "forearm", "thigh", "calf", "wide", "deep": share of the usual thickness}. -> Part"""
    ids = {n: k for k, n in enumerate(names)}; V = np.asarray(p.V, float); D = np.zeros_like(V)
    w = lambda *ns: sum((p.W * (p.J == ids[n])).sum(1) for n in ns if n in ids)          # noqa: E731
    for limb, (a, b) in LIMBS.items():
        k = build.get(limb, 1.) - 1
        for s in "LR":
            A, B = at[s + a], at[s + b]; d = (B - A) / np.linalg.norm(B - A); r = V - A; r = r - np.outer(r @ d, d)
            D += (w(s + a, s + a + "Twist") * k)[:, None] * r
    r = V - [0, 0, at["Spine"][2]]; D += w(*TRUNK)[:, None] * r * [build.get("wide", 1.) - 1, 0, build.get("deep", 1.) - 1]
    V2 = V + D; can = T.weld(p.V); N = p.N
    # normals turn with the shape: the change of the smooth normal is added to the part's own
    F = can[p.F]; N = N + T.vertex_normals(V2, F)[can] - T.vertex_normals(V, F)[can]
    return T.Part(p.name, V2, N, p.UV, p.J, p.W, p.F, material=p.material, UV2=p.UV2)
