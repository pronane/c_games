#!/usr/bin/env python3
"""Push a kit part (and its LODs) back out over its identity's own skin, in place (#758).

Owner, 19 Dec: "the knee comes out over the sock like it's deformed".  A face swapped into a slot
(tools/synth_squad.py) brings a new body, and the shared-skeleton refit (sforge.refit) moves it again; the slot's
socks, tailored to the old legs, were left with up to 3 cm of the new knee through their front.  This runs on the
final body, after the refit, and tucks the skin under the part: wherever leg skin stands outside the cloth's outer
surface (per leg, per 5 mm slice, per angle round the leg) it is pulled in to `clear` metres inside it, up to just
under the hem, so the visible knee keeps its shape. (Pushing the cloth out instead moved the socks' folded inner
layer the wrong way.)

    python3 sprite_forge/tools/clear_kit.py --glb GAME/Data/models/soccer_player.glb --ids v0,v1,v14 [--part socks]
"""
from __future__ import annotations

import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import tailor as T  # noqa: E402

CLEAR = {"socks": .004}          # m of skin kept under the part
KNEE_BLEND = .035                # m over the hem in which the leg widens from the sock's edge...
KNEE_FLARE = .015                # ...by at most this much (smoothstep): no overhang


def through(body, part, floor=None):
    """(share, max m) of the leg skin, within the part's height above `floor`, that stands outside the part's outer
    surface (per leg, per 1 cm slice, per angle round the leg)."""
    out, worst, n = 0, 0.0, 0
    lo, hi = part.V[:, 1].min(), part.V[:, 1].max()
    lo = max(lo, floor) if floor is not None else lo            # (above the boots: inside them nothing shows)
    for side in (-1, 1):
        for y in np.arange(lo + .01, hi - .005, .01):
            sr = _sock_radius(part, side, y)
            bs = (body.V[:, 0] * side > .02) & (np.abs(body.V[:, 1] - y) < .006)
            if sr is None or not bs.any():
                continue
            c, R = sr
            bp = body.V[bs][:, [0, 2]] - c
            rb = np.linalg.norm(bp, axis=1)
            near = rb < .12
            if not near.any():
                continue
            a = np.arctan2(bp[near, 1], bp[near, 0])
            k = ((a + np.pi) / (2 * np.pi) * len(R)).astype(int) % len(R)
            poke = rb[near] - R[k]
            out += int((poke > .002).sum()); n += len(poke); worst = max(worst, float(poke.max()))
    return (out / n if n else 0.0), max(worst, 0.0)


def _cut(V, F, y):
    """xz points where the mesh's triangles cross the plane at height y (a sparse sock has 1-7 vertices per cm of
    shin, but its long triangles cross every height)."""
    P = V[F]
    d = P[:, :, 1] - y
    pts = []
    for i, j in ((0, 1), (1, 2), (2, 0)):
        m = (d[:, i] * d[:, j]) < 0
        t = d[m, i] / (d[m, i] - d[m, j])
        pts.append(P[m, i] + t[:, None] * (P[m, j] - P[m, i]))
    q = np.concatenate(pts) if pts else np.zeros((0, 3))
    return q[:, [0, 2]]


def _sock_radius(part, side, y, bins=48):
    """(centre xz, radius per angle bin) of the part's outer surface on one leg at height y, or None: the largest
    radius of its cross-section at each angle (the socks' normals cannot be trusted: one leg's point inward)."""
    q = _cut(part.V, part.F, y)
    q = q[q[:, 0] * side > 0]
    if len(q) < 12:
        return None
    c = q.mean(0)
    rad = q - c
    r = np.linalg.norm(rad, axis=1)
    a = np.arctan2(rad[:, 1], rad[:, 0])
    k = ((a + np.pi) / (2 * np.pi) * bins).astype(int) % bins
    R = np.full(bins, np.nan)
    for b in range(bins):
        if (k == b).any():
            R[b] = r[k == b].max()
    good = ~np.isnan(R)                                      # empty bins: their neighbours' radius (circularly)
    if good.sum() < bins // 3:
        return None
    idx = np.arange(bins)
    return c, np.interp(idx, idx[good], R[good], period=bins)


def tuck(body, part, clearance, top_margin=.008, floor=None):
    """Body vertices under `part` pulled radially in to `clearance` inside its outer surface (only below its hem,
    top_margin under the top, so the visible knee keeps its shape): skin can no longer show through the cloth."""
    V = body.V.astype(np.float64).copy()
    lo, hi = part.V[:, 1].min(), part.V[:, 1].max()
    lo = max(lo, floor) if floor is not None else lo
    moved = 0
    for side in (-1, 1):
        for y in np.arange(lo + .02, hi - top_margin, .005):
            sr = _sock_radius(part, side, y)
            if sr is None:
                continue
            c, R = sr
            bs = (V[:, 0] * side > .02) & (np.abs(V[:, 1] - y) < .0025)
            if not bs.any():
                continue
            bp = V[bs][:, [0, 2]] - c
            rb = np.linalg.norm(bp, axis=1)
            near = rb < .12
            a = np.arctan2(bp[:, 1], bp[:, 0])
            k = ((a + np.pi) / (2 * np.pi) * len(R)).astype(int) % len(R)
            lim = R[k] - clearance
            fix = near & (rb > lim)
            if fix.any():
                ii = np.nonzero(bs)[0][fix]
                scale = (lim[fix] / np.maximum(rb[fix], 1e-9))[:, None]
                V[ii[:, None], [0, 2]] = c + bp[fix] * scale
                moved += int(fix.sum())
        # over the hem: the leg widens from the sock's edge over KNEE_BLEND instead of overhanging it (owner, 19 Dec:
        # "the knees come out to the side or over the sock")
        y0 = hi - top_margin
        edge = _sock_radius(part, side, y0)
        if edge is None:
            continue
        c, R = edge
        for y in np.arange(y0, y0 + KNEE_BLEND, .0025):
            t = (y - y0) / KNEE_BLEND
            flare = KNEE_FLARE * t * t * (3 - 2 * t)
            bs = (V[:, 0] * side > .02) & (np.abs(V[:, 1] - y) < .00125)
            if not bs.any():
                continue
            bp = V[bs][:, [0, 2]] - c
            rb = np.linalg.norm(bp, axis=1)
            a = np.arctan2(bp[:, 1], bp[:, 0])
            k = ((a + np.pi) / (2 * np.pi) * len(R)).astype(int) % len(R)
            lim = R[k] + flare
            fix = (rb < .12) & (rb > lim)
            if fix.any():
                ii = np.nonzero(bs)[0][fix]
                V[ii[:, None], [0, 2]] = c + bp[fix] * (lim[fix] / np.maximum(rb[fix], 1e-9))[:, None]
                moved += int(fix.sum())
    return V, moved


def clear(glb, ids, part="socks", clearance=None, log=print):
    clr = CLEAR.get(part, .004) if clearance is None else clearance
    by_prefix = {}
    for v in ids:
        pre = v.rstrip("_") + "_"
        parts = T.read_parts(glb, pre)
        body, cloth = parts.get("body"), parts.get(part)
        if body is None or cloth is None:
            continue
        boots = parts.get("boots")
        floor = float(boots.V[:, 1].max()) - .02 if boots is not None else None   # the boots hide the rest
        before = through(body, cloth, floor)
        new = {}
        for name in [n for n in parts if n == "body" or n.startswith("body_lod")]:
            b = parts[name]
            V, _ = tuck(b, cloth, clr, floor=floor)
            new[name] = T.Part(pre + name, V.astype(np.float32), b.N, b.UV, b.J, b.W, b.F, b.material)
        after = through(new["body"], cloth, floor)
        log("%s%s: skin through it %.1f%% (max %.1f mm) -> %.1f%% (max %.1f mm)" % (
            pre, part, before[0] * 100, before[1] * 1e3, after[0] * 100, after[1] * 1e3))
        by_prefix[pre] = new
    if by_prefix:
        T.replace_parts(glb, glb, by_prefix)
    return by_prefix


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    ap.add_argument("--ids", required=True, help="comma list, e.g. v0,v1,v14")
    ap.add_argument("--part", default="socks")
    ap.add_argument("--clear", type=float, help="m of skin kept under the part (default per part)")
    a = ap.parse_args(argv)
    clear(a.glb, a.ids.split(","), a.part, a.clear)
    return 0


if __name__ == "__main__":
    sys.exit(main())
