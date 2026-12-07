#!/usr/bin/env python3
"""sforge.refit: a body whose joints sit away from the reference's is moved so its bend points land on them."""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from sforge import refit as R  # noqa: E402

fails = []


def check(ok, msg):
    print(("ok   " if ok else "FAIL ") + msg)
    if not ok:
        fails.append(msg)


# a 3-bone chain (root 0 -> 1 -> 2) along +y, rings where the bones overlap
par = [-1, 0, 1]
children = {0: [1], 1: [2], 2: []}


def chain(y1, y2, top):
    ys = np.linspace(0, top, 300)
    P = np.c_[np.zeros_like(ys), ys, np.zeros_like(ys)]
    J = np.zeros((len(ys), 4), int); W = np.zeros((len(ys), 4))
    for i, y in enumerate(ys):
        if y < y1 - .05:
            J[i, 0], W[i, 0] = 0, 1
        elif y < y1 + .05:
            J[i, :2], W[i, :2] = (0, 1), (.5, .5)
        elif y < y2 - .05:
            J[i, 0], W[i, 0] = 1, 1
        elif y < y2 + .05:
            J[i, :2], W[i, :2] = (1, 2), (.5, .5)
        else:
            J[i, 0], W[i, 0] = 2, 1
    return P, J, W


Pr, Jr, Wr = chain(.5, 1.0, 1.4)              # reference
P, J, W = chain(.6, 1.25, 1.7)                # a taller body: joints 10 and 25 cm higher
ref = R.joint_rings(Pr, Jr, Wr, par)
rings = R.joint_rings(P, J, W, par)
before = max(R.offsets_cm(rings, ref).values())
corr = R._bone_corrections(rings, ref, par, children)
Q = P + R._displace(P, J, W, corr)
after = max(R.offsets_cm(R.joint_rings(Q, J, W, par), ref).values())
check(before > 20, "the taller body's joints start well off the reference (%.1f cm)" % before)
check(after < 1.0, "after refit its bend points sit on the reference's (%.2f cm)" % after)
check(bool(np.all(np.diff(Q[:, 1]) > -.002)), "the chain stays in order (segments stretch or shrink smoothly, no folds over 2 mm)")
print("\n%s" % ("all refit checks passed" if not fails else "%d failed" % len(fails)))
sys.exit(1 if fails else 0)
