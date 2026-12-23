"""The hurling clips: Meshy takes stored in Sprite Forge, fitted to the game's joints and timing (sforge/clipfit.py)."""
from __future__ import annotations

import glob
import os
import sys

import numpy as np

SF = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "sprite_forge")
sys.path.insert(0, SF)
from sforge import clipfit as CF  # noqa: E402

TAKES = os.path.join(SF, "motion_library_owned", "src", "meshy")


# game clip -> take, cut (frames, or loop length range in seconds), options.  Only clips that beat the authored ones are here.
# The Meshy hurling strikes, puck-out and lift are NOT used: in every take the hurley stays above waist height, so it cannot
# meet the ball ("ground_strike" never gets below 1.3 m).  The golf, hockey and baseball prompts (hurling_strikes) are no better:
# the bas stays above 0.3 m and is slow when it is low.  The authored strikes do meet it and stay until better takes exist.
CLIPS = {
    "idle": dict(take="hurling_full/ready_stance", loop=(1.2, 1.9), carry=0.0),
    "jog": dict(take="hurling_full/jog", loop=(0.65, 0.80), carry=1.0),
    "sprint": dict(take="rugby/sprint", loop=(0.55, 0.66), carry=1.0),
    "solo_run": dict(take="gaelic/carry", loop=(0.62, 0.72), carry=0.0, keep_arms=True),
    "knocked_down": dict(take="hurling/fall", cut=(20, 62), carry=0.0),
    "get_up": dict(take="aussie_rules/get_up", cut=None, carry=0.0),
    "celebrate": dict(take="hurling/celebrate_point", cut=(6, 58), carry=0.0),
    # the take catches right-handed, the game catches with the free left hand
    "catch_high": dict(take="hurling_strikes/high_catch", mirror=True, cut=(11, 49), contact=14 / 30, take_contact=28, carry=0.0),
}


def build(bind, only=False, old=None):
    """old: clip name -> (Q, hips) of the authored clip, whose length, frame count and stride phase are kept."""
    if only:
        out = {}
        for f in sorted(glob.glob(TAKES + "/hurling/*.bvh") + glob.glob(TAKES + "/hurling_full/*.bvh")):
            t = CF.load_take(f)
            out["t_" + os.path.basename(f)[:-4]] = CF.fit(t, bind, len(t.P), t.fps, travel=0.0) + (t.fps,)
        return out
    out = {}
    arms = [CF.ORDER.index(k) for k in ("L_arm", "L_fore", "L_hand", "R_arm", "R_fore", "R_hand", "hurley")]
    for name, c in CLIPS.items():
        t = CF.load_take(os.path.join(TAKES, c["take"] + ".bvh"))
        if c.get("mirror"):
            t = CF.mirrored(t)
        Q0, H0, fps = old[name]
        n = len(Q0)
        if "loop" in c:
            Q, H = CF.fit(t, bind, n, fps, window=CF.find_loop(t, *c["loop"]), loop=True, carry=c["carry"], smooth=0.5)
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
    return out
