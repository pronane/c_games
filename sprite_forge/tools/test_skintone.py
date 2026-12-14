#!/usr/bin/env python3
"""Skin tone transfer for derived identities (#758)."""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import skintone as ST  # noqa: E402

fails = []
ran = []


def rec(name, ok, detail=""):
    ran.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  " + str(detail)))
    if not ok:
        fails.append(name)


x = np.random.default_rng(0).random((200, 3))
rec("sRGB -> Lab -> sRGB round trip", np.abs(ST.lab_to_rgb(ST.rgb_to_lab(x)) - x).max() < 1e-6)
rec("Lab of white and of mid grey", np.allclose(ST.rgb_to_lab(np.ones(3)), [100, 0, 0], atol=.05)
    and abs(ST.rgb_to_lab(np.full(3, .5))[0] - 53.39) < .1)
# a fair 'atlas': pinkish skin with pores, a band of dark painted hair
rng = np.random.default_rng(1)
fair = np.clip(np.array([.88, .70, .60]) + rng.normal(0, .02, (96, 96, 3)), 0, 1).astype(np.float32)
fair[:12] = [.06, .05, .045]
deep = np.clip(np.array([.33, .21, .15]) + rng.normal(0, .015, (96, 96, 3)), 0, 1).astype(np.float32)
tm, ts = ST.lab_stats(deep)
out = ST.retone(fair, tm, ts)
lo, lt = ST.rgb_to_lab(out[40:].reshape(-1, 3)).mean(0), ST.rgb_to_lab(deep.reshape(-1, 3)).mean(0)
rec("the skin takes the target's lightness and undertone (Lab within 2)", np.abs(lo - lt).max() < 2, (lo, lt))
rec("pores and shading survive (texture kept, not a flat fill)", out[40:].std() > .005)
rec("painted hair stays darker than the skin, and neutral (not lifted to purple-grey)",
    out[:12].mean() < out[40:].mean() * .6 and np.ptp(out[:12].mean((0, 1))) < .05, out[:12].mean((0, 1)))
o2 = ST.retone(fair, tm, ts, lightness=tm[0] + 8)
rec("a lighter take of the same undertone is lighter", ST.luminance(o2) > ST.luminance(out) + .03)
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
