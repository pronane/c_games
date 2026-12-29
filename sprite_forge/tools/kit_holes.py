"""Do a player's far levels still wear their kit?  Draws each level from the sides in flat colours, one per garment, and counts the
pixels well inside a garment (3 px from its edge at full detail) where something else shows, or nothing.

    python3 tools/kit_holes.py soccer_player.glb [v0,v12]     # per cent of kit pixels that are wrong, per player and level
"""
import os
import re
import sys
from types import SimpleNamespace as NS

import numpy as np
from scipy.ndimage import binary_erosion

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import mhrender as MR, tailor as T  # noqa: E402

PARTS = ("body", "jersey", "shorts", "socks", "boots")
FLAT = np.array([(1, 0, 0), (0, 1, 0), (0, 0, 1), (1, 1, 0), (1, 0, 1)], float)


def worn(P, level, yaw, size=(420, 900)):
    """Which part each pixel shows (-1: none).  P: {part or part_lodN: Part}; level '', '_lod1' ..."""
    names = [k for k in PARTS if k + level in P]
    ps = [NS(name=k, role="body", V=P[k + level].V, N=P[k + level].N, UV=P[k + level].UV * 0, F=P[k + level].F, C=None, image=k) for k in names]
    tex = {k: np.full((4, 4, 4), (*c, 1), np.float32) for k, c in zip(PARTS, FLAT)}
    im = np.asarray(MR.render(NS(images={}, parts=ps), [(p, p.V, p.N) for p in ps], MR.View(yaw=yaw, centre=(0, .75, 0), height=1.55), size, 1, (0, 0, 0),
                              images=tex).convert("RGB")).astype(float)
    n = np.linalg.norm(im, axis=2)
    r = ((im / np.maximum(n, 1)[..., None]) @ (FLAT / np.linalg.norm(FLAT, axis=1)[:, None]).T).argmax(2)
    r[n < 12] = -1
    return r


def holes(P, level, yaws=(0, 90, 180, 270)):
    """Per cent of the kit's pixels that are wrong at a level."""
    bad = kit = 0
    for y in yaws:
        near, far = worn(P, "", y), worn(P, level, y)
        for g in (1, 2, 3):
            m = binary_erosion(near == g, iterations=3)
            kit += m.sum()
            bad += (m & (far != g)).sum()
    return 100. * bad / max(kit, 1)


if __name__ == "__main__":
    names = [n.get("name", "") for n in T.read_glb(sys.argv[1])[0]["nodes"]]
    all_ = sorted({m.group(1) for m in (re.match(r"(v\d+)_body$", n) for n in names) if m}, key=lambda s: int(s[1:]))
    for v in sys.argv[2].split(",") if len(sys.argv) > 2 else all_:
        P = T.read_parts(sys.argv[1], v + "_")
        print(v, " ".join("%s %.2f %%" % (lv[1:], holes(P, lv)) for lv in ("_lod1", "_lod2")))
