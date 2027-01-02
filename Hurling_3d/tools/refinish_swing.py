#!/usr/bin/env python3
"""Give the strikes in assets/hurler_squad.glb the finish that Sprite Forge's swing recipe describes, leaving the rest of the file alone.

    python3 tools/refinish_swing.py [--check]

A full rebuild (build_meshy_squad.py --cmu) makes the same swing but needs the Carnegie Mellon takes, which never enter this
repository.  Nothing up to the moment the ball is struck changes here, so the contact times and the play stay as they are."""
import json
import os
import struct
import sys

import numpy as np
from scipy.interpolate import PchipInterpolator
from scipy.spatial.transform import Rotation

import build_meshy_squad as B
from sforge import hurling_swing as HS

CF = HS.CF
J = CF.ORDER.index


def finish(clips, name, r):
    """-> local rotations of the strike with the recipe's keys from its contact on.  The legs are as shipped; the hips keep their own
    share of the turn: they are half way between the legs' take and the ground strike, so the take's half is read back out."""
    c, (Qg, Hg, fg), (Q, H, fps) = r["strikes"][name], clips[r["ground_strike"]["clip"]], clips[name]
    Pg, Gg = CF.world(Qg, Hg, B.BIND)
    G = CF.world(Q, H, B.BIND)[1]
    t = np.arange(len(Q)) / fps
    keys = np.array(c["keys"]).T
    now = np.clip(PchipInterpolator(*keys)(np.minimum(t, keys[0][-1])), 0, (len(Qg) - 1) / fg)
    hit = int(round(r["ground_strike"]["contact_s"] * fg))
    aim = (Pg[hit, J("R_hand")] - Hg[hit]) * [1, 0, 1]
    axis = np.cross([0, 1, 0], aim / np.linalg.norm(aim))
    lift = -axis * np.radians(r["upright_deg"]["value"]) * np.exp(-((t - c["contact_s"]) / 0.14) ** 2)[:, None]
    # which moment of the ground strike each frame was made from: the one whose right arm it has
    grid = np.linspace(0, (len(Qg) - 1) / fg, 2001)
    arm = Rotation.from_matrix(HS._rotations(Gg, J("R_arm"), fg, grid))
    was = np.array([grid[np.argmin(((Rotation.from_rotvec(v) * arm).inv() * Rotation.from_matrix(g)).magnitude())]
                    for v, g in zip(lift, G[:, J("R_arm")])])
    W = G.copy()
    a, b = (Rotation.from_matrix(HS._rotations(Gg, J("hips"), fg, k)) for k in (was, now))
    mid = Rotation.from_matrix(G[:, J("hips")])
    own = mid * (mid.inv() * a).inv()
    W[:, J("hips")] = (own * Rotation.from_rotvec((own.inv() * b).as_rotvec() / 2)).as_matrix()
    err = 0.0
    for k in CF.ORDER:
        if k == "hips" or k.endswith(("thigh", "shin", "foot")):
            continue
        up = Rotation.from_rotvec(lift * (0.5 if k == "spine" else 1.0))
        after = t > c["contact_s"] + 1e-6
        old = (up * Rotation.from_matrix(HS._rotations(Gg, J(k), fg, was))).as_matrix()
        err = max(err, np.degrees((Rotation.from_matrix(old[after]).inv() * Rotation.from_matrix(G[after, J(k)])).magnitude().max()))
        W[:, J(k)] = (up * Rotation.from_matrix(HS._rotations(Gg, J(k), fg, now))).as_matrix()
    q = Q.copy()
    for j, k in enumerate(CF.ORDER):
        par = CF.PARENT[k]
        new = Rotation.from_matrix(W[:, j] if par is None else np.transpose(W[:, J(par)], (0, 2, 1)) @ W[:, j]).as_quat()
        q[t > c["contact_s"] + 1e-6, j] = new[t > c["contact_s"] + 1e-6]
    for i in range(1, len(q)):
        q[i] *= np.where((q[i] * q[i - 1]).sum(1, keepdims=True) < 0, -1, 1)
    return q, err, np.abs(was - now)[t > c["contact_s"]].max()


def main():
    blob = bytearray(open(B.OUT, "rb").read())
    n = struct.unpack_from("<I", blob, 12)[0]
    doc, start = json.loads(blob[20:20 + n]), 20 + n + 8
    clips = B.read_clips(*B.GR.read(B.OUT)[:2])
    r, worst, late = HS.recipe(), 0.0, 0.0
    for name in r["strikes"]:
        q, err, off = finish(clips, name, r)
        an = next(x for x in doc["animations"] if x["name"] == name)
        print("%s: made from the ground strike to %.2f degrees; its finish is up to %.3f s from the recipe's" % (name, err, off))
        for c in an["channels"]:
            bone = doc["nodes"][c["target"]["node"]]["name"]
            if c["target"]["path"] != "rotation" or bone not in CF.ORDER:
                continue
            acc = doc["accessors"][an["samplers"][c["sampler"]]["output"]]
            view = doc["bufferViews"][acc["bufferView"]]
            at = start + view.get("byteOffset", 0) + acc.get("byteOffset", 0)
            new = q[:, J(bone)].astype(np.float32)
            assert acc["componentType"] == 5126 and len(new) == acc["count"]
            if err < 2 and "--check" not in sys.argv:
                blob[at:at + new.nbytes] = new.tobytes()
        worst, late = max(worst, err), max(late, off)
    if worst < 2 and "--check" not in sys.argv:
        open(B.OUT, "wb").write(blob)
        print("wrote", B.OUT)
    return int(worst >= 2 or ("--check" in sys.argv and late > 0.01))


if __name__ == "__main__":
    sys.exit(main())
