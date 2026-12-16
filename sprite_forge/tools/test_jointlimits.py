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
# smooth_vertical: a two-step cycle whose height falls in a V at each foot change becomes a rise and fall
_n = 41
_u = np.arange(_n) / (_n - 1)
_v = .95 - .08 * np.abs(np.sin(2 * np.pi * _u))           # a cusp at each step (|sin|), closed loop
_s = JL._smooth_periodic(_v, 4)
_jerk = lambda y: np.abs(np.diff(y, 2)).max()
rec("a V-shaped step bob is smoothed (peak jolt at least halved) and the loop stays closed",
    _jerk(_s) < .5 * _jerk(_v) and abs(_s[-1] - _s[0]) < 1e-9, (_jerk(_v), _jerk(_s)))
_c = .95 + .04 * np.cos(4 * np.pi * _u)                    # already smooth: two rises a cycle
rec("a smooth step bob is kept as it is", np.allclose(JL._smooth_periodic(_c, 4), _c, atol=1e-6))
_d2 = {"clips": {"sprint": {"bones": {"Hips": {"t": [x for y in _v for x in (0, float(y), 0)]}}}}}
_f2 = _os.path.join(_tf.mkdtemp(), "rig.json"); _json.dump(_d2, open(_f2, "w"))
JL.smooth_vertical_rig_json(_f2, "Hips", 4, log=None)
_sy = np.array(_json.load(open(_f2))["clips"]["sprint"]["bones"]["Hips"]["t"]).reshape(-1, 3)[:, 1]
rec("smooth_vertical_rig_json smooths a rig JSON clip's hip height", _jerk(_sy) < .5 * _jerk(_v))
# restyle_swing: an arm that only swung behind the body (0 to -40 deg) swings both ways about -8, at least 60 wide
_ps = np.radians(np.linspace(0, 40, 9))
_qa = np.stack([np.sin(_ps / 2), 0 * _ps, 0 * _ps, np.cos(_ps / 2)], 1)
_q2, _old, _new = JL.restyle_swing(_qa, [0, -1, 0], -8, 60)
_p2 = JL.swing_pitch(_q2, [0, -1, 0])
rec("a behind-only arm swing is re-centred and widened (forward +22, back -38)",
    abs(_p2.max() - 22) < .5 and abs(_p2.min() + 38) < .5 and abs(_old[0]) < .5 and abs(_old[1] + 40) < .5, (_old, _new))
_q3, _, _ = JL.restyle_swing(_q2, [0, -1, 0], -8, 60)
rec("re-centring is idempotent (a second pass changes nothing)", np.allclose(np.abs((_q3 * _q2).sum(1)), 1, atol=1e-6))
# compress_bend: a 130 deg knee eased under the 115 cap, 90 left alone, the hinge axis kept
_ang = np.radians([90.0, 105.0, 130.0, 160.0])
_qk = np.stack([np.sin(_ang / 2), 0 * _ang, 0 * _ang, np.cos(_ang / 2)], 1)
_qk2, _o, _n = JL.compress_bend(_qk)
_a2 = np.degrees(2 * np.arccos(np.abs(_qk2[:, 3])))
rec("knee bend soft-capped: 90 kept, 105 barely touched, 130 and 160 under 115, order kept",
    abs(_a2[0] - 90) < 1e-6 and 100 < _a2[1] <= 105 and _a2[2] < 115 and _a2[3] < 115 and np.all(np.diff(_a2) > 0), _a2)
rec("... about the same hinge axis", np.allclose(_qk2[:, 1:3], 0) and np.all(_qk2[:, 0] > 0))
# 13 Dec (owner: footballers are not sprinters): a sprinter's 80 deg arm swing is narrowed to a footballer's 55
_pw = np.radians(np.linspace(-60, 20, 9))
_qw = np.stack([-np.sin(_pw / 2), 0 * _pw, 0 * _pw, np.cos(_pw / 2)], 1)
_qn, _, _ = JL.restyle_swing(_qw, [0, -1, 0], -4, 45, 55)
_pn = JL.swing_pitch(_qn, [0, -1, 0])
rec("restyle_swing narrows a sprinter's 80 deg swing to a footballer's 55, about the new centre",
    abs(np.ptp(_pn) - 55) < .5 and abs((_pn.max() + _pn.min()) / 2 + 4) < .5, (np.ptp(_pn), _pn.max(), _pn.min()))
rec("footballer swing targets: short, growing with pace", JL._swing_targets(6)[2] <= 62 and JL._swing_targets(6)[1] > JL._swing_targets(2)[1])
print("%d checks, %d failed" % (15, len(fails)))
sys.exit(1 if fails else 0)
