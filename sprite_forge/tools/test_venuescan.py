#!/usr/bin/env python3
"""Stadium surface micro-structure gate (#691 stadium half, v13).

    python tools/test_venuescan.py

  1  every venue scan is deterministic: same seed, same sheets
  2  every sheet tiles: the wrap-adjacent difference matches the interior difference
  3  every sheet is band-limited: speckle_score stays under the same roof the skin maps use
  4  concrete reads as precast terrace: formwork joint grooves cut the height field and
     darken the albedo, roughness stays matte
  5  roof cladding reads as corrugated sheeting: one dominant ridge frequency along x,
     and the painted variant has no such single-axis peak
  6  a seat shell's fade is low-frequency (sun mottle, not noise) and its roughness spans
     the moulded-plastic range
  7  turf tints stay green-dominant over a green base and stay matte
  8  venue_pbr composes 8-bit sheets: unit-length outward normals, ORM channels in range,
     the metallic channel equal to the request
  9  the shipped AFL stadium GLB carries the bake: embedded images, textured materials,
     REPEAT samplers, and the file stays inside its size budget"""
from __future__ import annotations

import json
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import venuescan as V  # noqa: E402
from sforge.lookmaps import speckle_score  # noqa: E402

# Baked stadium GLB lives in the aussies game folder; the path comes from the
# environment so this tool stays self-contained (#413). CI sets it explicitly;
# locally the check is skipped when the variable is absent.
STADIUM = os.environ.get("VENUESCAN_STADIUM_GLB", "")
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-62s %s" % ("PASS" if ok else "FAIL", name, detail))


def seam_ratio(n8):
    nf = n8.astype(np.float32) / 255 * 2 - 1
    r = []
    for ax in (0, 1):
        seam = np.abs(np.take(nf, 0, ax) - np.take(nf, -1, ax)).mean()
        inner = np.abs(np.diff(nf, axis=ax)).mean()
        r.append(seam / max(inner, 1e-5))
    return max(r)


def main():
    size = (256, 256)
    sheets = {k: V.venue_pbr(k, size, seed=5) for k in V.VENUE_KINDS}

    again = {k: V.venue_pbr(k, size, seed=5) for k in V.VENUE_KINDS}
    det = all(all((a == b).all() for a, b in zip(sheets[k], again[k])) for k in V.VENUE_KINDS)
    other = V.venue_pbr("concrete", size, seed=6)
    rec("deterministic per seed, seed changes the sheet", det and not (other[0] == sheets["concrete"][0]).all())

    worst = {k: seam_ratio(sheets[k][1]) for k in V.VENUE_KINDS}
    rec("all sheets tile (seam ~ interior difference)", all(v < 1.6 for v in worst.values()),
        " ".join("%s=%.2f" % kv for kv in worst.items()))

    sp = {k: speckle_score(sheets[k][1]) for k in V.VENUE_KINDS}
    rec("band-limited: no single-pixel sparkle", all(v <= .35 for v in sp.values()),
        " ".join("%s=%.2f" % kv for kv in sp.items()))

    c = V.concrete_scan(size, 5)
    h = c["height"]
    deep = h < np.percentile(h, 2)
    rowhit = deep.any(1).mean()
    colhit = deep.any(0).mean()
    rec("concrete: joint grooves cross the sheet", rowhit > .9 and colhit > .9,
        "rows=%.2f cols=%.2f" % (rowhit, colhit))
    alb = sheets["concrete"][0].astype(np.float32).mean(-1)
    rec("concrete: grooves darken the albedo, matte rough",
        alb[deep].mean() < alb[~deep].mean() - 2 and .6 <= c["rough"].min() and c["rough"].max() <= .98,
        "groove=%.0f field=%.0f rough=[%.2f,%.2f]" % (alb[deep].mean(), alb[~deep].mean(), c["rough"].min(), c["rough"].max()))

    m = V.metal_scan(size, 5, profile="corrugated", ridge_px=26.0)
    spec = np.abs(np.fft.rfft(m["height"].mean(0)))
    spec[0] = 0
    kpeak = int(np.argmax(spec))
    kexp = int(round(size[0] / 26.0))
    ratio = spec[kpeak] / max(np.delete(spec, kpeak).max(), 1e-5)
    p = V.metal_scan(size, 5, profile="painted")
    pspec = np.abs(np.fft.rfft(p["height"].mean(0)))
    rec("cladding: one ridge frequency; painted variant has none",
        kpeak == kexp and ratio > 3 and pspec[kexp] < spec[kexp] / 10,
        "peak k=%d exp=%d ratio=%.1f painted@k=%.3f corrugated@k=%.1f" % (kpeak, kexp, ratio, pspec[kexp], spec[kexp]))

    s = V.seat_scan(size, 5)
    fade = sheets["seat"][0].astype(np.float32).mean(-1)
    f = np.abs(np.fft.fft2(fade - fade.mean())) ** 2
    yy, xx = np.mgrid[0:size[1], 0:size[0]]
    fy = np.minimum(yy, size[1] - yy)
    fx = np.minimum(xx, size[0] - xx)
    low = f[np.hypot(fx, fy) < 12].sum() / max(f.sum(), 1e-5)
    rec("seat: sun fade is low-frequency, plastic rough range",
        low > .5 and .35 <= s["rough"].min() and s["rough"].max() <= .85,
        "low-freq share=%.2f rough=[%.2f,%.2f]" % (low, s["rough"].min(), s["rough"].max()))

    t, _, torm = V.venue_pbr("turf", size, seed=5, base_rgb=(.23, .34, .16))
    tm = t.astype(np.float32).reshape(-1, 3).mean(0)
    rec("turf: green-dominant and matte", tm[1] > tm[0] and tm[1] > tm[2] and torm[..., 1].min() >= .65 * 255,
        "rgb=%.0f/%.0f/%.0f rough>=%.2f" % (tm[0], tm[1], tm[2], torm[..., 1].min() / 255))

    a, n, o = V.venue_pbr("concrete", size, seed=5, metallic=.25)
    nf = n.astype(np.float32) / 255 * 2 - 1
    ln = np.linalg.norm(nf, axis=-1)
    rec("venue_pbr: unit outward normals, ORM in range, metallic honoured",
        a.dtype == np.uint8 and np.abs(ln - 1).max() < .06 and nf[..., 2].min() > 0
        and abs(int(o[..., 2].mean()) - int(.25 * 255)) <= 2 and o[..., 0].min() >= .5 * 255,
        "|n|err=%.3f nz_min=%.2f metal=%d" % (np.abs(ln - 1).max(), nf[..., 2].min(), o[..., 2].mean()))

    if not STADIUM:
        print("SKIP  stadium GLB bake check (set VENUESCAN_STADIUM_GLB to the baked GLB)")
        bad = [r for r in R if not r[1]]
        print("\n%d checks, %d failed" % (len(R), len(bad)))
        return 1 if bad else 0

    with open(STADIUM, "rb") as fp:
        d = fp.read()
    ln2 = struct.unpack("<I", d[12:16])[0]
    g = json.loads(d[20:20 + ln2])
    imgs = g.get("images", [])
    texmats = [mm["name"] for mm in g.get("materials", [])
               if "baseColorTexture" in mm.get("pbrMetallicRoughness", {})]
    wraps = all(s.get("wrapS", 10497) == 10497 and s.get("wrapT", 10497) == 10497
                for s in g.get("samplers", []))
    need = {"concrete", "seat", "roof", "grass_park"}
    rec("stadium GLB bake: textured materials, REPEAT, size budget",
        len(imgs) >= 9 and need.issubset(set(texmats)) and wraps and len(d) <= 9_500_000,
        "imgs=%d texmats=%d size=%.2fMB" % (len(imgs), len(texmats), len(d) / 1e6))

    bad = [r for r in R if not r[1]]
    print("\n%d checks, %d failed" % (len(R), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
