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
import json as _json, tempfile as _tf, os as _os
_d = {"clips": {"run": {"bones": {"Hips": {"t": [v for k in range(20) for v in (0, .95 + .1 * np.sin(k / 3.18), 0)]}}},
                "jump": {"bones": {"Hips": {"t": [v for k in range(20) for v in (0, .95 + .3 * np.sin(k / 3.18), 0)]}}}}}
_f = _os.path.join(_tf.mkdtemp(), "rig.json"); _json.dump(_d, open(_f, "w"))
JL.damp_vertical_rig_json(_f, "Hips", .10, log=None, only=lambda c: c == "run")
_o = _json.load(open(_f))["clips"]
_ry = np.array(_o["run"]["bones"]["Hips"]["t"]).reshape(-1, 3)[:, 1]
_jy = np.array(_o["jump"]["bones"]["Hips"]["t"]).reshape(-1, 3)[:, 1]
rec("a bouncing run loop's hip height is damped to 10 cm about its mean; other clips untouched",
    abs((_ry.max() - _ry.min()) - .10) < 1e-3 and abs(_ry.mean() - (.95 + .1 * np.sin(np.arange(20) / 3.18)).mean()) < 1e-3
    and _jy.max() - _jy.min() > .5, (_ry.max() - _ry.min(), _jy.max() - _jy.min()))
print("%d checks, %d failed" % (6, len(fails)))
sys.exit(1 if fails else 0)
