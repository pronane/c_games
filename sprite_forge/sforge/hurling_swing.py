"""A hurler's swing, from Hurling 3D (motion_recipes/clips/hurling_swing.json holds the timings and says where they come from).

A batting take used whole looks like baseball: the bat waits above the shoulder, then goes flat through belt height. This keeps
that take's stride and hips and takes the back, arms and hurley from a downswing at a ball on the ground."""
from __future__ import annotations

import json
import os

import numpy as np
from scipy.interpolate import PchipInterpolator
from scipy.spatial.transform import Rotation, Slerp

from . import clipfit as CF

RECIPE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "motion_recipes", "clips", "hurling_swing.json")
HURLEY_ALONG = np.array([-0.309017, -0.951057, 0.0])          # grip to bas in the game skeleton's bind pose


def recipe():
    with open(RECIPE, encoding="utf-8") as f:
        return json.load(f)


def _rotations(G, j, fps, at):
    return Slerp(np.arange(len(G)) / fps, Rotation.from_matrix(G[:, j]))(at).as_matrix()


def hurling_swing(clips, bind, r=None):
    """clips: name -> (local rotations (n, 18, 4), hips (n, 3), frames per second) on clipfit's skeleton, with the ground strike
    and a batting take under each name in the recipe.  -> the same names, as hurling strikes of the same length."""
    r = r or recipe()
    J = CF.ORDER.index
    Qg, Hg, fg = clips[r["ground_strike"]["clip"]]
    Pg, Gg = CF.world(Qg, Hg, bind)
    hit = int(round(r["ground_strike"]["contact_s"] * fg))
    aim = (Pg[hit, J("R_hand")] - Hg[hit]) * [1, 0, 1]
    axis = np.cross([0, 1, 0], aim / np.linalg.norm(aim))
    cocked = np.array(r["cocked"]["direction"], float)
    cocked /= np.linalg.norm(cocked)
    rise = r["upright_deg"]["value"]
    low = [J(k) for k in CF.ORDER if k != "hips" and not k.endswith(("thigh", "shin", "foot"))]
    out = {}
    for name, c in r["strikes"].items():
        Q, H, fps = clips[name]
        contact = c["contact_s"]
        G = CF.world(Q, H, bind)[1]
        t = np.arange(len(Q)) / fps
        kt, ks = np.array(c["keys"]).T
        src = np.clip(PchipInterpolator(kt, ks)(np.minimum(t, kt[-1])), 0, (len(Qg) - 1) / fg)
        W = G.copy()
        for j in low:
            W[:, j] = _rotations(Gg, j, fg, src)
        hips = Rotation.from_matrix(G[:, J("hips")])          # half way to the ground strike's, so the waist is not wrung
        turn = (hips.inv() * Rotation.from_matrix(_rotations(Gg, J("hips"), fg, src))).as_rotvec()
        W[:, J("hips")] = (hips * Rotation.from_rotvec(turn / 2)).as_matrix()
        w = np.exp(-((t - contact) / np.where(t < contact, 0.16, 0.14)) ** 2)
        up = Rotation.from_rotvec(-axis * np.radians(rise) * w[:, None]).as_matrix()
        half = Rotation.from_rotvec(-axis * np.radians(rise) * w[:, None] / 2).as_matrix()
        for j in low:
            W[:, j] = (half if j == J("spine") else up) @ W[:, j]
        # cock the wrists on the way up and let them go on the way down
        s = np.clip((t - (kt[2] - 0.34)) / 0.26, 0, 1) * np.clip((contact - 0.045 - t) / 0.13, 0, 1)
        s = s * s * (3 - 2 * s)
        for i in range(len(Q)):
            v = Rotation.from_matrix(CF.minrot(W[i, J("hurley")] @ HURLEY_ALONG, cocked)).as_rotvec() * s[i]
            W[i, J("hurley")] = Rotation.from_rotvec(v * 0.85).as_matrix() @ W[i, J("hurley")]
            W[i, J("R_hand")] = Rotation.from_rotvec(v * 0.65).as_matrix() @ W[i, J("R_hand")]
        q = np.zeros_like(Q)
        for j, g in enumerate(CF.ORDER):
            par = CF.PARENT[g]
            q[:, j] = Rotation.from_matrix(W[:, j] if par is None else np.transpose(W[:, J(par)], (0, 2, 1)) @ W[:, j]).as_quat()
        for i in range(1, len(q)):
            q[i] *= np.where((q[i] * q[i - 1]).sum(1, keepdims=True) < 0, -1, 1)
        out[name] = (q, H, fps)
    return out
