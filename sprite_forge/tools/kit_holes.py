"""Do a player's far levels still wear their kit?  Draws each level from the sides in flat colours, one per garment, and counts the
pixels well inside a garment (3 px from its edge at full detail) where something else shows, or nothing.

    python3 tools/kit_holes.py soccer_player.glb [v0,v12]     # per cent of kit pixels that are wrong, per player and level
"""
import os
import re
import sys
from types import SimpleNamespace as NS

import numpy as np
from scipy.ndimage import binary_erosion

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import gltfread as G, mhrender as MR, tailor as T  # noqa: E402

PARTS = ("body", "jersey", "shorts", "socks", "boots")
FLAT = np.array([(1, 0, 0), (0, 1, 0), (0, 0, 1), (1, 1, 0), (1, 0, 1)], float)


def stride(glb, front=65., back=-35., knee=80.):
    """{joint index: 4x4} moving the bind pose into a running stride: left thigh up in front with the knee bent, right one behind,
    arms swinging."""
    j, b = G.read(glb)[:2]
    sk = j["skins"][0]
    names = [j["nodes"][k]["name"].split(":")[-1] for k in sk["joints"]]
    at = [np.linalg.inv(x)[:3, 3] for x in np.asarray(G.accessor(j, b, sk["inverseBindMatrices"]), float).reshape(-1, 4, 4).transpose(0, 2, 1)]
    up = {c: i for i, n in enumerate(j["nodes"]) for c in n.get("children", ())}
    where = {k: i for i, k in enumerate(sk["joints"])}

    def turn(i, deg):
        c, s = np.cos(np.radians(deg)), np.sin(np.radians(deg))
        M = np.eye(4)
        M[:3, :3] = [[1, 0, 0], [0, c, -s], [0, s, c]]
        M[:3, 3] = at[i] - M[:3, :3] @ at[i]
        return M
    own = {"LThigh": -front, "RThigh": -back, "LShin": knee, "RShin": .5 * knee, "LUpperArm": 40, "RUpperArm": -40}
    assert set(own) <= set(names), "other bone names: %s" % names[:12]
    out = {}
    for i, k in enumerate(sk["joints"]):
        M, n = np.eye(4), k
        while n is not None:
            q = where.get(n)
            if q is not None and names[q] in own:
                M = turn(q, own[names[q]]) @ M
            n = up.get(n)
        out[i] = M
    return np.array([out[i] for i in range(len(names))])


def posed(p, M):
    if M is None:
        return p.V, p.N
    S = np.einsum("vk,vkij->vij", p.W, M[p.J])
    return np.einsum("vij,vj->vi", S[:, :3, :3], p.V) + S[:, :3, 3], np.einsum("vij,vj->vi", S[:, :3, :3], p.N)


def worn(P, level, yaw, size=(420, 900), M=None):
    """Which part each pixel shows (-1: none).  P: {part or part_lodN: Part}; level '', '_lod1' ...; M: a pose (`stride`)."""
    names = [k for k in PARTS if k + level in P]
    ps = [NS(name=k, role="body", V=P[k + level].V, N=P[k + level].N, UV=P[k + level].UV * 0, F=P[k + level].F, C=None, image=k) for k in names]
    tex = {k: np.full((4, 4, 4), (*c, 1), np.float32) for k, c in zip(PARTS, FLAT)}
    im = np.asarray(MR.render(NS(images={}, parts=ps), [(p, *posed(P[p.name + level], M)) for p in ps], MR.View(yaw=yaw, centre=(0, .75, 0), height=1.55), size, 1, (0, 0, 0),
                              images=tex).convert("RGB")).astype(float)
    n = np.linalg.norm(im, axis=2)
    r = ((im / np.maximum(n, 1)[..., None]) @ (FLAT / np.linalg.norm(FLAT, axis=1)[:, None]).T).argmax(2)
    r[n < 12] = -1
    return r


def holes(P, level, yaws=(0, 90, 180, 270), M=None):
    """Per cent of the kit's pixels that are wrong at a level."""
    bad = kit = 0
    for y in yaws:
        near, far = worn(P, "", y, M=M), worn(P, level, y, M=M)
        for g in (1, 2, 3):
            m = binary_erosion(near == g, iterations=3)
            kit += m.sum()
            bad += (m & (far != g)).sum()
    return 100. * bad / max(kit, 1)


if __name__ == "__main__":
    names = [n.get("name", "") for n in T.read_glb(sys.argv[1])[0]["nodes"]]
    all_ = sorted({m.group(1) for m in (re.match(r"(v\d+)_body$", n) for n in names) if m}, key=lambda s: int(s[1:]))
    M = stride(sys.argv[1])
    for v in sys.argv[2].split(",") if len(sys.argv) > 2 else all_:
        P = T.read_parts(sys.argv[1], v + "_")
        print(v, " ".join("%s standing %.2f %% striding %.2f %%" % (lv[1:], holes(P, lv), holes(P, lv, M=M)) for lv in ("_lod1", "_lod2")))
