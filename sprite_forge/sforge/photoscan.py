"""Photogrammetry-grade surface micro-structure (#690 follow-up, v12).

What a real head/body scan captures that procedural pits miss:

  skin   the epidermis is a network of polygonal micro-plates divided by crease channels, with
         pores sunk at plate junctions, fine oriented wrinkle runs, cavity-darkened crevices and
         a low-frequency hemoglobin mottle under the surface
  cloth  a knit jersey is interlocked loop columns, shorts are twill ridge diagonals, socks are
         vertical ribs - each with thread-level jitter and a fuzz halo that feeds the sheen term

Everything here is seeded (deterministic), tileable (jittered-grid Voronoi with wrapped
neighbours over lookmaps.blur's mode="wrap") and band-limited: no feature is ever sharper than
~1 px of Gaussian support, so nothing sparkles at distance (lookmaps.speckle_score stays low).
Outputs are plain float arrays - callers compose them with lookmaps.height_to_normal,
blend_normals and friends, so the module stays renderer-agnostic.
"""
from __future__ import annotations

import numpy as np

from .lookmaps import blur

__all__ = [
    "cell_field", "microplate_height", "micro_wrinkles", "cavity", "sheen_peaks",
    "hemoglobin_mottle", "freckles", "sebum_roughness", "skin_scan",
    "weave_height", "fabric_scan",
]


# ------------------------------------------------------------------ cellular base
def _mulberry(a):
    """Tiny splitmix-style integer hash -> [0,1) floats, vectorised (stable across platforms)."""
    a = (a.astype(np.uint64) * np.uint64(0x9E3779B97F4A7C15)) & np.uint64(0xFFFFFFFFFFFFFFFF)
    a ^= a >> np.uint64(30)
    a = (a * np.uint64(0xBF58476D1CE4E5B9)) & np.uint64(0xFFFFFFFFFFFFFFFF)
    a ^= a >> np.uint64(27)
    return (a >> np.uint64(11)).astype(np.float64) / float(1 << 53)


def cell_field(size, seed, cell_px):
    """Jittered-grid Voronoi over a wrapped lattice: F1, F2 nearest-feature distances (cell units)
    and the integer id of the owning cell.  The plate/crease/pore skeleton of scanned skin."""
    W, H = int(size[0]), int(size[1])
    cx = max(2, int(round(W / float(cell_px))))
    cy = max(2, int(round(H / float(cell_px))))
    ids = np.arange(cx * cy, dtype=np.uint64).reshape(cy, cx) + np.uint64(seed) * np.uint64(0x5DEECE66D)
    pts = np.stack([_mulberry(ids + np.uint64(11)), _mulberry(ids + np.uint64(23))], -1)
    pts = .15 + .70 * pts                                     # keep features off cell borders
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    gx, gy = xx * (cx / float(W)), yy * (cy / float(H))
    ix, iy = np.floor(gx).astype(np.int64), np.floor(gy).astype(np.int64)
    fx, fy = gx - ix, gy - iy
    F1 = np.full((H, W), 9.0, np.float32)
    F2 = np.full((H, W), 9.0, np.float32)
    own = np.zeros((H, W), np.int64)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            jx, jy = (ix + dx) % cx, (iy + dy) % cy           # wrap -> tileable
            d = np.hypot(pts[jy, jx, 0] + dx - fx, pts[jy, jx, 1] + dy - fy).astype(np.float32)
            closer = d < F1
            F2 = np.where(closer, F1, np.minimum(F2, d))
            own = np.where(closer, jy * cx + jx, own)
            F1 = np.where(closer, d, F1)
    return F1, F2, own


def microplate_height(size, seed, plate_px=8.0, octaves=((1.0, 1.0), (2.4, 0.5)),
                      crease_w=0.16, pore_share=0.30, pore_depth=1.6):
    """Scan-like skin relief: domed polygonal micro-plates, crease channels where plates meet,
    and pores sunk at a seeded share of plate centres.  Zero-mean, |h| <= 1, band-limited."""
    W, H = int(size[0]), int(size[1])
    h = np.zeros((H, W), np.float32)
    pores = np.zeros((H, W), np.float32)
    for k, (mul, amp) in enumerate(octaves):
        F1, F2, own = cell_field((W, H), seed + 101 * k, plate_px * mul)
        edge = np.exp(-((F2 - F1) / crease_w) ** 2)           # 1 along plate junction channels
        dome = np.clip(1.0 - 1.25 * F1, 0.0, 1.0) ** 2
        h += amp * (0.55 * dome - 0.80 * edge)
        if k == 0 and pore_share > 0:
            keep = _mulberry(own.astype(np.uint64) + np.uint64(seed) * np.uint64(977)) < pore_share
            well = np.clip(1.0 - F1 / 0.28, 0.0, 1.0) ** 2    # a pit at the plate's feature point
            pores -= pore_depth * np.where(keep, well, 0.0).astype(np.float32)
    base = blur(h, 1.25)
    pits = blur(pores, 1.3)
    base -= float(base.mean())
    scale = max(1e-6, float(np.percentile(np.abs(base), 99.5)))  # anchored on the plates alone,
    h = (base + pits) / (scale * 1.05)                           # so more pores means deeper floor
    h -= float(h.mean())
    return np.clip(h, -1.0, 1.0)


def micro_wrinkles(size, seed, wavelength=18.0, angle=0.0, waviness=0.8, coverage=0.45):
    """Oriented fine wrinkle runs (forehead lines, neck rings, knuckle fans): groove-only stripes
    along `angle`, meandered by flow noise and gated so they appear in patches, not everywhere."""
    W, H = int(size[0]), int(size[1])
    rng = np.random.default_rng(seed)
    flow = blur(rng.normal(size=(H, W)).astype(np.float32), wavelength * 0.9)
    flow /= max(1e-6, float(np.abs(flow).max()))
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    t = (xx * np.cos(angle) + yy * np.sin(angle)) / float(wavelength) + flow * waviness
    gate = blur(rng.normal(size=(H, W)).astype(np.float32), wavelength * 2.4)
    gate = np.clip(gate / max(1e-6, float(gate.std())) + 2.0 * coverage - 1.0, 0.0, 1.0)
    h = -np.clip(np.sin(2 * np.pi * t), 0.0, 1.0) ** 2 * gate
    h = blur(h, 1.0)
    return h / max(1e-6, float(np.abs(h).max()))


# ------------------------------------------------------------------ derived shading fields
def cavity(h, radius=2.2):
    """Crevice occlusion a scanner bakes into its albedo: 1 inside pits/creases, 0 on plateaus."""
    c = np.clip(blur(h, radius) - h, 0.0, None)
    return np.clip(c / max(1e-6, float(np.percentile(c, 99.5))), 0.0, 1.0)


def sheen_peaks(h, radius=2.2):
    """The opposite ridge field: 1 on plate crests (where skin catches rim light and cloth fuzzes)."""
    p = np.clip(h - blur(h, radius), 0.0, None)
    return np.clip(p / max(1e-6, float(np.percentile(p, 99.5))), 0.0, 1.0)


def hemoglobin_mottle(size, seed, strength=0.055):
    """Sub-surface blood mottle: a low-frequency red/teal field, mean 1, as an RGB multiplier
    for *linear* albedo.  Keeps |deviation| <= ~2x strength so it reads as life, not rash."""
    W, H = int(size[0]), int(size[1])
    rng = np.random.default_rng(seed)
    m = blur(rng.normal(size=(H, W)).astype(np.float32), 38.0) * 0.6 \
        + blur(rng.normal(size=(H, W)).astype(np.float32), 13.0) * 0.4
    m = np.clip(m / max(1e-6, float(m.std())) * 0.5, -1.0, 1.0)
    return np.stack([1.0 + m * strength, 1.0 - m * strength * 0.45, 1.0 - m * strength * 0.60], -1)


def freckles(size, seed, density=1 / 2400.0, radius=2.6, strength=0.38):
    """Sparse melanin flecks: a multiplicative darkening map (1 almost everywhere).  Scanned skin
    is never a flat tone - even 'clear' skin carries faint lentigines across shoulders and arms."""
    W, H = int(size[0]), int(size[1])
    rng = np.random.default_rng(seed)
    k = max(1, int(W * H * density))
    imp = np.zeros((H, W), np.float32)
    ys, xs = rng.integers(0, H, k), rng.integers(0, W, k)
    np.add.at(imp, (ys, xs), rng.uniform(0.5, 1.0, k).astype(np.float32))
    spots = blur(imp, radius * 0.55) * 0.7 + blur(imp, radius) * 0.5
    spots = np.clip(spots / max(1e-6, float(np.percentile(spots[spots > 0], 99.0)) if (spots > 0).any() else 1.0), 0.0, 1.0)
    return 1.0 - spots * strength


def sebum_roughness(h, cav, base=0.58, span=0.10, breakup_seed=0, breakup=0.035):
    """Scan-derived roughness: sebum pools in pores and crease channels, so crevices run glossier
    while plate crests sit matte; a soft seeded breakup kills the 'airbrushed plastic' look."""
    H, W = np.asarray(h).shape
    rng = np.random.default_rng(breakup_seed)
    b = blur(rng.normal(size=(H, W)).astype(np.float32), 21.0)
    b /= max(1e-6, float(np.abs(b).max()))
    r = base - span * cav + span * 0.55 * np.clip(h, 0.0, None) + b * breakup
    return np.clip(r, 0.33, 0.78)


def skin_scan(size, seed, plate_px=8.0, wrinkle_wavelength=20.0):
    """The full scanned-skin bundle: {height, cavity, peaks, rough, tint} ready for a caller to
    turn into normal/ORM maps and to multiply (tint, 1-cavity shade) into the linear albedo."""
    h = microplate_height(size, seed, plate_px=plate_px)
    h = np.clip(h + 0.33 * micro_wrinkles(size, seed + 7, wavelength=wrinkle_wavelength), -1.3, 1.3)
    h = blur(h, 0.6)                                        # final band-limit: nothing under ~1 px
    h /= max(1e-6, float(np.abs(h).max()))
    cav = cavity(h)
    return {
        "height": h,
        "cavity": cav,
        "peaks": sheen_peaks(h),
        "rough": sebum_roughness(h, cav, breakup_seed=seed + 31),
        "tint": hemoglobin_mottle(size, seed + 13),
    }


# ------------------------------------------------------------------ scanned fabric
def weave_height(size, seed, kind="knit", thread_px=7.0):
    """Thread-level cloth relief.  knit: interlocked loop columns with alternate-row offset;
    twill: the diagonal ridge walk of woven shorts; rib: the vertical rib walls of playing socks.
    Thread jitter and a long-wave yarn tension field keep it organic.  Zero-mean, |h| <= 1."""
    W, H = int(size[0]), int(size[1])
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    u, v = xx / float(thread_px), yy / float(thread_px)
    if kind == "knit":
        row = np.floor(v * 0.5)
        h = np.abs(np.sin(np.pi * (u + 0.5 * (row % 2)))) ** 1.5 * np.abs(np.sin(np.pi * v * 0.5)) ** 1.2
        h = h - 0.5
    elif kind == "twill":
        h = np.sin(2 * np.pi * (2.0 * u + v) / 3.0) * 0.8 + np.sin(2 * np.pi * u) * 0.2
    elif kind == "rib":
        h = np.sin(2 * np.pi * u * 0.5) * 0.9 + np.sin(2 * np.pi * v * 0.25) * 0.1
    else:
        raise ValueError("kind must be knit, twill or rib")
    jitter = blur(rng.normal(size=(H, W)).astype(np.float32), 0.8) * 0.16
    tension = blur(rng.normal(size=(H, W)).astype(np.float32), thread_px * 6.0)
    tension /= max(1e-6, float(np.abs(tension).max()))
    h = blur(h.astype(np.float32) + jitter, 0.7) + tension * 0.18
    h -= float(h.mean())
    return h / max(1e-6, float(np.abs(h).max()))


def fabric_scan(size, seed, kind="knit", thread_px=7.0):
    """The scanned-cloth bundle: {height, rough_delta, fuzz}.  rough_delta is added to a garment's
    roughness (thread crests matte, channel floors glossier); fuzz feeds the sheen/fuzz term."""
    h = weave_height(size, seed, kind=kind, thread_px=thread_px)
    cav = cavity(h, radius=max(1.6, thread_px * 0.33))
    fuzz = sheen_peaks(h, radius=max(1.6, thread_px * 0.33))
    return {"height": h, "rough_delta": 0.07 * cav - 0.05 * fuzz, "fuzz": blur(fuzz, 1.2)}
