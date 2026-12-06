#!/usr/bin/env python3
"""Anatomical joint limits on clips (v11.53, sforge.jointlimits). No GPU, no game files."""
import os
import sys

import numpy as np
from scipy.spatial.transform import Rotation as R

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import jointlimits as JL  # noqa: E402

fails = []


def rec(name, ok, info=""):
    print("%s  %-60s %s" % ("PASS" if ok else "FAIL", name, info))
    if not ok:
        fails.append(name)


ang = np.array([[-95.0], [-30.0], [10.0], [40.0]])
q = R.from_euler("x", ang, degrees=True).as_quat()
q2, corr = JL.clamp_quats(q, np.array([0, 0, 0, 1.0]), JL.ANKLE_LIMITS_GAIT["LFoot"])
x = R.from_quat(q2).as_euler("xyz", degrees=True)[:, 0]
rec("a pointed foot is brought to 35 down, an in-range one untouched", np.allclose(x, [-35, -30, 10, 25], atol=.01), x.round(1))
rec("the largest correction is reported", abs(corr - 60) < .01, corr)
rest = R.from_euler("x", 20, degrees=True).as_quat()
q3, _ = JL.clamp_quats(R.from_euler("x", np.array([[20.0 - 80]]), degrees=True).as_quat(), rest, JL.ANKLE_LIMITS["LFoot"])
rec("limits are relative to the rest rotation", abs(R.from_quat(q3).as_euler("xyz", degrees=True)[0, 0] - (20 - 55)) < .01)
qq = R.from_euler("x", np.linspace(-90, 0, 30)[:, None], degrees=True).as_quat()
qq[::2] *= -1                                         # the same rotations, alternate hemispheres
q4, _ = JL.clamp_quats(qq, np.array([0, 0, 0, 1.0]), JL.ANKLE_LIMITS_GAIT["LFoot"])
rec("each key keeps its own hemisphere (no sign flips between keys)", ((q4 * qq).sum(1) > 0).all())
rec("strikes of the ball may point the foot further than gait",
    JL.is_strike("soccer_sc_shot_01") and JL.is_strike("soccer_volley") and not JL.is_strike("soccer_sc_carry_01")
    and not JL.is_strike("soccer_run") and JL.ANKLE_LIMITS["LFoot"]["x"][0] < JL.ANKLE_LIMITS_GAIT["LFoot"]["x"][0])
print("%d checks, %d failed" % (5, len(fails)))
sys.exit(1 if fails else 0)
