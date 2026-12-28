"""Skin tone transfer for derived identities (#758; owner, 13 Dec: the dark-skinned players got mid-brown faces -
only one of the 13 identities has deep skin).

A new identity is an existing head and body (geometry, hair, face detail) wearing a skin atlas moved to another tone
with a colour transfer in CIE Lab (Reinhard et al. 2001): the atlas's skin pixels get the target's mean and spread
of lightness and of the two colour axes.  Unlike darkening the texture (a multiply, which leaves a pale skin's pink
undertone under a brown wash and reads grey and ashy), the transfer takes the target's own undertone - deep skin's
red-brown - while every pore, crease, lip and painted hairline keeps its place relative to the skin around it.
"""
from __future__ import annotations

import numpy as np

_M = np.array([[0.4124564, 0.3575761, 0.1804375],
               [0.2126729, 0.7151522, 0.0721750],
               [0.0193339, 0.1191920, 0.9503041]])
_WHITE = np.array([0.95047, 1.0, 1.08883])


def _lin(c):
    return np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4)


def _srgb(c):
    c = np.clip(c, 0, 1)
    return np.where(c <= .0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - .055)


def rgb_to_lab(rgb):
    """sRGB floats (..., 3) in 0-1 -> CIE Lab (D65)."""
    xyz = _lin(np.asarray(rgb, np.float64)) @ _M.T / _WHITE
    f = np.where(xyz > (6 / 29) ** 3, np.cbrt(xyz), xyz / (3 * (6 / 29) ** 2) + 4 / 29)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def lab_to_rgb(lab):
    lab = np.asarray(lab, np.float64)
    fy = (lab[..., 0] + 16) / 116
    f = np.stack([fy + lab[..., 1] / 500, fy, fy - lab[..., 2] / 200], -1)
    xyz = np.where(f > 6 / 29, f ** 3, 3 * (6 / 29) ** 2 * (f - 4 / 29)) * _WHITE
    return _srgb(xyz @ np.linalg.inv(_M).T)


def uv_mask(shape, uv, faces):
    """Pixels of an atlas (H, W) covered by a mesh's UV triangles - the body's islands, not the flat fill."""
    from PIL import Image, ImageDraw
    H, W = shape[:2]
    im = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(im)
    for f in faces:
        d.polygon([(float(uv[k, 0]) * W, float(uv[k, 1]) * H) for k in f], fill=255)
    return np.asarray(im) > 127


def skin_mask(lab, cover=None):
    """Skin pixels of an atlas: inside the mesh's UV islands (`cover`, when given) and in the middle of their
    lightness range (not painted hair or brows, not specular white)."""
    L = lab[..., 0]
    base = cover if cover is not None else np.ones(L.shape, bool)
    lo, hi = np.percentile(L[base], 25), np.percentile(L[base], 97)
    return base & (L > lo) & (L < hi)


def lab_stats(rgb, cover=None):
    """(mean, std) of the skin pixels' Lab."""
    lab = rgb_to_lab(rgb)
    s = lab[skin_mask(lab, cover)]
    return s.mean(0), s.std(0)


def retone(rgb, target_mean, target_std, lightness=None, cover=None):
    """The atlas moved to a target tone: Reinhard transfer of the skin's Lab statistics.  `lightness` (Lab L*)
    overrides the target's mean lightness (a darker or lighter take on the same undertone)."""
    lab = rgb_to_lab(rgb)
    m = skin_mask(lab, cover)
    mu, sd = lab[m].mean(0), lab[m].std(0)
    tm = np.array(target_mean, float).copy()
    ts = np.array(target_std, float).copy()
    if lightness is not None:
        ts[0] *= lightness / max(tm[0], 1e-6)          # keep contrast in proportion to the new lightness
        tm[0] = lightness
    out = (lab - mu) / np.maximum(sd, 1e-6) * ts + tm
    # painted hair, brows and stubble sit far below the skin: stretched with the skin's statistics they would lift
    # to a purple-grey, so below the skin's range they keep their own colour, scaled by the change in lightness
    base = cover if cover is not None else np.ones(lab.shape[:2], bool)
    lo = np.percentile(lab[..., 0][base], 25)
    w = np.clip((lab[..., 0] - (lo - 12)) / 12, 0, 1)[..., None]
    w = w * w * (3 - 2 * w)
    dark = lab * np.array([tm[0] / max(mu[0], 1e-6), 1.0, 1.0])
    # hair: neutral, with a touch of the skin's warmth in proportion to its (low) lightness
    dark[..., 1:] = dark[..., 1:] * .5 + tm[1:] * .15 * np.clip(dark[..., :1] / max(tm[0], 1e-6), 0, 1)
    out = w * out + (1 - w) * dark
    return np.clip(lab_to_rgb(out), 0, 1).astype(np.float32)


def luminance(rgb, cover=None):
    """Mean Rec.709 luminance (of the sRGB values, as the game measures an atlas) of the skin pixels."""
    rgb = np.asarray(rgb, np.float32)
    m = skin_mask(rgb_to_lab(rgb), cover)
    return float((rgb[m] @ np.array([.2126, .7152, .0722], np.float32)).mean())


def game_luminance(raw):
    """A face's tone as the game reads it: an image's bytes at 32x32 bilinear, mean Rec.709 luminance of the middle
    16x16 (alpha >= .5).  Stored on skin materials as extras.skin_luminance (tools/store_skin_tones.py)."""
    import io
    from PIL import Image
    im = Image.open(io.BytesIO(raw)).convert("RGBA")
    if im.width == 2 * im.height:                                    # a generated head has a sheet of its own on the right (headfit): the skin is the left half
        im = im.crop((0, 0, im.height, im.height))
    im = im.resize((32, 32), Image.BILINEAR)
    a = np.asarray(im, np.float32)[8:24, 8:24] / 255
    ok = a[..., 3] >= .5
    lum = .2126 * a[..., 0] + .7152 * a[..., 1] + .0722 * a[..., 2]
    return float(lum[ok].mean()) if ok.any() else None

