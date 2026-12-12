"""Photogrammetry-grade stadium surface micro-structure (#691 stadium half, v13).

What a real venue scan captures that flat-colour materials miss:

  concrete  precast terrace panels are an aggregate speckle field cut by formwork joint grooves,
            with pour bands, patch repairs and vertical rain-streak weathering that darkens the
            albedo and raises roughness where water runs
  seat      an injection-moulded shell reads as orange-peel micro-grain with a soft UV-fade
            mottle on sun-facing surfaces and faint radial mould-flow lines
  cladding  roof sheeting is a corrugation profile (strong single-axis ridge frequency) with
            panel seams every few ridges, rivet dots along the seams and rain streaks running
            across the ridges
  turf      the surround/park grass is blade-level noise over patchy dryness tint with optional
            mow stripes

Everything is seeded (deterministic) and tileable (wrapped lattices, wrapped blur), and
band-limited the same way photoscan.py is: no feature sharper than ~1 px of Gaussian support,
so lookmaps.speckle_score stays low and nothing sparkles at distance.  Outputs are plain float
arrays; venue_pbr() composes them into 8-bit albedo/normal/ORM sheets for a GLB bake, and the
same height fields are the reference for the Gaelic in-shader triplanar detail port.
"""
from __future__ import annotations

import numpy as np

from .lookmaps import blur, height_to_normal
from .photoscan import _mulberry, cell_field

__all__ = [
    "concrete_scan", "seat_scan", "metal_scan", "turf_scan", "venue_pbr", "VENUE_KINDS",
]

VENUE_KINDS = ("concrete", "seat", "cladding", "turf")


def _value_noise(size, seed, cell_px):
    """Tileable bilinear value noise on a wrapped lattice."""
    W, H = int(size[0]), int(size[1])
    cx = max(2, int(round(W / float(cell_px))))
    cy = max(2, int(round(H / float(cell_px))))
    ids = np.arange(cx * cy, dtype=np.uint64).reshape(cy, cx) + np.uint64(seed) * np.uint64(0x9E3779B1)
    g = _mulberry(ids).astype(np.float32)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    gx, gy = xx * (cx / float(W)), yy * (cy / float(H))
    ix, iy = np.floor(gx).astype(np.int64), np.floor(gy).astype(np.int64)
    fx, fy = gx - ix, gy - iy
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)   # smoothstep
    x0, x1 = ix % cx, (ix + 1) % cx
    y0, y1 = iy % cy, (iy + 1) % cy
    top = g[y0, x0] * (1 - fx) + g[y0, x1] * fx
    bot = g[y1, x0] * (1 - fx) + g[y1, x1] * fx
    return top * (1 - fy) + bot * fy


def _fbm(size, seed, cell_px, octaves=3, gain=.55):
    out = np.zeros((int(size[1]), int(size[0])), np.float32)
    amp, tot = 1.0, 0.0
    for o in range(octaves):
        out += amp * _value_noise(size, seed + 101 * o, max(2.0, cell_px / (2.0 ** o)))
        tot += amp
        amp *= gain
    return out / tot


def _streaks(size, seed, strength=1.0, run_px=90.0):
    """Vertical weathering streaks: column noise smeared downward (wrapped), band-limited."""
    W, H = int(size[0]), int(size[1])
    col = _value_noise((W, 8), seed + 7, 3.0)                  # per-column intensity, tileable in x
    col = np.repeat(col[:1, :], H, 0) if col.shape[0] != H else col
    col = np.repeat(_value_noise((W, 2), seed + 7, 3.0)[:1], H, 0)
    drip = _fbm(size, seed + 13, run_px / 6.0, octaves=2)
    s = col * (.55 + .45 * drip)
    s = blur(s, 1.2)
    s = (s - s.min()) / max(1e-6, s.max() - s.min())
    return (s ** 2.2) * strength                               # sparse bright runs


def concrete_scan(size, seed, panel_px=170.0, joint_px=3.0):
    """Precast terrace concrete: aggregate speckle + formwork joint grooves + pour bands +
    rain-streak weathering.  Returns dict(height, rough, tint) - tint is an RGB multiplier ~1."""
    W, H = int(size[0]), int(size[1])
    F1, F2, own = cell_field(size, seed, 4.0)                  # aggregate stones
    agg = blur(np.clip(.55 - F1, 0, 1) * .5, 1.0)              # sunken grain between stones
    pour = .5 + .5 * np.sin(np.mgrid[0:H, 0:W][0] * (2 * np.pi * 3.0 / H) + 2.0 * _value_noise(size, seed + 31, W / 3.0))
    pour = blur(pour, 3.0) * .25
    # formwork joints: wrapped grid grooves every panel_px
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    nx = max(1, int(round(W / panel_px)))
    ny = max(1, int(round(H / panel_px)))
    dx = np.abs(((xx * nx / W + .5) % 1.0) - .5) * (W / nx)    # px to nearest vertical joint (joints off the border)
    dy = np.abs(((yy * ny / H + .5) % 1.0) - .5) * (H / ny)
    dj = np.minimum((W / nx) * .5 - dx, (H / ny) * .5 - dy)    # px to nearest joint line
    joints = np.clip(1.0 - dj / joint_px, 0, 1) ** 1.5
    joints = blur(joints, .8)
    wear = _streaks(size, seed + 57, strength=.8)
    hgt = (-.45 * agg - 1.0 * joints + .18 * (pour - pour.mean())
           + .12 * (_fbm(size, seed + 71, 60.0) - .5))
    hgt = hgt - hgt.mean()
    rough = np.clip(.78 + .10 * agg + .12 * wear - .06 * (pour - .125), .6, .98)
    grime = _fbm(size, seed + 83, 140.0)
    tintg = 1.0 - .16 * wear - .10 * joints - .06 * (grime - .5)
    tint = np.stack([tintg * (1 - .012 * grime), tintg, tintg * (1 + .01 * grime)], -1)
    return {"height": hgt.astype(np.float32), "rough": rough.astype(np.float32),
            "tint": np.clip(tint, .55, 1.15).astype(np.float32)}


def seat_scan(size, seed, grain_px=3.2):
    """Injection-moulded seat shell: orange-peel grain, faint mould-flow lines, UV-fade mottle."""
    W, H = int(size[0]), int(size[1])
    peel = blur(_value_noise(size, seed, grain_px), 1.0)       # orange-peel, band-limited
    flow = .5 + .5 * np.sin(np.mgrid[0:H, 0:W][1] * (2 * np.pi * 9.0 / W)
                            + 5.0 * _fbm(size, seed + 11, W / 4.0, octaves=2))
    flow = blur(flow, 2.0)
    fade = _fbm(size, seed + 29, 180.0)                        # low-freq sun fade
    scratch = np.clip(_value_noise(size, seed + 41, 2.2) - .82, 0, 1) * 3.0
    scratch = blur(scratch, 1.0)
    hgt = .25 * (peel - peel.mean()) + .05 * (flow - flow.mean()) - .25 * scratch
    rough = np.clip(.42 + .12 * peel + .20 * fade + .25 * scratch, .35, .85)
    t = 1.0 - .14 * fade + .05 * (peel - .5)
    tint = np.stack([t, t, t * (1 - .02 * fade)], -1)
    return {"height": hgt.astype(np.float32), "rough": rough.astype(np.float32),
            "tint": np.clip(tint, .7, 1.1).astype(np.float32)}


def metal_scan(size, seed, profile="corrugated", ridge_px=26.0, seam_every=6):
    """Roof sheeting.  corrugated: single-axis ridge profile + panel seams + rivets + rain
    streaks across the ridges.  painted: brushed box-steel with gentle undulation."""
    W, H = int(size[0]), int(size[1])
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    nrid = max(2, int(round(W / ridge_px)))
    if profile == "corrugated":
        prof = np.sin(xx * (2 * np.pi * nrid / W))             # exact wrap
        hgt = .9 * prof
        nseam = max(1, nrid // int(seam_every))
        sx = np.abs(((xx * nseam / W) % 1.0) - .5) * (W / nseam)
        seam = np.clip(1.0 - sx / 2.2, 0, 1)
        hgt -= .9 * blur(seam, .8)
        rows = max(1, int(round(H / (ridge_px * 7.0))))
        ry = np.abs(((yy * rows / H) % 1.0) - .5) * (H / rows)
        riv = np.clip(1.0 - np.hypot(sx, ry - 4.0) / 2.6, 0, 1)
        hgt += 1.2 * blur(riv, .8)
        streak = _streaks(size, seed + 5, strength=1.0)
        rough = np.clip(.38 + .10 * (1 - prof) * .5 + .30 * streak
                        + .08 * _fbm(size, seed + 17, 50.0), .3, .85)
        t = 1.0 - .10 * streak - .05 * blur(seam, 1.2)
    else:
        hgt = .4 * (_fbm(size, seed + 3, 90.0) - .5)
        rough = np.clip(.40 + .10 * _value_noise(size, seed + 9, 5.0)
                        + .10 * _fbm(size, seed + 21, 70.0), .3, .7)
        t = 1.0 - .05 * _fbm(size, seed + 27, 120.0)
    hgt = hgt - hgt.mean()
    tint = np.stack([t, t, t], -1)
    return {"height": hgt.astype(np.float32), "rough": rough.astype(np.float32),
            "tint": np.clip(tint, .7, 1.1).astype(np.float32)}


def turf_scan(size, seed, stripe_px=0.0):
    """Surround/park turf: blade-level noise, dry-patch tint variation, optional mow stripes."""
    W, H = int(size[0]), int(size[1])
    blades = blur(_value_noise(size, seed, 2.4), .9)
    clump = _fbm(size, seed + 19, 36.0)
    dry = _fbm(size, seed + 37, 150.0)
    hgt = .3 * (blades - blades.mean()) + .2 * (clump - clump.mean())
    rough = np.clip(.80 + .10 * blades - .06 * dry, .7, .95)
    stripe = np.zeros((H, W), np.float32)
    if stripe_px > 0:
        ns = max(2, int(round(W / stripe_px)))
        stripe = .5 + .5 * np.sign(np.sin(np.mgrid[0:H, 0:W][1] * (2 * np.pi * ns / (2 * W))))
        stripe = blur(stripe, 2.0)
    r = 1.0 + .10 * dry + .03 * (blades - .5) + .015 * stripe
    g = 1.0 + .02 * (blades - .5) - .04 * dry + .03 * stripe
    b = 1.0 - .06 * dry + .01 * stripe
    tint = np.stack([r, g, b], -1)
    return {"height": hgt.astype(np.float32), "rough": rough.astype(np.float32),
            "tint": np.clip(tint, .8, 1.2).astype(np.float32)}


_SCANS = {"concrete": concrete_scan, "seat": seat_scan, "cladding": metal_scan, "turf": turf_scan}
_NORMAL_STRENGTH = {"concrete": 6.0, "seat": 5.0, "cladding": 3.2, "turf": 5.0}


def venue_pbr(kind, size=(512, 512), seed=0, base_rgb=(1.0, 1.0, 1.0), metallic=0.0, **kw):
    """Compose one venue material into 8-bit sheets: albedo (base_rgb x tint), OpenGL normal map
    and ORM (occlusion=R from height cavity, roughness=G, metallic=B).  All tileable."""
    s = _SCANS[kind](size, seed, **kw)
    alb = np.clip(np.asarray(base_rgb, np.float32)[None, None, :] * s["tint"] * 255.0, 0, 255)
    nrm = height_to_normal(s["height"], _NORMAL_STRENGTH[kind])
    nrm8 = np.clip((nrm * .5 + .5) * 255.0, 0, 255)
    h = s["height"]
    occ = np.clip(1.0 - 1.4 * np.clip(blur(h, 2.5) - h, 0, None), .55, 1.0)
    orm = np.stack([occ * 255.0, s["rough"] * 255.0, np.full_like(h, metallic * 255.0)], -1)
    return (alb.astype(np.uint8), nrm8.astype(np.uint8), np.clip(orm, 0, 255).astype(np.uint8))
