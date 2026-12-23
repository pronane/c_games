#!/usr/bin/env python3
"""sforge.clipfit: Meshy takes on a game's own joints and timing.   python tools/test_clipfit.py"""
import os
import sys

import numpy as np

SF = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, SF)
from sforge import clipfit as CF  # noqa: E402

n = 0


def ok(cond, label):
    global n
    assert cond, label
    n += 1
    print("PASS", label)


s18, c18 = np.sin(np.radians(18)), np.cos(np.radians(18))
B = {"hips": (0, .95, 0), "spine": (0, 1.08, 0), "chest": (0, 1.25, 0), "neck": (0, 1.48, 0), "head": (0, 1.55, 0)}
for s, x in (("L", 1.0), ("R", -1.0)):
    d, sh = np.array([s18 * x, -c18, 0]), np.array([0.21 * x, 1.40, 0])
    B.update({s + "_arm": sh, s + "_fore": sh + d * .29, s + "_hand": sh + d * .55, s + "_thigh": (.09 * x, .92, 0), s + "_shin": (.09 * x, .5, 0), s + "_foot": (.09 * x, .08, 0)})
B["hurley"] = B["R_hand"]
B = {k: np.array(v, float) for k, v in B.items()}
T = os.path.join(SF, "motion_library_owned", "src", "meshy")

jog = CF.load_take(os.path.join(T, "hurling_full", "jog.bvh"))
ok(1.70 < jog.rest[:, 1].max() < 1.85, "take reads in metres")
a, b = CF.find_loop(jog, 0.65, 0.80)
Q, H = CF.fit(jog, B, 26, 30.0, window=(a, b), loop=True, carry=1.0)
ok(Q.shape == (26, 18, 4) and np.allclose(np.linalg.norm(Q, axis=2), 1), "keeps the asked frame count, unit rotations")
P, _ = CF.world(Q, H, B)
ok(np.linalg.norm(P[0] - P[-1], axis=1).max() < 0.03, "loop closes")
ok(np.linalg.norm(np.diff(P, axis=0), axis=2).max() < 0.25, "no pops between frames")
f = P[:, [10, 16], 1]
ok(0.03 < f.min() and f.min(1).max() < 0.30, "feet stay near the turf")
z = P[:, 10, 2] - P[:, 16, 2]
ok(z.max() > 0.25 and z.min() < -0.25, "both legs stride")
t = CF.load_take(os.path.join(T, "hurling", "strike.bvh"))
Q1, H1 = CF.fit(t, B, 37, 30.0, window=(10, 60), contact=0.6, take_contact=43)
Q2, H2 = CF.fit(t, B, 51, 30.0, window=(10, 60))
c1, c2 = CF.world(Q1, H1, B)[0][18, 7] - H1[18], CF.world(Q2, H2, B)[0][33, 7] - H2[33]
ok(np.linalg.norm(c1 - c2) < 0.05, "the take's contact pose lands on the game's contact time")
m = CF.mirrored(jog)
ok(np.allclose(CF.at(m, "LeftHand"), CF.at(jog, "RightHand") * [-1, 1, 1]) and np.allclose(CF.mirrored(m).G, jog.G), "mirrored swaps hands, twice gives the take back")
ok(np.allclose(np.linalg.det(m.G), 1), "mirrored turns are still turns")
Q4, H4 = CF.fit(t, B, 37, 30.0, window=(10, 60), contact=0.6, take_contact=43, snap=1.5)
v1, v4 = (np.linalg.norm(np.diff(CF.world(q, h, B)[0][:, 13], axis=0), axis=1)[16:20].max() for q, h in ((Q1, H1), (Q4, H4)))
ok(v4 > v1 * 1.1 and np.allclose(Q4[0], Q1[0], atol=0.05) and np.allclose(Q4[-1], Q1[-1], atol=0.05), "snap: quicker through the hit, same ends")
Q5, H5 = CF.reach_down(Q1, H1, B, 30.0, 0.6, 0.15, 20)
P1, P5 = CF.world(Q1, H1, B)[0], CF.world(Q5, H5, B)[0]
ok(P5[18, 13, 1] < P1[18, 13, 1] - 0.15, "reach_down lowers the striking hand at contact")
ok(np.abs(P5[:, [10, 16]] - P1[:, [10, 16]]).max() < 0.03 and np.allclose(P5[0], P1[0], atol=0.02), "reach_down keeps the feet and the clip's start")
print(f"test_clipfit: ALL PASS ({n} checks)")
