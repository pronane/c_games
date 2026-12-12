#!/usr/bin/env python3
"""Photogrammetry-grade micro-structure (sforge.photoscan, v12):

    python tools/test_photoscan.py

  1 seeded: the same call twice is byte-identical; another seed differs
  2 band-limited: the scan composite speckles less than the legacy impulse pore map
  3 micro-plates: zero-mean, full amplitude, and the crease/cavity share is plate-like
     (plates are most of the surface, channels a visible minority)
  4 pores respond to their share knob
  5 wrinkles run along their angle: cross-stripe gradient energy dominates along-stripe
  6 hemoglobin mottle: mean 1 per channel, bounded, red against teal (anti-correlated)
  7 freckles darken only, sparsely
  8 sebum roughness: in range, crevices glossier than plate crests
  9 tileable: the seam column/row is no rougher than the interior
 10 weave: rib is vertical (x-gradient dominates), twill runs diagonal, knit repeats at its
     thread pitch; fabric_scan returns the full bundle with fuzz in [0,1]
 11 the composite height turns into unit normals through lookmaps.height_to_normal"""
from __future__ import annotations

import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)

from sforge import lookmaps as LM  # noqa: E402
from sforge import photoscan as PS  # noqa: E402

R = []
S = (512, 512)


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-64s %s" % ("PASS" if ok else "FAIL", name, detail))


def grad_energy(h, axis):
    g = np.roll(h, -1, axis) - h
    return float((g * g).mean())


def main():
    # 1 determinism
    a = PS.skin_scan(S, seed=5)
    b = PS.skin_scan(S, seed=5)
    c = PS.skin_scan(S, seed=6)
    rec("seeded: same seed identical, another seed differs",
        all(np.array_equal(a[k], b[k]) for k in a) and not np.array_equal(a["height"], c["height"]))
    # 2 band-limited
    legacy = LM.pore_height(S, seed=5)
    sp_new = LM.speckle_score(np.dstack([a["height"] * .5 + .5] * 3))
    sp_old = LM.speckle_score(np.dstack([legacy * .5 + .5] * 3))
    rec("band-limited: speckles less than the legacy impulse pores", sp_new < sp_old,
        "new %.3f old %.3f" % (sp_new, sp_old))
    # 3 plates
    h = PS.microplate_height(S, seed=1)
    share = float((PS.cavity(h) > 0.45).mean())
    rec("micro-plates: zero-mean, full amplitude, plate-like crease share",
        abs(float(h.mean())) < 1e-3 and 0.995 <= float(np.abs(h).max()) <= 1.0 and 0.04 <= share <= 0.45,
        "mean %.4f amp %.3f crease share %.2f" % (h.mean(), np.abs(h).max(), share))
    # 4 pores
    few = PS.microplate_height(S, seed=1, pore_share=0.05)
    many = PS.microplate_height(S, seed=1, pore_share=0.60)
    sunk = float(((many - few) < -0.25).mean())                   # new pits the knob dug
    lifted = float(((many - few) > 0.25).mean())                  # nothing should rise with it
    rec("pores respond to their share knob", sunk > 0.01 and sunk > 5.0 * lifted,
        "sunk %.4f lifted %.4f" % (sunk, lifted))
    # 5 oriented wrinkles
    w = PS.micro_wrinkles(S, seed=2, angle=0.0)
    rec("wrinkles run along their angle", grad_energy(w, 1) > 3.0 * grad_energy(w, 0),
        "across %.5f along %.5f" % (grad_energy(w, 1), grad_energy(w, 0)))
    # 6 mottle
    t = PS.hemoglobin_mottle(S, seed=3)
    rc = np.corrcoef(t[..., 0].ravel(), t[..., 2].ravel())[0, 1]
    rec("hemoglobin mottle: mean 1, bounded, red against teal",
        np.allclose(t.mean((0, 1)), 1.0, atol=0.01) and float(np.abs(t - 1).max()) < 0.12 and rc < -0.95,
        "means %s max dev %.3f corr %.2f" % (np.round(t.mean((0, 1)), 3), np.abs(t - 1).max(), rc))
    # 7 freckles
    f = PS.freckles(S, seed=4)
    rec("freckles darken only, sparsely", float(f.max()) <= 1.0 and 0.001 < float((f < 0.9).mean()) < 0.08,
        "dark share %.4f" % float((f < 0.9).mean()))
    # 8 roughness
    cav = PS.cavity(h)
    r = PS.sebum_roughness(h, cav)
    in_cav, on_top = r[cav > 0.6], r[PS.sheen_peaks(h) > 0.6]
    rec("sebum roughness: in range, crevices glossier than crests",
        0.33 <= float(r.min()) and float(r.max()) <= 0.78 and float(in_cav.mean()) < float(on_top.mean()),
        "cavity %.3f crest %.3f" % (in_cav.mean(), on_top.mean()))
    # 9 tileable
    seam_x = float(np.abs(h[:, 0] - h[:, -1]).mean())
    seam_y = float(np.abs(h[0, :] - h[-1, :]).mean())
    interior = float(np.abs(np.diff(h, axis=1)).mean())
    rec("tileable: the wrap seam is no rougher than the interior",
        seam_x < 3.0 * interior and seam_y < 3.0 * interior,
        "seam %.4f/%.4f interior %.4f" % (seam_x, seam_y, interior))
    # 10 weave
    rib = PS.weave_height(S, seed=7, kind="rib")
    twl = PS.weave_height(S, seed=7, kind="twill")
    knit = PS.weave_height(S, seed=7, kind="knit", thread_px=8.0)
    along = np.roll(np.roll(twl, 2, 0), -1, 1) - twl                    # (dx,dy)=(-1,+2): 2dx+dy=0
    across = np.roll(np.roll(twl, -1, 0), -2, 1) - twl                  # (dx,dy)=(+2,+1)
    spec = np.abs(np.fft.rfft(knit - knit.mean(1, keepdims=True), axis=1)).mean(0)
    peak = int(np.argmax(spec[8:]) + 8)                                 # skip the yarn-tension lows
    want = S[0] // 8                                                    # one loop column per 8 px
    rec("weave: rib vertical, twill diagonal, knit repeats at pitch",
        grad_energy(rib, 1) > 4.0 * grad_energy(rib, 0)
        and float((across * across).mean()) > 2.0 * float((along * along).mean())
        and abs(peak - want) <= 2,
        "rib %.1fx twill %.1fx knit peak %d (want %d)" % (
            grad_energy(rib, 1) / max(1e-9, grad_energy(rib, 0)),
            (across * across).mean() / max(1e-9, (along * along).mean()), peak, want))
    fb = PS.fabric_scan(S, seed=8, kind="knit")
    rec("fabric_scan bundle: height + rough_delta + fuzz in [0,1]",
        set(fb) == {"height", "rough_delta", "fuzz"} and 0.0 <= float(fb["fuzz"].min())
        and float(fb["fuzz"].max()) <= 1.0 and float(np.abs(fb["rough_delta"]).max()) <= 0.12)
    # 11 normals
    n = LM.height_to_normal(a["height"], 1.6)
    rec("composite height makes unit normals", np.allclose(np.linalg.norm(n, axis=-1), 1.0, atol=1e-5))

    bad = [x for x in R if not x[1]]
    print("\n%d checks, %d failed" % (len(R), len(bad)))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
