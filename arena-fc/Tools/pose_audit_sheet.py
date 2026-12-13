#!/usr/bin/env python3
"""Draw poses flagged by the in-game pose audit from four camera angles (#758, owner 13 Dec 2026: odd poses -
a forearm through the chest, a leg that vanished behind a player running away - kept turning up in renders).

  ARENA_POSE_AUDIT=/tmp/audit.jsonl godot ... -- --match ... --gameplay-report /tmp/gr.json
  python3 Tools/pose_audit_sheet.py /tmp/audit.jsonl --out audit.png [--per-fault 3]

Each flagged pose (SoccerClipRig.AuditPose, written by GameplayReport) carries every bone's world transform; this
skins the player model (identity v0) with them and draws it from behind, the front, the side and a raised 3/4
view, with the fault, clip, speed and numbers under it.  CPU only (matplotlib), a few seconds a pose.
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ARENA, "..", "sprite_forge"))
from sforge import skinfit as SF  # noqa: E402

PARTS = ("body", "jersey", "sleeves", "shorts", "socks", "boots", "hair", "hairinner", "brows", "eyes")


def load_model(glb, ident="v0"):
    j, b = SF.read_glb(glb)
    sk = j["skins"][0]
    names = [j["nodes"][i]["name"] for i in sk["joints"]]
    rest = SF.world_rest(j)
    bind = np.array([rest[n] for n in names])
    meshes = []
    for n in j["nodes"]:
        nm = n.get("name", "")
        if "mesh" not in n or not nm.startswith(ident + "_") or "_lod" in nm or nm.split("_", 1)[1] not in PARTS:
            continue
        for p in j["meshes"][n["mesh"]]["primitives"]:
            a = p["attributes"]
            if "JOINTS_0" not in a or "indices" not in p:
                continue
            V = SF._acc(j, b, a["POSITION"]).astype(float)
            J = SF._acc(j, b, a["JOINTS_0"]).astype(int)
            W = SF._acc(j, b, a["WEIGHTS_0"]).astype(float)
            F = np.asarray(SF._acc(j, b, p["indices"]), int).reshape(-1, 3)
            meshes.append((nm.split("_", 1)[1], V, J, W, F))
    return names, bind, meshes


def skin(names, bind, meshes, bones):
    """bones: {name: 4x4 world}; -> [(part, X (n,3), F)]"""
    S = np.zeros((len(names), 4, 4))
    for i, n in enumerate(names):
        G = bones.get(n)
        if G is None:
            G = np.eye(4); G[:3, 3] = bind[i]
        B = np.eye(4); B[:3, 3] = -bind[i]
        S[i] = G @ B
    out = []
    for part, V, J, W, F in meshes:
        Vh = np.c_[V, np.ones(len(V))]
        X = np.zeros((len(V), 3))
        for c in range(4):
            X += W[:, c:c + 1] * np.einsum("nij,nj->ni", S[J[:, c]], Vh)[:, :3]
        out.append((part, X, F))
    return out


COLOURS = {"body": (.78, .6, .5), "jersey": (.8, .2, .2), "sleeves": (.8, .2, .2), "shorts": (.15, .15, .3),
           "socks": (.8, .2, .2), "boots": (.9, .9, .85), "hair": (.15, .1, .08), "hairinner": (.15, .1, .08),
           "brows": (.15, .1, .08), "eyes": (.95, .95, .95)}


def draw(ax, skinned, view_dir, up=(0, 1, 0), mark=None):
    from matplotlib.collections import PolyCollection
    d = np.asarray(view_dir, float); d /= np.linalg.norm(d)            # camera looks along d
    upv = np.asarray(up, float); right = np.cross(d, upv); right /= np.linalg.norm(right); upv = np.cross(right, d)
    polys, cols, depth = [], [], []
    light = -d * .6 + upv * .5 + right * .2
    light /= np.linalg.norm(light)
    for part, X, F in skinned:
        T = X[F]
        nrm = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
        nrm /= np.linalg.norm(nrm, axis=1, keepdims=True) + 1e-12
        shade = .35 + .65 * np.abs(nrm @ light)
        base = np.array(COLOURS.get(part, (.6, .6, .6)))
        polys.append(np.stack([T @ right, T @ upv], -1))
        cols.append(np.clip(shade[:, None] * base[None], 0, 1))
        depth.append((T @ d).mean(1))
    P, C, D = np.concatenate(polys), np.concatenate(cols), np.concatenate(depth)
    o = np.argsort(-D)                                                  # far first
    ax.add_collection(PolyCollection(P[o], facecolors=C[o], edgecolors="none"))
    ax.autoscale(); ax.set_aspect("equal"); ax.axis("off")
    if mark is not None:
        m = np.asarray(mark)
        ax.plot([m @ right], [m @ upv], "o", mfc="none", mec="red", ms=18, mew=2)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("audit")
    ap.add_argument("--out", default="pose_audit.png")
    ap.add_argument("--per-fault", type=int, default=2)
    ap.add_argument("--glb", default=os.path.join(ARENA, "Data", "models", "soccer_player.glb"))
    a = ap.parse_args()
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    rows, seen = [], {}
    for line in open(a.audit):
        r = json.loads(line)
        if seen.get(r["fault"], 0) < a.per_fault:
            seen[r["fault"]] = seen.get(r["fault"], 0) + 1
            rows.append(r)
    if not rows:
        print("no flagged poses")
        return 0
    names, bind, meshes = load_model(a.glb)
    fig, axes = plt.subplots(len(rows), 4, figsize=(12, 3.4 * len(rows)), squeeze=False)
    for ri, r in enumerate(rows):
        bones = {}
        for e in r["bones"]:
            M = np.eye(4)
            M[:3, 0], M[:3, 1], M[:3, 2], M[:3, 3] = e[1:4], e[4:7], e[7:10], e[10:13]
            bones[e[0]] = M
        hips = bones["Hips"][:3, 3].copy()
        for M in bones.values():                       # stand the player at the origin
            M[0, 3] -= hips[0]; M[2, 3] -= hips[2]
        sk = skin(names, bind, meshes, bones)
        fwd = bones["Hips"][:3, 2].copy(); fwd[1] = 0; fwd /= np.linalg.norm(fwd) + 1e-9
        side = np.cross([0, 1, 0], fwd)
        views = [("behind", fwd), ("front", -fwd), ("side", side), ("3/4 above", -fwd * .6 + side * .6 + np.array([0, -.6, 0]))]
        for ci, (vn, vd) in enumerate(views):
            draw(axes[ri, ci], sk, vd)
            axes[ri, ci].set_title(vn, fontsize=9)
        axes[ri, 0].text(0, -.08, "%s | %s | %.1f m/s %s | %s" % (r["fault"], r["clip"], r["speed"], r["action"], r["detail"]),
                         transform=axes[ri, 0].transAxes, fontsize=8, color="darkred")
    plt.tight_layout()
    plt.savefig(a.out, dpi=70)
    print("wrote %s (%d poses)" % (a.out, len(rows)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
