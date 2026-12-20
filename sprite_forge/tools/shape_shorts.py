#!/usr/bin/env python3
"""Reshape every identity's tailored shorts (and their LODs) into modern match shorts, in place (#758).

Owner, 19 Dec: "the shorts now look like skirts" - the 6 Dec cut (hem ~15 cm above the knee, 2.6 cm off the leg, a
3.5 cm flare) hung as one straight tube on the leaner athletic legs.  A mid-thigh, close cut was tried the same day and
rejected ("shorts for soccer players longer - you can see this from all the FIFA and eFootball videos"): the shorts
are long, near the knee, and loose, with the two legs clearly separate.  The shorts' source (MakeHuman's skin-tight clothes) is
not in a shipped GLB, so the tailored shorts are reshaped where they are:

  1. length: each leg tube is scaled from the crotch so the hem sits HEM_ABOVE_KNEE over the knee (the knee
     from the sock tops, which sit just under it); mesh, UVs and skin weights are kept
  2. legs: below the crotch the cloth is pulled in to LEG_CAP off the thigh (tailor.follow_body, a per-vertex cap
     easing from the hips' own fit), so the legs separate instead of a skirt's single tube
  3. never through: the skin stays tailor.clear_body's clearance under it

    python3 sprite_forge/tools/shape_shorts.py --glb GAME/Data/models/soccer_player.glb [--ids v0,v1,...]
"""
from __future__ import annotations

import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import tailor as T  # noqa: E402

HEM_ABOVE_KNEE = .10      # m: near the knee, as in eFootball and FC 25 (owner, 6 and 19 Dec)
KNEE_OVER_SOCK = .03      # m: the knee's centre over the sock tops (the socks end just under the knee)
LEG_CAP = .028            # m: loose leg tubes, still two of them (a single tube read as a skirt)
HIP_CAP = .03             # m: the hips and seat keep their own fit (the shirt hem rides over the waistband)
CAP_BLEND = .05           # m under the crotch over which the cap eases from HIP_CAP to LEG_CAP
CLEARANCE = .004          # m of skin always under the cloth


CROTCH_UNDER_HIP = .07    # m: the crotch under the hip joints' centre


def crotch_y(body, hips, thighs):
    """Height of the crotch: the hip joints (where the Hips and thigh bones share skin) less CROTCH_UNDER_HIP.
    (Standing thighs touch, so a gap between the legs opens only near the knees.)"""
    wh = (body.W * np.isin(body.J, hips)).sum(1)
    wt = (body.W * np.isin(body.J, thighs)).sum(1)
    ring = (wh > .25) & (wt > .25)
    if ring.sum() < 6:
        return None
    return float(body.V[ring, 1].mean()) - CROTCH_UNDER_HIP


def shape(parts, hips, thighs, log=print, pre=""):
    """-> {name: Part} for the shorts and their LODs of one identity's parts, or {} when it has none."""
    body, shorts, socks = parts.get("body"), parts.get("shorts"), parts.get("socks")
    if body is None or shorts is None or socks is None:
        return {}
    knee = float(socks.V[:, 1].max()) + KNEE_OVER_SOCK
    hem_now = float(shorts.V[:, 1].min())
    crotch = crotch_y(body, hips, thighs)
    if crotch is None:
        return {}
    hem_want = knee + HEM_ABOVE_KNEE
    if hem_want >= crotch - .03 or hem_want <= knee or abs(hem_want - hem_now) < .005:
        log("%sshorts: hem %.3f, crotch %.3f, want %.3f - left alone" % (pre, hem_now, crotch, hem_want))
        return {}
    s = (crotch - hem_want) / (crotch - hem_now)
    out = {}
    for name, p in parts.items():
        if not (name == "shorts" or name.startswith("shorts_lod")):
            continue
        V = p.V.astype(np.float64).copy()
        below = V[:, 1] < crotch
        V[below, 1] = crotch - (crotch - V[below, 1]) * s
        t = np.clip((crotch - V[:, 1]) / CAP_BLEND, 0, 1)
        cap = HIP_CAP + (LEG_CAP - HIP_CAP) * t * t * (3 - 2 * t)
        nb = T.neighbours(p.F, len(V))[0]
        V = T.follow_body(V, p.N, nb, body, cap, J=p.J, W=p.W, floor=CLEARANCE)
        V = T.clear_body(V, p.N, nb, body, CLEARANCE, J=p.J, W=p.W)
        out[name] = T.Part(pre + name, V.astype(np.float32), p.N, p.UV, p.J, p.W, p.F, p.material)
    log("%sshorts: hem %.0f -> %.0f cm above the knee, legs within %.1f cm of the thigh" % (
        pre, (hem_now - knee) * 100, (float(out["shorts"].V[:, 1].min()) - knee) * 100, LEG_CAP * 100))
    return out


def reshape(glb, ids=None, log=print):
    from sforge.glbpack import read_glb
    import re
    j, _ = read_glb(glb)
    prefixes = ids or sorted({m.group(1) for n in j["nodes"] for m in [re.match(r"^(v\d+)_body$", n.get("name", ""))]
                              if m and "mesh" in n}, key=lambda t: int(t[1:]))
    names = [j["nodes"][k].get("name", "").split(":")[-1] for k in j["skins"][0]["joints"]]
    hips = [i for i, n in enumerate(names) if n in ("Hips", "hips", "pelvis")]
    thighs = [i for i, n in enumerate(names) if n in ("LThigh", "RThigh", "thigh_l", "thigh_r")]
    by_prefix = {}
    for v in prefixes:
        pre = v.rstrip("_") + "_"
        new = shape(T.read_parts(glb, pre), hips, thighs, log=log, pre=pre)
        if new:
            by_prefix[pre] = new
    if by_prefix:
        T.replace_parts(glb, glb, by_prefix)
    return by_prefix


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    ap.add_argument("--ids", help="comma list (default: every identity)")
    a = ap.parse_args(argv)
    reshape(a.glb, a.ids.split(",") if a.ids else None)
    return 0


if __name__ == "__main__":
    sys.exit(main())
