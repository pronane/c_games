"""The hurling clips: Meshy takes stored in Sprite Forge, fitted to the game's joints and timing (sforge/clipfit.py)."""
from __future__ import annotations

import glob
import hashlib
import os
import sys

import numpy as np
from scipy.interpolate import PchipInterpolator
from scipy.spatial.transform import Rotation, Slerp

SF = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "sprite_forge")
sys.path.insert(0, SF)
from sforge import clipfit as CF  # noqa: E402

TAKES = os.path.join(SF, "motion_library_owned", "src", "meshy")


# game clip -> take, cut (frames, or loop length range in seconds), options.  Only clips that beat the authored ones are here.
# The Meshy strikes, puck-out and lift are NOT used: the hurley stays too high or moves too slowly to meet the ball.
CLIPS = {
    "idle": dict(take="hurling_full/ready_stance", loop=(1.2, 1.9), carry=0.0),
    "knocked_down": dict(take="hurling/fall", cut=(20, 62), carry=0.0),
    "get_up": dict(take="aussie_rules/get_up", cut=None, carry=0.0),
    "celebrate": dict(take="hurling/celebrate_point", cut=(6, 58), carry=0.0),
    # the take catches right-handed, the game catches with the free left hand
    "catch_high": dict(take="hurling_strikes/high_catch", mirror=True, cut=(11, 49), contact=14 / 30, take_contact=28, carry=0.0),
}


# The strikes, the lift and the runs are real movement from the Carnegie Mellon motion capture database: golf for the ground strike, baseball
# for the strike from the hand and the puck-out, straight running for jog, sprint and solo run.  Owner's decision (2026-12-23): the fitted clips ship inside the game file, the takes
# themselves never enter the repository.  Get them from github.com/una-dinosauria/cmu-mocap (commit 09a07f5).
CMU_CREDIT = ("The data used in this project was obtained from mocap.cs.cmu.edu. "
              "The database was created with funding from NSF EIA-0196217.")
# contact: clip seconds where the game hits the ball; at: the take frame that lands there; cut: seconds of the take either side.
CMU_CLIPS = {
    "strike_ground": dict(take="064/64_03", sha="3eb920b3feb3cf1a", yaw=180, contact=0.3, at=292, cut=(0.55, 0.80), reach=(0.16, 22)),
    "strike_overhead": dict(take="124/124_07", sha="fe848034a77cac57", yaw=0, contact=17 / 30, at=342, cut=(0.80, 0.75)),
    "puckout": dict(take="124/124_07", sha="fe848034a77cac57", yaw=0, contact=1.2, at=342, cut=(1.30, 0.75)),
    # lift: a man strides up, plants his left foot, folds over the object, reaches down with the left hand and walks on
    "pickup_flick": dict(take="069/69_74", sha="6b7d005ada37aa3c", yaw=95, contact=0.40, at=785, cut=(0.80, 0.95), reach=(0.30, 12), keep_right=True),
}


# ground: metres the runner covers in one loop of the take, flight included.  Keep locoCycleDist in src/main.c the same.
# The generated Meshy sprint covered 1.5 m, so fast players slid.
CMU_RUNS = {
    "jog": dict(take="035/35_17", sha="50c6469efea1edbb", loop=(0.62, 0.90), carry=1.0, ground=2.70),
    "sprint": dict(take="102/102_10", sha="61575e8de393d7d6", loop=(0.55, 0.80), carry=1.0, ground=3.54),
    "solo_run": dict(take="102/102_10", sha="61575e8de393d7d6", loop=(0.55, 0.80), carry=0.0, keep_arms=True, ground=3.54),
}


def cmu_take(folder, c):
    path = os.path.join(folder, c["take"] + ".bvh")
    if not hashlib.sha256(open(path, "rb").read()).hexdigest().startswith(c["sha"]):
        raise SystemExit(path + " is not the take these settings were made for")
    return CF.load_cmu(path, c.get("yaw", 0))


def cmu_strikes(folder, bind, old):
    out = {}
    for name, c in CMU_CLIPS.items():
        t = cmu_take(folder, c)
        n, fps = len(old[name][0]), old[name][2]
        cut = (max(0, int(c["at"] - c["cut"][0] * t.fps)), min(len(t.P) - 1, int(c["at"] + c["cut"][1] * t.fps)))
        Q, H = CF.fit_facing(t, bind, n, fps, cut, contact=c["contact"], take_contact=c["at"], travel=0.5, smooth=0.3, snap=1.5)
        if "reach" in c:
            Q, H = CF.reach_down(Q, H, bind, fps, c["contact"], *c["reach"])
        if c.get("keep_right"):                               # the hurley hand keeps the authored grip and reach
            right = [CF.ORDER.index(k) for k in ("R_arm", "R_fore", "R_hand", "hurley")]
            Q[:, right] = old[name][0][:, right]
        out[name] = (Q, H, fps)
    out.update(hurling_swing(out, bind))
    return out


# The batting take on its own looks like baseball: the bat waits above the shoulder, then goes flat through belt height.  A hurler
# brings the hurley up as he throws the ball, and swings down to meet it at knee height (GAA Learning, "Striking from the hand").  So the
# strike from the hand and the puck-out keep the stride and hips of the batting take, and take the back, arms and hurley from the
# downswing used for the ground strike, whose own top and finish (a golfer's, hands over the shoulder) are left out.  keys: clip seconds -> seconds of the ground strike; the way up is the way down, backwards.
SWING_CONTACT = 0.3
HURLING_SWING = {
    "strike_overhead": dict(contact=17 / 30, keys=((0.0, 0.235), (0.26, 0.15), (0.40, 0.145), (17 / 30, 0.3), (0.69, 0.395), (1.2, 0.41))),
    "puckout": dict(contact=1.2, keys=((0.0, 0.24), (0.40, 0.235), (0.86, 0.15), (1.03, 0.14), (1.2, 0.3), (1.33, 0.395), (1.8, 0.41))),
}
SWING_COCK = (-0.30, 0.80, -0.52)                             # where the hurley points at the top: up and back over his right shoulder
SWING_RISE = 14.0                                             # degrees more upright than over a ball on the grass, at contact
HURLEY_ALONG = np.array([-0.3090, -0.9511, 0.0])             # grip to bas in the bind pose, as in gen_hurler_squad.py


def hurling_swing(clips, bind):
    J = CF.ORDER.index
    Qg, Hg, fg = clips["strike_ground"]
    Gg = CF.world(Qg, Hg, bind)[1]
    low = [J(k) for k in CF.ORDER if k != "hips" and not k.endswith(("thigh", "shin", "foot"))]
    out = {}
    for name, c in HURLING_SWING.items():
        Q, H, fps = clips[name]
        P, G = CF.world(Q, H, bind)
        t = np.arange(len(Q)) / fps
        kt, ks = np.array(c["keys"]).T
        src = np.clip(PchipInterpolator(kt, ks)(np.minimum(t, kt[-1])), 0, (len(Qg) - 1) / fg)
        W = G.copy()
        for j in low + [J("hips")]:
            W[:, j] = Slerp(np.arange(len(Qg)) / fg, Rotation.from_matrix(Gg[:, j]))(src).as_matrix()
        turn = (Rotation.from_matrix(G[:, J("hips")]).inv() * Rotation.from_matrix(W[:, J("hips")])).as_rotvec()
        W[:, J("hips")] = G[:, J("hips")] @ Rotation.from_rotvec(turn / 2).as_matrix()      # half way, so the waist is not wrung
        k = int(round(c["contact"] * fps))
        aim = (CF.world(Qg, Hg, bind)[0][int(round(SWING_CONTACT * fg)), J("R_hand")] - Hg[int(round(SWING_CONTACT * fg))]) * [1, 0, 1]
        axis = np.cross([0, 1, 0], aim / np.linalg.norm(aim))
        w = np.exp(-((t - c["contact"]) / np.where(t < c["contact"], 0.16, 0.14)) ** 2)
        up = Rotation.from_rotvec(-axis * np.radians(SWING_RISE) * w[:, None]).as_matrix()
        half = Rotation.from_rotvec(-axis * np.radians(SWING_RISE) * w[:, None] / 2).as_matrix()
        for j in low:
            W[:, j] = (half if j == J("spine") else up) @ W[:, j]
        # cock the wrists on the way up and let them go on the way down
        s = np.clip((t - (kt[2] - 0.34)) / 0.26, 0, 1) * np.clip((c["contact"] - 0.045 - t) / 0.13, 0, 1)
        s = s * s * (3 - 2 * s)
        grip = CF.world(np.tile([0, 0, 0, 1.0], (1, len(CF.ORDER), 1)), H[:1], bind)[1][0, J("hurley")] @ HURLEY_ALONG
        for i in range(len(Q)):
            d = W[i, J("hurley")] @ grip
            full = CF.minrot(d, np.array(SWING_COCK) / np.linalg.norm(SWING_COCK))
            v = Rotation.from_matrix(full).as_rotvec() * s[i]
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


def build(bind, only=False, old=None, cmu=None, shipped=None):
    """old: clip name -> (Q, hips) of the authored clip, whose length, frame count and stride phase are kept."""
    if only:
        out = {}
        for f in sorted(glob.glob(TAKES + "/hurling/*.bvh") + glob.glob(TAKES + "/hurling_full/*.bvh")):
            t = CF.load_take(f)
            out["t_" + os.path.basename(f)[:-4]] = CF.fit(t, bind, len(t.P), t.fps, travel=0.0) + (t.fps,)
        return out
    out = {}
    arms = [CF.ORDER.index(k) for k in ("L_arm", "L_fore", "L_hand", "R_arm", "R_fore", "R_hand", "hurley")]
    for name, c in {**CLIPS, **(CMU_RUNS if cmu else {})}.items():
        t = cmu_take(cmu, c) if name in CMU_RUNS else CF.load_take(os.path.join(TAKES, c["take"] + ".bvh"))
        if c.get("mirror"):
            t = CF.mirrored(t)
        Q0, H0, fps = old[name]
        n = len(Q0)
        if "loop" in c:
            a, b = CF.find_loop(t, *c["loop"])
            Q, H = CF.fit(t, bind, n, fps, window=(a, b), loop=True, carry=c["carry"], smooth=0.5)
            if "ground" in c:
                h = CF.at(t, "Hips")
                assert abs(np.linalg.norm((h[b] - h[a])[[0, 2]]) - c["ground"]) < 0.02, name
            if name != "idle":                                # same foot forward at the same moment as before
                L, R = CF.ORDER.index("L_foot"), CF.ORDER.index("R_foot")
                a, b = CF.world(Q0, H0, bind)[0], CF.world(Q, H, bind)[0]
                a, b = (a[:-1, L] - a[:-1, R])[:, 2], (b[:-1, L] - b[:-1, R])[:, 2]
                k = int(np.argmax([np.dot(a, np.roll(b, i)) for i in range(n - 1)]))
                Q, H = (np.roll(x[:-1], k, axis=0) for x in (Q, H))
                Q, H = np.concatenate([Q, Q[:1]]), np.concatenate([H, H[:1]])
        else:
            cut = c["cut"]
            if cut is None:                                   # get-up: from lying still to standing
                y = CF.at(t, "Hips")[:, 1]
                up = int(np.argmax(y > 0.93))
                cut = (max(0, int(np.nonzero(y[:up] < y[:up].min() + 0.05)[0][-1]) - 6), min(len(y) - 1, up + 6))
            Q, H = CF.fit(t, bind, n, fps, window=cut, contact=c.get("contact"), take_contact=c.get("take_contact"),
                          carry=c["carry"], travel=0.35, smooth=0.5)
        if c.get("keep_arms"):
            Q[:, arms] = Q0[:, arms]
        out[name] = (Q, H, fps)
    out.update(cmu_strikes(cmu, bind, old) if cmu else {k: shipped[k] for k in (*CMU_CLIPS, *CMU_RUNS)})
    return out
